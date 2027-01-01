/// @file
/// @brief The audio viewers' session (castlemist/ui/shell_audio.h): one worker thread
///        that reads the entry, the bank on show and the sound files a script names,
///        decodes a sound to play and writes an export.
///
/// Threads, as in the animation viewer's session (shell_anim_session.cpp). The public
/// calls run on the UI thread: they bump a generation and queue a job. The worker owns
/// the archive handle; what it finds goes back through Env::post as a closure over
/// AudioState, dropped when the generation has moved on. AudioState and the player are
/// only ever touched on the UI thread.

#include "castlemist/ui/shell_audio.h"
#include "castlemist/ui/sound_programs.h"

#include "castlemist/media/audio_tune.h"
#include "castlemist/media/reverb.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <mutex>
#include <stdexcept>
#include <thread>

#include <nlohmann/json.hpp>

#include "castlemist/core/write_atomic.h"
#include "castlemist/extract/anim_view.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/gw2dat.h"

namespace castlemist::ui::shell {
namespace {

namespace ex = castlemist::extract;

using Bytes = std::shared_ptr<const std::vector<uint8_t>>;

std::string utf8_of(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

/// The archive, opened on the worker at the first read. Only a file the archive does
/// not index is absent (empty); an archive that does not open, or an indexed file that
/// does not read or decompress, throws, so the session says it failed instead of
/// remembering the file as "not in this archive".
class DatSource final : public AudioSource {
public:
    explicit DatSource(std::string path) : path_(std::move(path)) {}
    std::vector<uint8_t> read_file(uint32_t fileId) override {
        if (!fileId) return {};
        ensure();
        const uint32_t base = get_by_base_id(dat_, fileId);
        if (base == 0) return {};
        if (base - 1 >= dat_.mft_data_list.size())
            throw std::runtime_error("file " + std::to_string(fileId) + " points past the archive's file table");
        const MftData& e = dat_.mft_data_list[base - 1];
        const std::vector<uint8_t> raw = read_entry_bytes(dat_.file_info.file_path, e);
        if (e.compression_flag != 0 && raw.size() < 12)
            throw std::runtime_error("file " + std::to_string(fileId) + " is shorter than its compression header");
        std::vector<uint8_t> out = castlemist::cmp::decode_entry(raw, e.compression_flag != 0);
        if (out.empty()) throw std::runtime_error("file " + std::to_string(fileId) + " read empty");
        return out;
    }
    std::vector<uint8_t> files_present(const std::vector<uint32_t>& fileIds) override {
        ensure();
        std::vector<uint8_t> out(fileIds.size(), 0);
        for (size_t i = 0; i < fileIds.size(); ++i)
            out[i] = fileIds[i] && get_by_base_id(dat_, fileIds[i]) != 0 ? 1 : 0;
        return out;
    }
    std::vector<BankLine> bank_lines(const std::vector<uint8_t>& bank) override {
        std::vector<BankLine> out;
        for (ex::BankVoiceLine& l : ex::bank_voice_lines(bank.data(), bank.size(), path_)) {
            BankLine b;
            b.voiceId = l.voiceId;
            b.textId = l.textId;
            b.text = utf8_of(l.text);
            out.push_back(std::move(b));
        }
        return out;
    }

private:
    /// Opens the archive, or throws why it did not; tried again on the next call.
    void ensure() {
        if (opened_) return;
        if (path_.empty()) throw std::runtime_error("no archive is open");
        Gw2Dat dat;
        try {
            load_dat_file(dat, path_);
        } catch (const std::exception& e) {
            throw std::runtime_error(std::string("the archive did not open: ") + e.what());
        }
        dat_ = std::move(dat);
        opened_ = true;
    }
    std::string path_;
    Gw2Dat dat_;
    bool opened_ = false;
};

/// Through the code base's one atomic writer (core/write_atomic.h): a temporary file
/// created exclusively under a unique name that fits the name limit, written,
/// flushed and renamed over @p path. Any failed step before the rename leaves the
/// file that was there; the error names the step, and the temporary file if its
/// removal failed too. @p published: the new bytes reached @p path, which a close
/// failing after the rename reports as a failure all the same.
bool write_file(const std::wstring& path, const uint8_t* data, size_t size, std::string& why, bool& published) {
    published = false;
    return castlemist::core::write_atomic(std::filesystem::path(path), data, size, why, {}, &published);
}

} // namespace

std::unique_ptr<AudioSource> audio_dat_source(const std::string& datPath) {
    return std::make_unique<DatSource>(datPath);
}

struct AudioSession::Impl : std::enable_shared_from_this<AudioSession::Impl> {
    Env env;
    AudioState state;     // UI thread
    bool dead = false;    // UI thread: the session is gone, drop what still arrives
    bool ours = false;    // UI thread: the player holds a sound this session started
    bool pausedFlag = false;
    double pausedAt = 0.0;
    double pendingFrom = 0.0;   // UI thread: where the file request on its way starts
    std::atomic<bool> muted{false};

