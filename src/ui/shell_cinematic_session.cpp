/// @file
/// @brief The cinematic viewer's session (castlemist/ui/shell_cinematic.h): one worker
///        thread that reads the scene, looks up its files and voices, and reads and
///        decodes a voice to play.
///
/// Threads, as in the audio viewers' session (shell_audio_session.cpp). The public
/// calls run on the UI thread: they bump a generation and queue a job. The worker owns
/// the archive handle; what it finds goes back through Env::post as a closure over
/// CinematicState, dropped when the generation has moved on. CinematicState and the
/// player are only ever touched on the UI thread.

#include "castlemist/ui/shell_cinematic.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>

#include "castlemist/extract/audio_view.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/gw2dat.h"

namespace castlemist::ui::shell {
namespace {

namespace ex = castlemist::extract;
using Bytes = std::shared_ptr<const std::vector<uint8_t>>;

/// The archive, opened on the worker at the first read.
class DatSource final : public CineSource {
public:
    DatSource(std::string path, std::vector<uint32_t> indexBases) : path_(std::move(path)), indexBases_(std::move(indexBases)) {}

    ex::CinematicLookup lookup(const std::vector<uint32_t>& voiceIds, const std::vector<uint32_t>& fileIds) override {
        return ex::cinematic_lookup(voiceIds, fileIds, path_);
    }

    std::vector<uint8_t> voice_audio(uint32_t voiceId, std::string& codec, std::string& why) override {
        codec.clear();
        why.clear();
        if (!voiceId) {
            why = "no voice";
            return {};
        }
        if (indexBases_.empty()) {
            why = "the index lists no voice bank index (ABIX)";
            return {};
        }
        ensure();
        // Bank N holds voice ids 10 N to 10 N + 9 (docs/research/gw2-audio-banks.md). Each
        // index the archive has is tried in turn; the game's English slot is 0.
        const uint32_t bank = voiceId / 10;
        for (size_t i = 0; i < indexBases_.size(); ++i) {
            const ex::BankIndexView* index = index_at(i);
            if (!index || !index->ok) continue;
            const uint32_t file = index->bank_file(0, bank);
            if (!file) continue;
            const std::vector<uint8_t> bytes = read_file(file);
            if (bytes.empty()) {
                why = "bank file " + std::to_string(file) + " is not in this archive";
                continue;
            }
            const ex::BankView view = ex::read_bank(bytes.data(), bytes.size());
            if (!view.ok) {
                why = "bank file " + std::to_string(file) + " did not read: " + view.error;
                continue;
            }
            for (const ex::BankSound& s : view.sounds) {
                if (s.voiceId != voiceId) continue;
                if (s.state != ex::BankSoundState::Playable) {
                    why = s.status.empty() ? std::string("the voice's slot holds no playable audio") : s.status;
                    return {};
                }
                if (s.offset + s.size > bytes.size()) {
                    why = "the slot runs past the bank";
                    return {};
                }
                codec = s.codec;
                return std::vector<uint8_t>(bytes.begin() + static_cast<std::ptrdiff_t>(s.offset),
                                            bytes.begin() + static_cast<std::ptrdiff_t>(s.offset + s.size));
            }
            why = "bank " + std::to_string(bank) + " has no slot for voice " + std::to_string(voiceId);
        }
        if (why.empty()) why = "no bank index names bank " + std::to_string(bank);
        return {};
    }

private:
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
    std::vector<uint8_t> read_row(uint32_t base) {
        if (!base || base - 1 >= dat_.mft_data_list.size()) return {};
        const MftData& e = dat_.mft_data_list[base - 1];
        const std::vector<uint8_t> raw = read_entry_bytes(dat_.file_info.file_path, e);
        return castlemist::cmp::decode_entry(raw, e.compression_flag != 0);
    }
    std::vector<uint8_t> read_file(uint32_t fileId) { return read_row(fileId ? get_by_base_id(dat_, fileId) : 0); }
    const ex::BankIndexView* index_at(size_t i) {
        if (indexes_.size() < indexBases_.size()) indexes_.resize(indexBases_.size());
        if (!indexes_[i]) {
            const std::vector<uint8_t> b = read_row(indexBases_[i]);
            indexes_[i] = std::make_unique<ex::BankIndexView>(ex::read_bank_index(b.data(), b.size()));
        }
        return indexes_[i].get();
    }

    std::string path_;
    std::vector<uint32_t> indexBases_;
    std::vector<std::unique_ptr<ex::BankIndexView>> indexes_;
    Gw2Dat dat_;
    bool opened_ = false;
};

} // namespace

std::unique_ptr<CineSource> cine_dat_source(const std::string& datPath, uint32_t bankIndexBase) {
    std::vector<uint32_t> bases;
    if (bankIndexBase) bases.push_back(bankIndexBase);
    return std::make_unique<DatSource>(datPath, std::move(bases));
}

struct CinematicSession::Impl : std::enable_shared_from_this<CinematicSession::Impl> {
    Env env;
    CinematicState state;  // UI thread
    bool dead = false;
    bool ours = false;     // the player holds a voice this session started
    std::atomic<bool> muted{false};
    std::atomic<uint64_t> gen{0};
    std::atomic<uint64_t> play{0};

