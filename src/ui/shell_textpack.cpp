/// @file
/// @brief The TextPack browser's worker side (castlemist/ui/shell_textpack.h).
///
/// The manifest gives each textId its strs file without the external textbase, and a
/// sound never needs its text unlocked: the voice id alone finds it.

#include "castlemist/ui/shell_textpack.h"

#include "castlemist/core/packfile.h"
#include "castlemist/extract/name_guess.h"
#include "castlemist/format/content_schema.h"
#include "castlemist/format/strs_keys.h"
#include "castlemist/format/strs_view.h"
#include "castlemist/format/text_variants.h"
#include "castlemist/format/text_voices.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/gw2dat.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <climits>
#include <stdexcept>
#include <thread>
#include <unordered_set>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace castlemist::ui::shell {

namespace {

std::string narrow(const std::wstring& w) {
    if (w.empty() || w.size() > static_cast<size_t>(INT_MAX)) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring widen(const std::string& s) {
    if (s.empty() || s.size() > static_cast<size_t>(INT_MAX)) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string grouped(size_t n) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s;
}

// The strs blocks kept decoded: enough for a page and its speakers' names; a search
// walks every block and must not hold them all.
constexpr size_t kMaxCachedBlocks = 96;

/// The entry of base id @p base, decompressed; empty when it is absent or does not read.
std::vector<uint8_t> read_base(const Gw2Dat& dat, uint32_t base) {
    uint32_t row = 0;
    if (!base || !mft_row_of_base_id(dat, base, row) || row >= dat.mft_data_list.size()) return {};
    const auto& e = dat.mft_data_list[row];
    try {
        return cmp::decode_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0);
    } catch (const std::exception&) {
        return {};
    }
}

/// Runs @p work on @p threads threads, this one among them, and waits for all.
template <class Work>
void side_by_side(unsigned threads, Work&& work) {
    std::vector<std::jthread> pool;
    for (unsigned t = 1; t < threads; ++t) pool.emplace_back(work);
    work();
}

/// Voice @p voice in @p bank: NotInBank when no slot has it.
PackVoice state_in_bank(const extract::BankView& bank, uint32_t voice, float* seconds = nullptr) {
    PackVoice state = PackVoice::NotInBank;
    for (const auto& s : bank.sounds) {
        if (s.voiceId != voice) continue;
        if (seconds) *seconds = s.length;
        if (s.state == extract::BankSoundState::Playable) return PackVoice::Play;
        state = s.state == extract::BankSoundState::Encrypted ? PackVoice::Locked : PackVoice::Unplayable;
    }
    return state;
}

/// The variant table's lines, added to @p lines. The ten slots of a text (race and sex) mostly
/// repeat two voices: one line per distinct voice, in the order the file gives them.
void add_variants(const std::vector<uint8_t>& bytes, std::vector<txtv::TextVoice>& lines) {
    std::vector<txtvari::VariantRecord> variants;
    if (!txtvari::read(bytes, variants))
        throw std::runtime_error("The variant table does not read: its data runs outside the file.");
    for (const auto& v : variants) {
        if (v.count > kMaxPackVariants || lines.size() > kMaxPackLines)
            throw std::runtime_error("The variant table is too large to show.");
        const size_t first = lines.size();
        for (uint32_t i = 0; i < v.count; ++i) {
            const uint32_t voice = txtvari::variant_id(bytes, v, i);
            if (std::none_of(lines.begin() + static_cast<ptrdiff_t>(first), lines.end(),
                             [voice](const auto& l) { return l.voice_id == voice; }))
                lines.push_back({v.text_id, voice});
        }
        if (first == lines.size()) lines.push_back({v.text_id, 0});
    }
}

} // namespace

const extract::BankSound* pack_sound(const extract::BankView& bank, uint32_t voice) {
    if (bank.ok && voice)
        for (const auto& s : bank.sounds)
            if (s.voiceId == voice && s.state == extract::BankSoundState::Playable) return &s;
    return nullptr;
}