    std::atomic<uint64_t> gen{0};    // the entry on show
    std::atomic<uint64_t> bankGen{0}; // the bank on show
    std::atomic<uint64_t> play{0};   // the sound asked for

    // ---- the worker ----
    /// A job, and what it posts when it throws (the parser, the archive or the decoder):
    /// what it was asked for must not stay "loading".
    struct Job {
        std::function<void()> run;
        std::function<void(const std::string&)> fail;
    };
    std::thread thread;
    mutable std::mutex m;
    std::condition_variable cv, idle_cv;
    std::deque<Job> jobs;
    bool stop = false;
    bool running = false;

    // Worker-owned from here on.
    std::unique_ptr<AudioSource> source;
    Bytes entry;                                   // the entry's own bytes
    std::shared_ptr<const ex::BankIndexView> index;
    uint32_t bankFile = 0;                         // the bank on show and its bytes
    Bytes bankBytes;
    std::shared_ptr<const ex::BankView> bankView;
    bool echoAsked = false;                          // the game's echoes were looked for (once)
    std::shared_ptr<const ex::EchoSettings> echo;

    // ------------------------------------------------------------ plumbing --

    void submit(std::function<void()> job, std::function<void(const std::string&)> fail) {
        {
            std::lock_guard<std::mutex> lock(m);
            if (stop) return;
            jobs.push_back(Job{std::move(job), std::move(fail)});
            if (!thread.joinable()) thread = std::thread([this] { run(); });
        }
        cv.notify_one();
    }

    void run() {
        for (;;) {
            Job job;
            {
                std::unique_lock<std::mutex> lock(m);
                running = false;
                if (jobs.empty()) idle_cv.notify_all();
                cv.wait(lock, [this] { return stop || !jobs.empty(); });
                if (stop) return;
                job = std::move(jobs.front());
                jobs.pop_front();
                running = true;
            }
            std::string why;
            try {
                job.run();
                continue;
            } catch (const std::exception& e) {
                why = e.what();
            } catch (...) {
                why = "an unknown error";
            }
            // The job stopped half way: say so, so the view does not wait for it forever.
            try {
                if (job.fail) job.fail(why.empty() ? std::string("an unknown error") : why);
            } catch (...) {
            }
        }
    }

    // UI thread: the clip this session started stops and is let go of.
    void release_clip() {
        if (ours && env.player.stop) env.player.stop();
        ours = false;
        pausedFlag = false;
        pausedAt = 0.0;
    }

    /// What a play job posts when it throws.
    std::function<void(const std::string&)> play_failure(uint64_t g, uint64_t p) {
        return [self = shared_from_this(), g, p](const std::string& why) {
            self->post(g, [self, p, why](AudioState& s) {
                if (self->play.load() != p) return;
                s.playback.loading = false;
                s.playback.error = "it did not play: " + why;
                ++s.playback.serial;
            });
        };
    }

    /// What an export job posts when it throws.
    std::function<void(const std::string&)> export_failure(uint64_t g) {
        return [self = shared_from_this(), g](const std::string& why) {
            self->post(g, [why](AudioState& s) {
                s.notice = "The export failed: " + why;
                s.notice_is_error = true;
            });
        };
    }

    bool stale(uint64_t g) const { return gen.load() != g; }

    void post(uint64_t g, std::function<void(AudioState&)> update) {
        if (!env.post) return;
        env.post([self = shared_from_this(), g, update = std::move(update)] {
            if (self->dead || self->gen.load() != g) return;
            update(self->state);
            ++self->state.serial;
            if (self->env.changed) self->env.changed();
        });
    }

    bool ensure_source() {
        if (!source && env.open) source = env.open();
        return source != nullptr;
    }

    // ----------------------------------------------------------- the jobs --

    void job_open_index(uint64_t g, Bytes bytes) {
        if (stale(g)) return;
        entry = bytes;
        bankFile = 0;
        bankBytes.reset();
        bankView.reset();
        auto view = std::make_shared<ex::BankIndexView>(ex::read_bank_index(bytes->data(), bytes->size()));
        index = view;
        if (stale(g)) return;
        post(g, [view](AudioState& s) {
            s.index = view;
            s.loading = false;
            if (!view->ok) s.error = "This bank index did not read: " + view->error;
            if (!view->note.empty()) {
                s.notice = view->note;
                s.notice_is_error = false;
            }
        });
        if (!view->ok || !ensure_source()) return;
        // Which named bank files this archive has: one lookup each, by file id.
        auto presence = std::make_shared<BankPresence>(view->languages.size());
        for (size_t l = 0; l < view->languages.size(); ++l) {
            if (stale(g)) return;
            (*presence)[l] = source->files_present(view->languages[l].banks);
        }
        if (stale(g)) return;
        post(g, [presence](AudioState& s) { s.presence = presence; });
    }