    struct Job {
        std::function<void()> run;
        std::function<void(const std::string&)> fail;
    };
    std::thread thread;
    mutable std::mutex m;
    std::condition_variable cv, idle_cv;
    std::deque<Job> jobs;
    bool stop_flag = false;
    bool running = false;

    std::unique_ptr<CineSource> source;  // worker

    void submit(std::function<void()> job, std::function<void(const std::string&)> fail) {
        {
            std::lock_guard<std::mutex> lock(m);
            if (stop_flag) return;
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
                cv.wait(lock, [this] { return stop_flag || !jobs.empty(); });
                if (stop_flag) return;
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
            try {
                if (job.fail) job.fail(why.empty() ? std::string("an unknown error") : why);
            } catch (...) {
            }
        }
    }

    bool stale(uint64_t g) const { return gen.load() != g; }

    void post(uint64_t g, std::function<void(CinematicState&)> update) {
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

    void release_clip() {
        if (ours && env.player.stop) env.player.stop();
        ours = false;
    }

    void job_open(uint64_t g, Bytes bytes) {
        if (stale(g)) return;
        auto view = std::make_shared<ex::CinematicView>(ex::read_cinematic(*bytes));
        std::vector<ex::CinematicLine> lines;
        std::vector<int> unplaced;
        std::vector<ex::CinematicResource> resources;
        if (view->ok) {
            lines = ex::cinematic_dialogue(*view);
            unplaced = ex::cinematic_unplaced_texts(*view);
            resources = ex::cinematic_resources(*view);
        }
        if (stale(g)) return;
        post(g, [view, lines, unplaced, resources](CinematicState& s) {
            s.view = view;
            s.lines = lines;
            s.unplaced = unplaced;
            s.resources = resources;
            s.loading = false;
            if (!view->ok) s.error = view->error;
        });
        if (!view->ok) return;
        // What the archive says of the files and the voices, after the scene shows.
        std::vector<uint32_t> files;
        for (const auto& r : resources) files.push_back(r.fileId);
        std::set<uint32_t> voiceSet;
        for (const auto& t : view->text)
            if (t.voiceId) voiceSet.insert(t.voiceId);
        std::vector<uint32_t> voices(voiceSet.begin(), voiceSet.end());
        if (files.empty() && voices.empty()) {
            post(g, [](CinematicState& s) {
                s.lookup_done = true;
                ++s.lookup_serial;
            });
            return;
        }
        if (!ensure_source()) return;
        ex::CinematicLookup found = source->lookup(voices, files);
        if (stale(g)) return;
        post(g, [found = std::move(found)](CinematicState& s) {
            s.kinds = found.kinds;
            s.voices = found.voices;
            s.lookup_error = found.error;
            s.lookup_done = true;
            ++s.lookup_serial;
        });
    }

    /// The player's playback generation now (0 with no player to ask).
    uint64_t player_generation() const { return env.player.generation ? env.player.generation() : 0; }

    void job_play(uint64_t g, uint64_t p, uint32_t voiceId, uint64_t pg) {
        if (stale(g) || play.load() != p) return;
        std::string codec, why;
        bool ok = ensure_source();
        std::vector<uint8_t> audio;
        if (ok) audio = source->voice_audio(voiceId, codec, why);
        else why = "the archive did not open";
        ok = ok && !audio.empty();
        auto pcm = std::make_shared<castlemist::snd::Pcm>();
        if (ok && !(env.decode && env.decode(audio.data(), audio.size(), *pcm))) {
            ok = false;
            why = codec.empty() ? std::string("it did not decode") : codec + " that did not decode";
        }
        if (stale(g) || play.load() != p) return;
        if (ok && muted.load()) std::fill(pcm->samples.begin(), pcm->samples.end(), int16_t{0});
        post(g, [this, p, ok, why, codec, pcm, pg](CinematicState& s) {
            if (play.load() != p) return;
            CinePlayback& b = s.playback;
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
            b.seconds = pcm->seconds();
            if (env.player.start && env.player.start(std::move(*pcm))) {
                b.ready = true;
                ours = true;
            } else {
                b.error = "the audio device did not open";
            }
        });
    }
};

CinematicSession::CinematicSession(Env env) : impl_(std::make_shared<Impl>()) { impl_->env = std::move(env); }

CinematicSession::~CinematicSession() {
    Impl& i = *impl_;
    i.release_clip();
    i.dead = true;
    ++i.gen;
    std::deque<Impl::Job> dropped;
    {
        std::lock_guard<std::mutex> lock(i.m);
        i.stop_flag = true;
        dropped.swap(i.jobs);
    }
    i.cv.notify_all();
    if (i.thread.joinable()) i.thread.join();
    dropped.clear();
}

const CinematicState& CinematicSession::state() const { return impl_->state; }

namespace {
CinematicState fresh_state(const CinematicState& old, bool open, uint32_t base) {
    CinematicState s;
    s.open = open;
    s.base = base;
    s.loading = open;
    s.serial = old.serial + 1;
    s.lookup_serial = old.lookup_serial + 1;
    s.playback.serial = old.playback.serial + 1;
    return s;
}
} // namespace

void CinematicSession::open(uint32_t base, Bytes bytes) {
    Impl& i = *impl_;
    stop();
    const uint64_t g = ++i.gen;
    ++i.play;
    i.state = fresh_state(i.state, true, base);
    if (!bytes) bytes = std::make_shared<const std::vector<uint8_t>>();
    i.submit([impl = impl_, g, bytes] { impl->job_open(g, bytes); },
             [impl = impl_, g](const std::string& why) {
                 impl->post(g, [why](CinematicState& s) {
                     s.loading = false;
                     if (!s.view) s.error = "it did not read: " + why;
                     else {
                         s.lookup_done = true;
                         s.lookup_error = why;
                         ++s.lookup_serial;
                     }
                 });
             });
    if (i.env.changed) i.env.changed();
}

void CinematicSession::close() {
    Impl& i = *impl_;
    if (!i.state.open) return;
    stop();
    ++i.gen;
    ++i.play;
    i.state = fresh_state(i.state, false, 0);
    if (i.env.changed) i.env.changed();
}

void CinematicSession::play_voice(uint32_t voiceId, const std::string& label) {
    Impl& i = *impl_;
    if (!i.state.open || !voiceId) return;
    i.release_clip();
    const uint64_t g = i.gen.load();
    const uint64_t p = ++i.play;
    const uint64_t pg = i.player_generation();
    CinePlayback& b = i.state.playback;
    const uint64_t serial = b.serial + 1;
    b = CinePlayback{};
    b.serial = serial;
    b.loading = true;
    b.voiceId = voiceId;
    b.label = label;
    ++i.state.serial;
    i.submit([impl = impl_, g, p, voiceId, pg] { impl->job_play(g, p, voiceId, pg); },
             [impl = impl_, g, p](const std::string& why) {
                 impl->post(g, [impl, p, why](CinematicState& s) {
                     if (impl->play.load() != p) return;
                     s.playback.loading = false;
                     s.playback.error = "it did not play: " + why;
                     ++s.playback.serial;
                 });
             });
    if (i.env.changed) i.env.changed();
}

void CinematicSession::stop() {
    Impl& i = *impl_;
    ++i.play;
    i.release_clip();
    CinePlayback& b = i.state.playback;
    if (b.loading || b.ready || !b.error.empty()) {
        const uint64_t serial = b.serial + 1;
        b = CinePlayback{};
        b.serial = serial;
        ++i.state.serial;
        if (i.env.changed) i.env.changed();
    }
}

bool CinematicSession::playing() const {
    const Impl& i = *impl_;
    return i.ours && i.env.player.playing && i.env.player.playing();
}

void CinematicSession::set_muted(bool muted) { impl_->muted.store(muted); }

void CinematicSession::drain() {
    Impl& i = *impl_;
    std::unique_lock<std::mutex> lock(i.m);
    i.idle_cv.wait(lock, [&] { return i.stop_flag || (i.jobs.empty() && !i.running); });
}

bool CinematicSession::idle() const {
    const Impl& i = *impl_;
    std::lock_guard<std::mutex> lock(i.m);
    return i.jobs.empty() && !i.running;
}

CinematicSession::Env cinematic_session_env(const std::string& datPath, uint32_t bankIndexBase) {
    CinematicSession::Env env;
    env.open = [datPath, bankIndexBase] { return cine_dat_source(datPath, bankIndexBase); };
    env.decode = [](const uint8_t* d, size_t n, castlemist::snd::Pcm& out) { return castlemist::snd::decode(d, n, out); };
    env.player.start = [](castlemist::snd::Pcm&& pcm) { return castlemist::snd::play_decoded(std::move(pcm)); };
    env.player.stop = [] { castlemist::snd::stop(); };
    env.player.playing = [] { return castlemist::snd::is_playing(); };
    env.player.position = [] { return castlemist::snd::position_seconds(); };
    env.player.duration = [] { return castlemist::snd::duration_seconds(); };
    env.player.generation = [] { return castlemist::snd::playback_generation(); };
    return env;
}

} // namespace castlemist::ui::shell