bool pack_matches(const std::wstring& text, const std::wstring& search) {
    if (search.empty()) return true;
    if (text.empty() || text.size() > static_cast<size_t>(INT_MAX) || search.size() > static_cast<size_t>(INT_MAX))
        return false;
    return FindNLSStringEx(LOCALE_NAME_INVARIANT, FIND_FROMSTART | NORM_IGNORECASE, text.data(),
                           static_cast<int>(text.size()), search.data(), static_cast<int>(search.size()), nullptr,
                           nullptr, nullptr, 0) >= 0;
}

const char* pack_voice_action(PackVoice v) {
    switch (v) {
    case PackVoice::Play: return "Play";
    case PackVoice::Locked: return "Locked";
    case PackVoice::None: return "No voice";
    default: return "No sound";
    }
}

const char* pack_voice_reason(PackVoice v) {
    switch (v) {
    case PackVoice::Play: return "";
    case PackVoice::Locked: return "This sound is encrypted.";
    case PackVoice::None: return "This line has no voice ID.";
    case PackVoice::NoBank: return "No sound file was found for this voice ID.";
    case PackVoice::NotInBank: return "The sound file has no sound for this voice ID.";
    default: return "This sound is in a format Castlemist can't play.";
    }
}

std::string pack_summary(const PackPage& page) {
    if (page.total == 0) return page.searched ? "No lines match" : "No lines";
    const size_t last = std::min(page.total, page.start + kPackPage);
    std::string s = "Lines " + grouped(page.start + 1) + " to " + grouped(last) + " of " + grouped(page.total);
    if (page.searched) s += " that match (" + grouped(page.all) + " in all)";
    return s;
}

std::string pack_known_label(const PackPage& page) {
    std::string s = "Known speakers only";
    if (page.known_counted) s += " (" + grouped(page.known) + ")";
    return s;
}

struct PackBrowser::Data {
    Gw2Dat dat;
    bool manifest = false, variants = false;
    extract::TextManifest blocks;
    std::vector<uint32_t> languages;
    std::vector<txtv::TextVoice> lines;
    SpeakerIndex speakers;
    bool speakers_ready = false, speakers_failed = false;
    uint32_t next_pack = 0;   ///< where load_speakers() goes on
    uint32_t packs_read = 0;  ///< content packs the speakers were read from
    uint32_t packs_failed = 0;   ///< content packs that are there and did not read
    std::unordered_map<uint32_t, PackName> names;   ///< speaker names read so far (this language)
    bool names_warm = false;     ///< every speaker's name is in `names`
    size_t shown = 0;            ///< lines whose row shows who speaks; valid when names_warm
    bool filter_known = false;   ///< `matches` holds only such lines
    extract::BankIndexView banks;
    uint32_t language = UINT32_MAX, last_bank = 0;
    extract::BankView bank;
    std::vector<uint8_t> audio;
    std::unordered_map<uint32_t, std::vector<strs::Record>> cache;
    std::wstring filter;
    std::vector<uint32_t> matches;

    std::vector<uint8_t> read(uint32_t base) const { return read_base(dat, base); }
    std::vector<uint8_t> read_file(uint32_t file) { return file ? read(get_by_base_id(dat, file)) : std::vector<uint8_t>(); }

    uint32_t count() const {
        if (!manifest) return static_cast<uint32_t>(lines.size());
        if (language >= blocks.files.size()) return 0;
        return static_cast<uint32_t>(blocks.files[language].size() * blocks.per_file);
    }

    uint32_t text_id(uint32_t i) const { return manifest ? i : lines[i].text_id; }

    /// The strs record of @p id in the language on show; nullptr when no file holds it.
    const strs::Record* record(uint32_t id) {
        const uint32_t file = blocks.file(language, id);
        if (!file) return nullptr;
        const uint32_t slot = id % blocks.per_file, base = id - slot;
        auto it = cache.find(base);
        if (it == cache.end()) {
            if (cache.size() >= kMaxCachedBlocks) cache.clear();
            const auto b = read_file(file);
            it = cache.emplace(base, skeys::records(b.data(), b.size(), base)).first;
        }
        return slot < it->second.size() ? &it->second[slot] : nullptr;
    }