    void job_select_bank(uint64_t g, uint64_t bg, uint32_t file) {
        if (stale(g) || bankGen.load() != bg) return;
        const auto fail = [&](std::string why) {
            post(g, [this, bg, why = std::move(why)](AudioState& s) {
                if (bankGen.load() != bg) return;
                s.bank_loading = false;
                s.bank_error = why;
            });
        };
        if (!ensure_source()) return fail("The archive did not open.");
        std::vector<uint8_t> bytes = source->read_file(file);
        if (stale(g) || bankGen.load() != bg) return;
        if (bytes.empty()) return fail("File " + std::to_string(file) + " is not in this archive.");
        job_bank(g, bg, file, std::make_shared<const std::vector<uint8_t>>(std::move(bytes)));
    }

    void job_bank(uint64_t g, uint64_t bg, uint32_t file, Bytes bytes) {
        if (stale(g) || bankGen.load() != bg) return;
        auto view = std::make_shared<ex::BankView>(ex::read_bank(bytes->data(), bytes->size()));
        bankFile = file;
        bankBytes = std::move(bytes);
        bankView = view;
        post(g, [this, bg, view](AudioState& s) {
            if (bankGen.load() != bg) return;
            s.bank_view = view;
            s.bank_loading = false;
            if (!view->ok) s.bank_error = "This voice bank did not read: " + view->error;
            ++s.bank_serial;
        });
        if (!view->ok || !ensure_source()) return;
        // The spoken lines follow: the first bank of a session builds the voice map.
        std::vector<BankLine> lines = source->bank_lines(*bankBytes);
        if (stale(g) || bankGen.load() != bg || lines.empty()) return;
        post(g, [this, bg, lines = std::move(lines)](AudioState& s) {
            if (bankGen.load() != bg) return;
            s.bank_lines = lines;
            ++s.bank_serial;
        });
    }

    void job_describe(uint64_t g, std::vector<uint32_t> fileIds) {
        if (stale(g) || !ensure_source()) return;
        std::unordered_map<uint32_t, ScriptFileFacts> found;
        const std::vector<uint8_t> present = source->files_present(fileIds);
        for (size_t i = 0; i < fileIds.size(); ++i) {
            if (stale(g)) return;
            ScriptFileFacts f;
            f.known = true;
            f.present = i < present.size() && present[i];
            if (f.present) {
                // Indexed but unreadable is a failed lookup (asked again later), never
                // "not in this archive".
                try {
                    const std::vector<uint8_t> bytes = source->read_file(fileIds[i]);
                    if (bytes.empty()) {
                        f.error = "the archive lists file " + std::to_string(fileIds[i]) + " but it read empty";
                    } else {
                        f.info = ex::read_sound_file(bytes.data(), bytes.size());
                        if (f.info.found) f.extension = audio_extension(f.info.codec);
                    }
                } catch (const std::exception& e) {
                    f.error = e.what()[0] ? std::string(e.what()) : std::string("an unknown error");
                }
                if (!f.error.empty()) f.present = false;
            }
            found.emplace(fileIds[i], std::move(f));
        }
        post(g, [found = std::move(found)](AudioState& s) {
            for (const auto& kv : found) s.facts[kv.first] = kv.second;
            ++s.facts_serial;
        });
    }

    /// The scripts @p own uses, the shared ones apart, and all their handlers ready to run. Only what was read is shown: a file that is
    /// missing, is the script itself or does not read is left out.
    void job_shared(uint64_t g, const ex::SoundScriptView& own, const std::vector<uint8_t>& ownBytes, const nlohmann::json& tpl) {
        if (stale(g)) return;
        // One that does not read is not said here; the References tab keeps the link.
        const auto read = [&](uint32_t file) {
            return stale(g) || !ensure_source() ? std::vector<uint8_t>() : source->read_file(file);
        };
        std::vector<SharedScript> found;
        for (ex::SharedSoundScript& s : ex::read_shared_scripts(own, ownBytes, read, tpl))
            found.push_back({s.from.label, s.from.fileId, std::make_shared<ex::SoundScriptView>(std::move(s.view))});
        std::vector<SharedScript> uses = found;
        for (ex::SharedSoundScript& s : ex::read_shared_scripts(own, ownBytes, read, tpl, true))
            if (std::none_of(found.begin(), found.end(), [&](const SharedScript& f) { return f.fileId == s.from.fileId; }))
                uses.push_back({s.from.label, s.from.fileId, std::make_shared<ex::SoundScriptView>(std::move(s.view))});
        if (stale(g) || (uses.empty() && own.handlers.empty())) return;
        auto programs = std::make_shared<const ScriptPrograms>(script_programs(own, uses));
        post(g, [found = std::move(found), uses = std::move(uses), programs](AudioState& s) {
            s.shared = found;
            s.uses = uses;
            s.programs = programs;
            ++s.shared_serial;
        });
    }

    /// The game's echoes, from its one settings script: read with the first script, then kept.
    void job_echo(uint64_t g, const nlohmann::json& tpl) {
        if (stale(g)) return;
        if (!echoAsked && ensure_source()) {
            echoAsked = true;
            // An archive without them, or one that does not answer, only leaves the switch out.
            try {
                const std::vector<uint8_t> bytes = source->read_file(ex::kAudioSettingsFile);
                auto got = std::make_shared<ex::EchoSettings>(bytes.empty() ? ex::EchoSettings{} : ex::read_echo_settings(bytes, tpl));
                if (got->ok) echo = std::move(got);
            } catch (const std::exception&) {}
        }
        if (echo) post(g, [echo = echo](AudioState& s) { s.echo = echo; });
    }

    /// The encoded audio file of what is asked: a bank's sound, or a sound file.
    bool audio_of(int bankSound, uint32_t fileId, std::vector<uint8_t>& audio, std::string& codec, std::string& why) {
        if (bankSound >= 0) {
            if (!bankView || static_cast<size_t>(bankSound) >= bankView->sounds.size()) {
                why = "the bank is no longer open";
                return false;
            }
            const ex::BankSound& s = bankView->sounds[static_cast<size_t>(bankSound)];
            if (s.state != ex::BankSoundState::Playable && s.state != ex::BankSoundState::ExportOnly) {
                why = s.status.empty() ? std::string("no audio file in this slot") : s.status;
                return false;
            }
            if (!bankBytes || s.offset + s.size > bankBytes->size()) {
                why = "the slot runs past the bank";
                return false;
            }
            audio.assign(bankBytes->begin() + static_cast<std::ptrdiff_t>(s.offset),
                         bankBytes->begin() + static_cast<std::ptrdiff_t>(s.offset + s.size));
            codec = s.codec;
            return true;
        }
        if (!ensure_source()) {
            why = "the archive did not open";
            return false;
        }
        const std::vector<uint8_t> bytes = source->read_file(fileId);
        if (bytes.empty()) {
            why = "file " + std::to_string(fileId) + " is not in this archive";
            return false;
        }
        const ex::SoundFileInfo info = ex::read_sound_file(bytes.data(), bytes.size(), &audio);
        if (!info.found) {
            why = info.status.empty() ? std::string("no audio in this file") : info.status;
            return false;
        }
        codec = info.codec;
        return true;
    }

    /// @p bg: the bank generation a bank sound was asked on (unused for a file).
    bool play_stale(uint64_t g, uint64_t p, uint64_t bg, int bankSound) const {
        return stale(g) || play.load() != p || (bankSound >= 0 && bankGen.load() != bg);
    }

    /// The player's playback generation now (0 with no player to ask).
    uint64_t player_generation() const { return env.player.generation ? env.player.generation() : 0; }