    /// The bank file of @p voice: the language on show, else English. The index names
    /// files for languages this archive may not hold; those count as missing.
    uint32_t bank_file(uint32_t voice) { return bank_file(voice, language); }
    uint32_t bank_file(uint32_t voice, uint32_t lang) {
        if (!voice || !banks.ok) return 0;
        const uint32_t file = banks.bank_file(lang, voice / 10);
        return file && get_by_base_id(dat, file) ? file : banks.bank_file(0, voice / 10);
    }

    PackVoice voice_state(uint32_t voice) {
        if (!voice) return PackVoice::None;
        const uint32_t file = bank_file(voice);
        if (!file) return PackVoice::NoBank;
        if (file != last_bank) {
            audio = read_file(file);
            bank = extract::read_bank(audio.data(), audio.size());
            last_bank = file;
        }
        if (audio.empty() || !bank.ok) return PackVoice::NoBank;
        return state_in_bank(bank, voice);
    }

    /// Reads every bank that @p voices are in once and calls fn(places in @p voices, the bank's bytes, the
    /// bank, how many banks there are), on @p threads threads. Only looks at the archive's lists and the bank
    /// index, which stay as they are while the file is open. False when cancelled.
    template <class Fn>
    bool walk_banks(const std::vector<uint32_t>& voices, uint32_t lang, unsigned threads, const PackCancel& cancel, Fn&& fn) {
        std::vector<std::pair<uint32_t, uint32_t>> order;   // {bank file, place in voices}
        order.reserve(voices.size());
        for (uint32_t i = 0; i < voices.size(); ++i)
            if (const uint32_t file = bank_file(voices[i], lang)) order.emplace_back(file, i);
        std::sort(order.begin(), order.end());
        std::vector<uint32_t> places;
        std::vector<size_t> starts;   // where each bank's places start
        places.reserve(order.size());
        for (size_t i = 0; i < order.size(); ++i) {
            if (!i || order[i].first != order[i - 1].first) starts.push_back(i);
            places.push_back(order[i].second);
        }
        std::atomic<size_t> next{0};
        std::atomic<bool> stopped{false};
        const auto work = [&] {
            for (size_t b = next++; b < starts.size() && !stopped; b = next++) {
                if (cancel()) {
                    stopped = true;
                    return;
                }
                const size_t end = b + 1 < starts.size() ? starts[b + 1] : places.size();
                const std::vector<uint8_t> bytes = read(get_by_base_id(dat, order[starts[b]].first));
                fn(std::span(places).subspan(starts[b], end - starts[b]), bytes, extract::read_bank(bytes.data(), bytes.size()), starts.size());
            }
        };
        side_by_side(threads, work);
        return !stopped;
    }

    PackName name(uint32_t id) {
        auto it = names.find(id);
        if (it != names.end()) return it->second;
        PackName n;
        if (const auto* r = record(id)) {
            n.found = true;
            n.locked = r->locked;
            if (!r->locked) n.text = r->text;
        }
        names.emplace(id, n);
        return n;
    }

    /// What the row of text @p id says of its speaker. Empty label: nothing links it.
    PackWho who(uint32_t id, PackSpeaker* speaker = nullptr) {
        if (!speakers_ready) return {};
        const PackSpeaker s = speakers.find(id);
        if (speaker) *speaker = s;
        return pack_who(s, [this](uint32_t text) { return name(text); });
    }

    /// Reads every speaker's name once, in textId order (each text file is read once,
    /// not once per name), and counts the lines whose row shows who speaks.
    /// False when cancelled: the next call starts again.
    bool warm_names(const PackCancel& cancel) {
        if (names_warm || manifest || !speakers_ready) return true;
        std::vector<uint32_t> ids;
        for (size_t i = 0; i < lines.size(); ++i) {
            if (i % 4096 == 0 && cancel()) return false;
            const PackSpeaker s = speakers.find(lines[i].text_id);
            if (s.name_text) ids.push_back(s.name_text);
            if (s.other_name) ids.push_back(s.other_name);
        }
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        for (size_t i = 0; i < ids.size(); ++i) {
            if (i % 64 == 0 && cancel()) return false;
            name(ids[i]);
        }
        size_t n = 0;
        for (size_t i = 0; i < lines.size(); ++i) {
            if (i % 4096 == 0 && cancel()) return false;
            const PackWho w = who(lines[i].text_id);
            if (w.known && !w.dim) ++n;
        }
        shown = n;
        names_warm = true;
        return true;
    }
};

PackBrowser::PackBrowser() : data_(std::make_unique<Data>()) {}
PackBrowser::~PackBrowser() = default;

void PackBrowser::open_voice_table(const std::string& dat_path, const PackCancel& cancel) {
    Data d;
    try {
        load_dat_file(d.dat, dat_path);
    } catch (const std::exception&) {
        throw std::runtime_error("The game archive could not be opened.");
    }
    const std::vector<uint8_t> bytes = d.read_file(kVoiceTableFile);
    if (cancel()) return;
    open(bytes, dat_path, cancel, &d.dat);
}

void PackBrowser::open(const std::vector<uint8_t>& bytes, const std::string& dat_path, const PackCancel& cancel) {
    open(bytes, dat_path, cancel, nullptr);
}

void PackBrowser::open(const std::vector<uint8_t>& bytes, const std::string& dat_path, const PackCancel& cancel, Gw2Dat* opened) {
    data_ = std::make_unique<Data>();
    Data& d = *data_;
    d.manifest = core::is_packfile(bytes, "txtm");
    d.variants = core::is_packfile(bytes, "txtV");
    if (!d.manifest && !d.variants && !core::is_packfile(bytes, "txtv"))
        throw std::runtime_error("This is not a text pack file.");
    if (opened) {
        d.dat = std::move(*opened);
    } else if (!dat_path.empty()) {
        try {
            load_dat_file(d.dat, dat_path);
        } catch (const std::exception&) {
            throw std::runtime_error("The game archive could not be opened.");
        }
    }
    if (cancel()) return;

    bool failed = false;
    const auto manifest = d.manifest ? bytes : d.read_file(kTextManifestFile);
    extract::read_text_manifest_files(manifest, 65536, &failed, &d.blocks);
    if (failed) d.blocks = {};
    for (uint32_t i = 0; i < d.blocks.files.size(); ++i) {
        const auto& files = d.blocks.files[i];
        if (!d.blocks.per_file) throw std::runtime_error("The text manifest gives no block size.");
        if (uint64_t(files.size()) * d.blocks.per_file > kMaxPackTextIds)
            throw std::runtime_error("The text manifest's ID range is too large to show.");
        if (std::any_of(files.begin(), files.end(), [](uint32_t f) { return f != 0; })) d.languages.push_back(i);
    }
    if (d.manifest) {
        if (failed) throw std::runtime_error("The manifest does not read: its data runs outside the file.");
        if (d.languages.empty()) throw std::runtime_error("This manifest lists no text files.");
        d.language = d.languages[0];
        d.speakers_ready = true;   // a manifest has none
        return;
    }
    if (d.languages.empty()) d.languages.push_back(0);   // no manifest: the sounds still play
    d.language = d.languages[0];
    const auto index = d.read_file(kVoiceBankIndexFile);
    d.banks = extract::read_bank_index(index.data(), index.size());

    if (!d.variants) {
        if (!txtv::read(bytes, d.lines)) throw std::runtime_error("The voice table does not read: its data runs outside the file.");
        if (d.lines.size() > kMaxPackLines) throw std::runtime_error("The voice table is too large to show.");
    } else {
        add_variants(bytes, d.lines);
    }
}

void PackBrowser::open_all_voices(const std::string& dat_path, const PackCancel& cancel) {
    open_voice_table(dat_path, cancel);
    if (cancel()) return;
    Data& d = *data_;
    add_variants(d.read_file(kVoiceVariantsFile), d.lines);
    d.speakers = SpeakerIndex(true);
}