    void job_play(uint64_t g, uint64_t p, uint64_t bg, int bankSound, uint32_t fileId, AudioTuning tuning, double from,
                  uint64_t pg) {
        if (play_stale(g, p, bg, bankSound)) return;
        std::vector<uint8_t> audio;
        std::string codec, why;
        auto pcm = std::make_shared<castlemist::snd::Pcm>();
        bool ok = audio_of(bankSound, fileId, audio, codec, why);
        // A slower rate makes the clip longer: the decode keeps what still fits the
        // ceiling once resampled, and the resample is held to the same ceiling.
        const size_t keep = castlemist::snd::samples_before_pitch(castlemist::snd::kMaxDecodedSamples, tuning.pitch);
        if (ok && !(env.decode && env.decode(audio.data(), audio.size(), *pcm, keep))) {
            ok = false;
            why = codec.empty() ? std::string("it did not decode") : codec + " that did not decode";
        }
        // One pass of the file, in the file's own time: the start offset is a place in it.
        const double pass = ok ? pcm->seconds() : 0.0;
        if (ok && tuning.pitch != 1.0f && !castlemist::snd::resample_pitch(*pcm, tuning.pitch)) {
            ok = false;
            why = "it did not resample";
        }
        if (play_stale(g, p, bg, bankSound)) return;
        unsigned plays = 1;
        const double rate = std::clamp(static_cast<double>(tuning.pitch), static_cast<double>(castlemist::snd::kMinPitch),
                                       static_cast<double>(castlemist::snd::kMaxPitch));
        if (ok) {
            // A loop: the whole file in a row, for about a minute. The start offset then
            // skips into the first pass only, and the fades run over all of it.
            const double one = pcm->seconds();
            const int fill = one > 0.0 ? static_cast<int>(std::min(std::ceil(kPreviewLoopSeconds / one), static_cast<double>(kPreviewLoopsMax))) : 1;
            plays = castlemist::snd::repeat(*pcm, static_cast<unsigned>(std::max(1, std::min({tuning.plays, fill, kPreviewLoopsMax}))));
            if (pass > 0.0 && std::isfinite(tuning.start) && tuning.start > 0.0f)
                castlemist::snd::trim_start(*pcm, std::fmod(static_cast<double>(tuning.start), pass) / rate);
            castlemist::snd::apply_fades(*pcm, tuning.fadeIn, tuning.fadeOut);
            castlemist::snd::apply_gain(*pcm, tuning.volume);
            castlemist::snd::apply_reverb(*pcm, tuning.echo, tuning.echoSend);
        }
        if (ok && muted.load()) std::fill(pcm->samples.begin(), pcm->samples.end(), int16_t{0});
        const uint64_t bytes = audio.size();
        post(g, [this, p, bg, bankSound, ok, why, codec, bytes, pcm, tuning, plays, from, pg](AudioState& s) {
            if (play.load() != p || (bankSound >= 0 && bankGen.load() != bg)) return;
            AudioPlayback& b = s.playback;
            b.loading = false;
            ++b.serial;
            // The entry it was asked for was replaced since (a selection, a loose file,
            // another archive): the player is the new entry's now, and stays so.
            if (player_generation() != pg) return;
            if (!ok) {
                b.error = why;
                return;
            }
            b.codec = codec;
            b.bytes = bytes;
            b.seconds = pcm->seconds();
            b.channels = pcm->channels;
            b.sampleRate = pcm->sampleRate;
            b.tuning = tuning;
            b.plays = static_cast<int>(plays);
            pausedFlag = false;
            pausedAt = 0.0;
            if (env.player.start && env.player.start(std::move(*pcm))) {
                b.ready = true;
                ours = true;
                if (from > 0.0 && env.player.seek) env.player.seek(from);
            } else {
                b.error = "the audio device did not open";
            }
        });
    }