const std::vector<txtv::TextVoice>& PackBrowser::lines() const { return data_->lines; }

const SpeakerIndex& PackBrowser::speaker_index() const { return data_->speakers; }

uint32_t PackBrowser::packs_failed() const { return data_->packs_failed; }

bool PackBrowser::speakers_ready() const { return data_->speakers_ready; }

void PackBrowser::give_up_speakers() {
    Data& d = *data_;
    if (d.speakers_ready) return;
    d.speakers = {};
    d.speakers_ready = d.speakers_failed = true;
    d.filter.clear();
    d.filter_known = false;
    d.matches.clear();
    d.names.clear();
    d.names_warm = false;
}

void PackBrowser::use_speakers(SpeakerIndex index, uint32_t packs, uint32_t failed) {
    Data& d = *data_;
    d.speakers = std::move(index);
    d.packs_read = packs;
    d.packs_failed = failed;
    d.speakers_ready = true;
    d.speakers_failed = false;
    d.filter.clear();
    d.filter_known = false;
    d.matches.clear();
    d.names.clear();
    d.names_warm = false;
}

void PackBrowser::load_speakers(const PackCancel& cancel) {
    Data& d = *data_;
    if (d.speakers_ready) return;
    // The content packs sit at consecutive file ids from the root; a pack that does
    // not read keeps its ordinal (external references count from the root).
    for (uint32_t& i = d.next_pack; i < kMaxSpeakerPacks; ++i) {
        if (cancel()) return;
        const uint32_t file = cschema::CONTENT_ROOT_FILE_ID + i;
        const uint32_t base = get_by_base_id(d.dat, file);
        if (!base) break;
        const auto b = d.read(base);
        if (b.empty()) {   // does not read: a hole, and speakers that are not found for it
            ++d.packs_failed;
            continue;
        }
        if (!core::is_packfile(b, "cntc")) break;   // past the last pack
        if (auto pack = cntc::parse_pack(b, base, file)) {
            d.speakers.add(i, *pack);
            ++d.packs_read;
        } else ++d.packs_failed;
    }
    d.speakers_ready = true;
    d.filter.clear();   // a search also looks at speakers: run it again
    d.filter_known = false;
    d.matches.clear();
}

std::vector<std::wstring> PackBrowser::languages() const {
    std::vector<std::wstring> out;
    for (auto lang : data_->languages) {
        const wchar_t* name = core::language_name(lang);
        out.push_back(name && *name ? name : L"Language " + std::to_wstring(lang));
    }
    return out;
}

bool PackBrowser::set_language(int pick) {
    Data& d = *data_;
    if (pick < 0 || size_t(pick) >= d.languages.size()) return false;
    const uint32_t language = d.languages[static_cast<size_t>(pick)];
    if (d.language == language) return true;
    d.language = language;
    d.filter.clear();
    d.filter_known = false;
    d.matches.clear();
    d.cache.clear();
    d.names.clear();   // names are text of the language
    d.names_warm = false;
    d.last_bank = 0;   // the bank follows the language
    return true;
}

uint32_t PackBrowser::language_number() const { return data_->language; }

std::vector<PackName> PackBrowser::texts(const std::vector<uint32_t>& ids, const PackCancel& cancel, unsigned threads) {
    Data& d = *data_;
    std::vector<PackName> out(ids.size());
    std::vector<uint32_t> order(ids.size());
    for (uint32_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return ids[a] < ids[b]; });
    const auto put = [&](uint32_t i, const strs::Record& r) {
        PackName& n = out[i];
        n.found = true;
        n.locked = r.locked;
        if (!r.locked) n.text = r.text;
    };
    if (threads > 1 && d.blocks.per_file) {
        // A text file at a time, past the blocks kept for the pages.
        std::vector<size_t> starts;
        for (size_t i = 0; i < order.size(); ++i)
            if (!i || ids[order[i]] / d.blocks.per_file != ids[order[i - 1]] / d.blocks.per_file) starts.push_back(i);
        std::atomic<size_t> next{0};
        side_by_side(threads, [&] {
            for (size_t b = next++; b < starts.size() && !cancel(); b = next++) {
                const size_t end = b + 1 < starts.size() ? starts[b + 1] : order.size();
                const uint32_t first = ids[order[starts[b]]], base = first - first % d.blocks.per_file;
                const uint32_t file = d.blocks.file(d.language, first);
                const std::vector<uint8_t> bytes = file ? d.read(get_by_base_id(d.dat, file)) : std::vector<uint8_t>();
                const std::vector<strs::Record> records = skeys::records(bytes.data(), bytes.size(), base);
                for (size_t i = starts[b]; i < end; ++i)
                    if (const uint32_t id = ids[order[i]]; id && id - base < records.size()) put(order[i], records[id - base]);
            }
        });
        return out;
    }
    for (size_t i = 0; i < order.size(); ++i) {
        if (i % 64 == 0 && cancel()) break;
        if (const auto* r = ids[order[i]] ? d.record(ids[order[i]]) : nullptr) put(order[i], *r);
    }
    return out;
}

uint32_t PackBrowser::text_file(uint32_t id) const { return data_->blocks.file(data_->language, id); }

std::vector<uint8_t> PackBrowser::read_file(uint32_t file_id) { return data_->read_file(file_id); }

PackVoice PackBrowser::voice_state(uint32_t voice) { return data_->voice_state(voice); }

bool PackBrowser::decode(uint32_t voice, snd::Pcm& pcm) {
    Data& d = *data_;
    if (d.voice_state(voice) != PackVoice::Play) return false;
    const auto* sound = pack_sound(d.bank, voice);
    const auto& b = d.audio;
    return sound && sound->offset <= b.size() && sound->size <= b.size() - sound->offset &&
           snd::decode(b.data() + sound->offset, sound->size, pcm);
}

uint32_t PackBrowser::sound_language() const {
    Data& d = *data_;
    if (!d.language || !d.banks.ok) return 0;
    for (const uint32_t bank : d.banks.used) {
        const uint32_t file = d.banks.bank_file(d.language, bank);
        if (file && file != d.banks.bank_file(0, bank) && get_by_base_id(d.dat, file)) return d.language;
    }
    return 0;
}

std::vector<PackSound> PackBrowser::sounds(const std::vector<uint32_t>& voices, uint32_t language, unsigned threads,
                                           const PackCancel& cancel, const std::function<void(size_t, size_t)>& progress) const {
    std::vector<PackSound> out(voices.size());
    for (size_t i = 0; i < voices.size(); ++i) {
        out[i].file = data_->bank_file(voices[i], language);
        out[i].state = voices[i] ? PackVoice::NoBank : PackVoice::None;
    }
    std::atomic<size_t> done{0};
    const bool whole = data_->walk_banks(voices, language, threads, cancel,
        [&](std::span<const uint32_t> places, const std::vector<uint8_t>&, const extract::BankView& bank, size_t banks) {
            for (const uint32_t i : places)
                if (bank.ok) out[i].state = state_in_bank(bank, voices[i], &out[i].seconds);
            const size_t n = ++done;
            if (progress && (n % 64 == 0 || n == banks)) progress(n, banks);
        });
    return whole ? std::move(out) : std::vector<PackSound>{};
}

void PackBrowser::each_sound(const std::vector<uint32_t>& voices, uint32_t language, const PackCancel& cancel,
                             const std::function<void(size_t, std::span<const uint8_t>, const std::string&)>& take) const {
    data_->walk_banks(voices, language, 1, cancel,
        [&](std::span<const uint32_t> places, const std::vector<uint8_t>& bytes, const extract::BankView& bank, size_t) {
            for (const uint32_t i : places) {
                const extract::BankSound* s = pack_sound(bank, voices[i]);
                if (s && s->offset <= bytes.size() && s->size <= bytes.size() - s->offset)
                    take(i, std::span(bytes).subspan(s->offset, s->size), s->codec);
            }
        });
}