    void job_export(uint64_t g, int bankSound, uint32_t fileId, std::wstring path) {
        if (stale(g)) return;
        std::vector<uint8_t> audio;
        std::string codec, why;
        bool published = false;
        bool ok = audio_of(bankSound, fileId, audio, codec, why) &&
                  write_file(path, audio.data(), audio.size(), why, published);
        std::string notice = ok          ? "Exported " + audio_size_label(audio.size()) + " of " + codec + " to " + utf8_of(path)
                             : published ? "Written to " + utf8_of(path) + ", but closing failed: " + why
                                         : "The export failed: " + why;
        post(g, [ok, notice = std::move(notice)](AudioState& s) {
            s.notice = notice;
            s.notice_is_error = !ok;
        });
    }
};

AudioSession::AudioSession(Env env) : impl_(std::make_shared<Impl>()) { impl_->env = std::move(env); }

AudioSession::~AudioSession() {
    Impl& i = *impl_;
    if (i.ours && i.env.player.stop) i.env.player.stop();
    i.dead = true;
    ++i.gen;
    // The queued jobs hold the Impl that holds the queue: dropped here, or it never goes.
    std::deque<Impl::Job> dropped;
    {
        std::lock_guard<std::mutex> lock(i.m);
        i.stop = true;
        dropped.swap(i.jobs);
    }
    i.cv.notify_all();
    if (i.thread.joinable()) i.thread.join();
    dropped.clear();
}

const AudioState& AudioSession::state() const { return impl_->state; }

namespace {

/// A fresh state for a new entry: the serials go on, so the views redraw.
AudioState fresh_state(const AudioState& old, int kind, uint32_t base) {
    AudioState s;
    s.kind = kind;
    s.base = base;
    s.loading = kind != 0;
    s.serial = old.serial + 1;
    s.bank_serial = old.bank_serial + 1;
    s.facts_serial = old.facts_serial + 1;
    s.shared_serial = old.shared_serial + 1;
    s.playback.serial = old.playback.serial + 1;
    return s;
}

} // namespace

void AudioSession::open_bank(uint32_t base, Bytes bytes) {
    Impl& i = *impl_;
    stop();
    const uint64_t g = ++i.gen;
    const uint64_t bg = ++i.bankGen;
    ++i.play;
    i.state = fresh_state(i.state, 3, base);
    i.state.loading = false;
    i.state.bank_loading = true;
    if (!bytes) bytes = std::make_shared<const std::vector<uint8_t>>();
    i.submit([impl = impl_, g, bg, bytes] {
        impl->entry.reset();
        impl->index.reset();
        impl->job_bank(g, bg, 0, bytes);
    }, [impl = impl_, g](const std::string& why) {
        impl->post(g, [why](AudioState& s) {
            s.bank_loading = false;
            s.bank_error = "The bank did not read: " + why;
            ++s.bank_serial;
        });
    });
    if (i.env.changed) i.env.changed();
}

void AudioSession::open_index(uint32_t base, Bytes bytes) {
    Impl& i = *impl_;
    stop();
    const uint64_t g = ++i.gen;
    ++i.bankGen;
    ++i.play;
    i.state = fresh_state(i.state, 1, base);
    if (!bytes) bytes = std::make_shared<const std::vector<uint8_t>>();
    i.submit([impl = impl_, g, bytes] { impl->job_open_index(g, bytes); },
             [impl = impl_, g](const std::string& why) {
                 impl->post(g, [why](AudioState& s) {
                     s.loading = false;
                     if (!s.index) {
                         s.error = "This bank index did not read: " + why;
                     } else {
                         // The index read; the archive did not say which bank files it has.
                         s.presence_error = why;
                         s.notice = "Which bank files this archive has could not be looked up: " + why;
                         s.notice_is_error = true;
                     }
                 });
             });
    if (i.env.changed) i.env.changed();
}

void AudioSession::open_script(uint32_t base, Bytes bytes) {
    Impl& i = *impl_;
    stop();
    const uint64_t g = ++i.gen;
    ++i.bankGen;
    ++i.play;
    i.state = fresh_state(i.state, 2, base);
    if (!bytes) bytes = std::make_shared<const std::vector<uint8_t>>();
    i.submit([impl = impl_, g, bytes] {
        if (impl->stale(g)) return;
        impl->entry = bytes;
        impl->bankView.reset();
        impl->bankBytes.reset();
        impl->bankFile = 0;
        // Asked again for every script: File > Load Struct JSON may have replaced it.
        const std::shared_ptr<const nlohmann::json> tpl = impl->env.tpl ? impl->env.tpl() : nullptr;
        if (!tpl) {
            impl->post(g, [](AudioState& s) {
                s.loading = false;
                s.error = "No struct template is loaded (File > Load Struct JSON).";
            });
            return;
        }
        auto view = std::make_shared<ex::SoundScriptView>(ex::read_sound_script(*bytes, *tpl));
        impl->post(g, [view](AudioState& s) {
            s.script = view;
            s.loading = false;
            if (!view->ok) s.error = "This sound script did not read: " + view->error;
        });
        if (view->ok) {
            impl->job_shared(g, *view, *bytes, *tpl);
            impl->job_echo(g, *tpl);
        }
    }, [impl = impl_, g](const std::string& why) {
        impl->post(g, [why](AudioState& s) {
            s.loading = false;
            if (!s.script) s.error = "This sound script did not read: " + why;
        });
    });
    if (i.env.changed) i.env.changed();
}

void AudioSession::close() {
    Impl& i = *impl_;
    if (i.state.kind == 0) return;
    stop();
    ++i.gen;
    ++i.bankGen;
    ++i.play;
    i.state = fresh_state(i.state, 0, 0);
    i.submit([impl = impl_] {
        impl->entry.reset();
        impl->index.reset();
        impl->bankView.reset();
        impl->bankBytes.reset();
        impl->bankFile = 0;
    }, nullptr);
    if (i.env.changed) i.env.changed();
}

void AudioSession::select_bank(int bank, int language) {
    Impl& i = *impl_;
    if (i.state.kind != 1 || !i.state.index || bank < 0 || language < 0) return;
    if (bank == i.state.bank && language == i.state.language) return;
    const uint32_t file = i.state.index->bank_file(static_cast<uint32_t>(language), static_cast<uint32_t>(bank));
    const uint64_t g = i.gen.load();
    const uint64_t bg = ++i.bankGen;
    // A voice of the bank on show still being decoded does not start over the new one.
    if (i.state.playback.loading && i.state.playback.bank_sound >= 0) {
        ++i.play;
        i.state.playback.loading = false;
        ++i.state.playback.serial;
    }
    i.state.bank = bank;
    i.state.language = language;
    i.state.bank_file = file;
    i.state.bank_view.reset();
    i.state.bank_lines.clear();
    i.state.bank_error.clear();
    i.state.bank_loading = file != 0;
    if (!file) {
        const auto& langs = i.state.index->languages;
        i.state.bank_error = "The index names no " +
                             (static_cast<size_t>(language) < langs.size() ? langs[static_cast<size_t>(language)].name : std::string("such"))
                             + " bank file for bank " + std::to_string(bank) + ".";
    }
    ++i.state.bank_serial;
    ++i.state.serial;
    if (file)
        i.submit([impl = impl_, g, bg, file] { impl->job_select_bank(g, bg, file); },
                 [impl = impl_, g, bg](const std::string& why) {
                     impl->post(g, [impl, bg, why](AudioState& s) {
                         if (impl->bankGen.load() != bg) return;
                         s.bank_loading = false;
                         s.bank_error = "The bank did not read: " + why;
                         ++s.bank_serial;
                     });
                 });
    if (i.env.changed) i.env.changed();
}

void AudioSession::describe_files(const std::vector<uint32_t>& fileIds) {
    Impl& i = *impl_;
    if (i.state.kind == 0) return;
    std::vector<uint32_t> todo;
    for (uint32_t f : fileIds) {
        if (!f || std::find(todo.begin(), todo.end(), f) != todo.end()) continue;
        auto it = i.state.facts.find(f);
        // A lookup that failed is asked again; one that answered, or is on its way, is not.
        if (it != i.state.facts.end() && it->second.error.empty()) continue;
        if (it != i.state.facts.end()) i.state.facts.erase(it);
        todo.push_back(f);
        // Marked as asked for, so a redraw does not ask again; `known` stays false.
        i.state.facts.emplace(f, ScriptFileFacts{});
    }
    if (todo.empty()) return;
    const uint64_t g = i.gen.load();
    auto asked = std::make_shared<const std::vector<uint32_t>>(std::move(todo));
    i.submit([impl = impl_, g, asked] { impl->job_describe(g, *asked); },
             [impl = impl_, g, asked](const std::string& why) {
                 impl->post(g, [asked, why](AudioState& s) {
                     for (uint32_t f : *asked) {
                         ScriptFileFacts& x = s.facts[f];
                         if (x.known) continue;
                         x = ScriptFileFacts{};
                         x.known = true;
                         x.error = why;   // failed, not absent: asked again later
                     }
                     ++s.facts_serial;
                 });
             });
}

void AudioSession::play_bank_sound(int index, std::string label) {
    Impl& i = *impl_;
    if (!i.state.bank_view || index < 0) return;
    // The clip playing now stops: a request that fails must not leave it running with
    // nothing to stop it by.
    i.release_clip();
    const uint64_t g = i.gen.load();
    const uint64_t p = ++i.play;
    const uint64_t bg = i.bankGen.load();
    const uint64_t pg = i.player_generation();
    AudioPlayback& b = i.state.playback;
    const uint64_t serial = b.serial;
    b = AudioPlayback{};
    b.serial = serial + 1;
    b.loading = true;
    b.label = std::move(label);
    b.fileId = i.state.bank_file;
    b.bank_sound = index;
    ++i.state.serial;
    i.submit([impl = impl_, g, p, bg, index, pg] { impl->job_play(g, p, bg, index, 0, AudioTuning{}, 0.0, pg); },
             i.play_failure(g, p));
    if (i.env.changed) i.env.changed();
}

void AudioSession::play_file(uint32_t fileId, std::string label, AudioTuning tuning, double from) {
    Impl& i = *impl_;
    if (i.state.kind == 0 || !fileId) return;
    i.release_clip();
    const uint64_t g = i.gen.load();
    const uint64_t p = ++i.play;
    const uint64_t pg = i.player_generation();
    AudioPlayback& b = i.state.playback;
    const uint64_t serial = b.serial;
    b = AudioPlayback{};
    b.serial = serial + 1;
    b.loading = true;
    b.label = std::move(label);
    b.fileId = fileId;
    b.tuning = tuning;
    i.pendingFrom = from;
    ++i.state.serial;
    i.submit([impl = impl_, g, p, fileId, tuning, from, pg] { impl->job_play(g, p, 0, -1, fileId, tuning, from, pg); },
             i.play_failure(g, p));
    if (i.env.changed) i.env.changed();
}

void AudioSession::export_bank_sound(int index, const std::wstring& path) {
    Impl& i = *impl_;
    if (!i.state.bank_view || index < 0 || path.empty()) return;
    const uint64_t g = i.gen.load();
    i.submit([impl = impl_, g, index, path] { impl->job_export(g, index, 0, path); }, i.export_failure(g));
}

void AudioSession::export_file(uint32_t fileId, const std::wstring& path) {
    Impl& i = *impl_;
    if (i.state.kind == 0 || !fileId || path.empty()) return;
    const uint64_t g = i.gen.load();
    i.submit([impl = impl_, g, fileId, path] { impl->job_export(g, -1, fileId, path); }, i.export_failure(g));
}

void AudioSession::stop() {
    Impl& i = *impl_;
    ++i.play;   // a sound still being decoded does not start
    if (i.state.playback.loading) {
        i.state.playback.loading = false;
        ++i.state.playback.serial;
        ++i.state.serial;
    }
    // The sound is let go of: Play on a row starts one again.
    i.release_clip();
    if (i.state.playback.ready) {
        i.state.playback.ready = false;
        ++i.state.playback.serial;
        ++i.state.serial;
    }
}

void AudioSession::retune(AudioTuning tuning) {
    Impl& i = *impl_;
    const AudioPlayback& b = i.state.playback;
    if (b.bank_sound >= 0 || b.fileId == 0 || b.tuning == tuning) return;
    if (b.loading) {
        // Still decoding with the old values: a new request takes its place.
        play_file(b.fileId, b.label, tuning, i.pendingFrom);
        return;
    }
    if (!b.ready || !(playing() || paused())) return;
    // A paused clip plays on too: the change is there to be heard.
    const double source = position() * std::max(0.01f, b.tuning.pitch);
    play_file(b.fileId, b.label, tuning, source / std::max(0.01f, tuning.pitch));
}

void AudioSession::toggle_pause(const AudioTuning* want) {
    Impl& i = *impl_;
    if (!i.ours || !i.state.playback.ready) return;
    const AudioPlayback& b = i.state.playback;
    if (want && !i.pausedFlag && !playing() && b.bank_sound < 0 && b.fileId != 0 && !(b.tuning == *want)) {
        // It ran to its end with values since changed: decoded again, from the start.
        play_file(b.fileId, b.label, *want, 0.0);
        return;
    }
    if (i.pausedFlag) {
        i.pausedFlag = false;
        if (i.env.player.seek) i.env.player.seek(i.pausedAt);
    } else if (playing()) {
        i.pausedAt = position();
        i.pausedFlag = true;
        if (i.env.player.stop) i.env.player.stop();
    } else if (i.env.player.seek) {
        i.env.player.seek(0.0);   // it ran to its end: Play starts it again
    }
    ++i.state.serial;
    if (i.env.changed) i.env.changed();
}

void AudioSession::seek(double seconds) {
    Impl& i = *impl_;
    if (!i.ours || !i.state.playback.ready) return;
    if (i.pausedFlag) {
        i.pausedAt = std::clamp(seconds, 0.0, duration());
        return;
    }
    if (i.env.player.seek) i.env.player.seek(std::max(0.0, seconds));
}

bool AudioSession::playing() const {
    const Impl& i = *impl_;
    return i.ours && !i.pausedFlag && i.env.player.playing && i.env.player.playing();
}

bool AudioSession::paused() const { return impl_->ours && impl_->pausedFlag; }

double AudioSession::position() const {
    const Impl& i = *impl_;
    if (!i.ours) return 0.0;
    if (i.pausedFlag) return i.pausedAt;
    return i.env.player.position ? i.env.player.position() : 0.0;
}

double AudioSession::duration() const {
    const Impl& i = *impl_;
    if (!i.ours) return 0.0;
    return i.env.player.duration ? i.env.player.duration() : 0.0;
}

void AudioSession::set_muted(bool muted) { impl_->muted.store(muted); }

void AudioSession::drain() {
    Impl& i = *impl_;
    std::unique_lock<std::mutex> lock(i.m);
    i.idle_cv.wait(lock, [&i] { return i.jobs.empty() && !i.running; });
}

bool AudioSession::idle() const {
    const Impl& i = *impl_;
    std::lock_guard<std::mutex> lock(i.m);
    return i.jobs.empty() && !i.running;
}

AudioSession::Env audio_session_env(const std::string& datPath) {
    AudioSession::Env env;
    env.open = [datPath] { return audio_dat_source(datPath); };
    env.tpl = [] { return castlemist::tpl::get_or_auto_load(); };
    env.decode = [](const uint8_t* d, size_t n, castlemist::snd::Pcm& out, size_t maxSamples) {
        return castlemist::snd::decode(d, n, out, maxSamples);
    };
    env.player.start = [](castlemist::snd::Pcm&& pcm) { return castlemist::snd::play_decoded(std::move(pcm)); };
    env.player.stop = [] { castlemist::snd::stop(); };
    env.player.seek = [](double s) { return castlemist::snd::seek(s); };
    env.player.playing = [] { return castlemist::snd::is_playing(); };
    env.player.position = [] { return castlemist::snd::position_seconds(); };
    env.player.duration = [] { return castlemist::snd::duration_seconds(); };
    env.player.generation = [] { return castlemist::snd::playback_generation(); };
    return env;
}

} // namespace castlemist::ui::shell