PackCounts PackBrowser::count(size_t stride, const PackCancel& cancel) {
    Data& d = *data_;
    PackCounts c;
    if (d.manifest) return c;
    if (!d.warm_names(cancel)) return c;
    c.lines = d.lines.size();
    uint32_t last_text = 0;
    std::vector<uint32_t> sample;
    for (size_t i = 0; i < d.lines.size(); ++i) {
        if (i % 256 == 0 && cancel()) return c;
        const auto& l = d.lines[i];
        if (i == 0 || l.text_id != last_text) ++c.texts;
        last_text = l.text_id;
        PackSpeaker s;
        const PackWho w = d.who(l.text_id, &s);
        if (w.known) {
            ++c.speaker;
            if (!w.dim) ++c.shown;
            if (w.name_reads) ++c.name_reads;
            else if (w.name_locked && w.dim) ++c.name_locked;
            else if (!s.player) ++c.number_only;
            if (s.player) ++c.player;
            else if (s.type == 199) ++c.object;
            if (s.player || s.type == 67 || s.type == 199) ++c.creature;
        } else if (s.type) {
            ++c.grouped;
            if (s.role || s.race != PackSpeaker::kNone) ++c.voice;
            if (!s.voice().empty()) ++c.described;
            if (s.several) ++c.several;
        }
        if (l.voice_id) ++c.voiced;
        const uint32_t file = d.bank_file(l.voice_id);
        if (file && get_by_base_id(d.dat, file)) ++c.banked;
        if (stride && i % stride == 0) sample.push_back(l.voice_id);
    }
    std::sort(sample.begin(), sample.end());
    for (size_t i = 0; i < sample.size(); ++i) {
        if (i % 64 == 0 && cancel()) return c;
        ++c.checked;
        const PackVoice v = d.voice_state(sample[i]);
        if (v == PackVoice::Play) ++c.playable;
        else if (v == PackVoice::Locked) ++c.locked;
        else {
            ++c.absent;
            if (v == PackVoice::NoBank) ++c.no_bank;
            else if (v == PackVoice::NotInBank) ++c.not_in_bank;
        }
    }
    return c;
}

PackPage PackBrowser::page(const PackRequest& request, const PackCancel& cancel) {
    Data& d = *data_;
    PackPage out;
    out.manifest = d.manifest;
    out.variants = d.variants;
    std::vector<std::wstring> languages = this->languages();
    if (d.languages.empty()) return out;
    const int pick = request.language >= 0 && size_t(request.language) < d.languages.size() ? request.language : 0;
    set_language(pick);
    out.language = pick;
    out.all = d.count();

    if (!d.manifest && d.speakers_ready) {
        if (!d.warm_names(cancel)) return {};
        out.known = d.shown;
        out.known_counted = !d.speakers_failed;
    }
    // "Known only" waits for the speakers: before that every line is listed.
    const bool known_only = request.known_only && !d.manifest && d.speakers_ready && !d.speakers_failed;
    if (request.search != d.filter || known_only != d.filter_known) {
        std::vector<uint32_t> hits;
        if (!request.search.empty() || known_only) {
            const uint32_t n = d.count();
            uint32_t role = 0;
            const bool by_voice = !d.manifest && pack_voice_query(request.search, role);
            for (uint32_t i = 0; i < n; ++i) {
                if ((i % 256 == 0) && cancel()) return {};
                const uint32_t id = d.text_id(i);
                PackSpeaker s;
                const PackWho w = d.manifest ? PackWho{} : d.who(id, &s);
                if (known_only && !(w.known && !w.dim)) continue;
                bool hit = request.search.empty();
                if (!hit && by_voice) {
                    // "voice 40": the role's number as a whole, on every line that has
                    // one, whatever its row says. Before the speakers are read: none.
                    hit = d.speakers_ready && s.role == role && role != 0;
                } else if (!hit) {
                    const auto* r = d.record(id);
                    hit = r && !r->locked && pack_matches(r->text, request.search);
                    // Only a speaker that is known, or a voice that is told: "known" must
                    // not find every unknown one.
                    if (!hit && (w.known || s.role || s.race != PackSpeaker::kNone))
                        hit = pack_matches(widen(w.label), request.search);
                }
                if (hit) hits.push_back(i);
            }
        }
        d.filter = request.search;
        d.filter_known = known_only;
        d.matches = std::move(hits);
    }
    out.searched = !d.filter.empty() || d.filter_known;
    out.known_only = d.filter_known;
    out.total = out.searched ? d.matches.size() : out.all;
    out.start = request.start;
    if (!request.target.empty()) {
        uint32_t id = 0;
        const char* end = request.target.data() + request.target.size();
        const auto parsed = std::from_chars(request.target.data(), end, id);
        if (parsed.ec != std::errc{} || parsed.ptr != end) {
            out.note = "Type a text ID as a number.";
        } else {
            // A place among the lines on show: the id itself in a manifest, else the
            // first line with it (both tables are sorted by textId, but a damaged one
            // may not be: a plain walk).
            size_t pos = out.total;
            if (out.searched) {
                for (size_t j = 0; j < d.matches.size(); ++j)
                    if (d.text_id(d.matches[j]) == id) {
                        pos = j;
                        break;
                    }
            } else if (d.manifest) {
                pos = id;
            } else {
                const auto it = std::find_if(d.lines.begin(), d.lines.end(),
                                             [id](const auto& line) { return line.text_id == id; });
                pos = static_cast<size_t>(it - d.lines.begin());
            }
            if (pos < out.total) {
                out.start = pos;
                out.jumped = true;
            } else out.note = "Text ID " + std::to_string(id) + (out.searched ? " is not among the matches." : " is not in this file.");
        }
    }
    if (out.start >= out.total) out.start = 0;
    for (size_t j = out.start; j < std::min(out.total, out.start + kPackPage); ++j) {
        if (cancel()) return {};
        const uint32_t i = out.searched ? d.matches[j] : static_cast<uint32_t>(j);
        PackRow row;
        row.id = d.text_id(i);
        row.file = d.blocks.file(d.language, row.id);
        row.base = row.file ? get_by_base_id(d.dat, row.file) : 0;
        const auto* r = row.base ? d.record(row.id) : nullptr;
        row.dim = !r || r->locked || r->text.empty();
        row.line = !row.file ? L"No text file" : !row.base ? L"Text file not in the archive" : !r ? L"(empty)" :
                   r->locked ? L"Text is encrypted" : r->text.empty() ? L"(empty)" : r->text;
        if (d.manifest) {
            row.enabled = row.base != 0;
            row.action = row.file ? "Open file" : "";
            if (row.file && !row.base) row.reason = "The archive does not have this text file.";
        } else {
            const PackWho w = d.who(row.id);
            row.speaker = w.label;
            row.speaker_dim = w.dim;
            // Nothing in the content packs holds the line: say so, not just "not known",
            // unless a pack did not read (then the link may be in it).
            if (row.speaker.empty())
                row.speaker = pack_unlinked(d.speakers_ready, d.speakers_failed, d.packs_read, d.packs_failed);
            row.voice = d.lines[i].voice_id;
            const PackVoice v = d.voice_state(row.voice);
            row.action = pack_voice_action(v);
            row.reason = pack_voice_reason(v);
            row.enabled = v == PackVoice::Play;
        }
        out.rows.push_back(std::move(row));
    }
    out.languages = std::move(languages);
    if (out.note.empty() && !d.manifest && !d.banks.ok) out.note = "The voice bank index could not be read, so no sound can play.";
    else if (out.note.empty() && !d.manifest && d.blocks.files.empty())
        out.note = "The text manifest could not be read, so no text is shown.";
    else if (out.note.empty() && d.speakers_failed)
        out.note = "Who says each line could not be read.";
    else if (out.note.empty() && !d.manifest && d.speakers_ready && d.packs_failed)
        out.note = "Some game files could not be read, so some speakers may be missing.";
    else if (out.note.empty() && !d.manifest && d.language != 0)
        out.note = "English sound is used where this language has none.";
    return out;
}

} // namespace castlemist::ui::shell
