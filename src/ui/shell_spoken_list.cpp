/// @file
/// @brief The spoken lines' facts, their cache and the search (castlemist/ui/shell_spoken_list.h).

#include "castlemist/ui/shell_spoken_list.h"

#include "castlemist/core/write_atomic.h"
#include "castlemist/exportgltf/vrchat_export.h"   // safe_file_name
#include "castlemist/ui/shell_npc_find.h"          // npc_utf8

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <tuple>
#include <unordered_set>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace castlemist::ui::shell {
namespace {

constexpr char kMagic[] = "CMSPOK01";   // the last two: the version of what follows
constexpr size_t kMagicSize = 8, kSpeakerSize = 24, kRowSize = 32;
constexpr size_t kMaxTerms = 64;
constexpr int kRaceNotTold = 5;

std::wstring wide(std::string_view s) {
    const int n = s.empty() ? 0 : MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(std::max(n, 0)), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

bool is_quote(wchar_t c) {
    return c == L'"' || (c >= 0x201C && c <= 0x201F) || c == 0x00AB || c == 0x00BB || c == 0x300C || c == 0x300D;
}
bool is_space(wchar_t c) { return c <= L' ' || c == 0x00A0 || c == 0x2003 || c == 0x2009 || c == 0x202F || c == 0x3000; }

// A letter or a digit of the folded text (UTF-8: every byte of a character past ASCII is one).
bool in_word(char c) {
    const auto u = static_cast<unsigned char>(c);
    return u >= 0x80 || (u >= '0' && u <= '9') || (u >= 'a' && u <= 'z');
}

void put(std::string& out, uint32_t v) {
    for (int k = 0; k < 4; ++k) out += static_cast<char>(v >> (8 * k));
}
uint32_t get(const std::string& in, size_t& at) {
    uint32_t v = 0;
    for (int k = 0; k < 4; ++k) v |= static_cast<uint32_t>(static_cast<uint8_t>(in[at++])) << (8 * k);
    return v;
}
uint32_t checksum(std::string_view bytes) {
    uint32_t h = 2166136261u;
    for (const char c : bytes) h = (h ^ static_cast<uint8_t>(c)) * 16777619u;
    return h;
}

uint32_t flags(const PackSpeaker& s) {
    return s.race | uint32_t(s.sex) << 8 | uint32_t(s.player) << 16 | uint32_t(s.several) << 24;
}
auto speaker_key(const PackSpeaker& s) { return std::tuple(s.type, s.id, s.name_text, s.other_name, s.role, flags(s)); }

std::string voice_words(const PackSpeaker& s) {
    std::string v = s.voice();
    if (!v.empty()) v[0] = static_cast<char>(v[0] - 'a' + 'A');
    else if (s.role) v = "Voice " + std::to_string(s.role);
    return v;
}

} // namespace

// ---- the facts ---------------------------------------------------------------------------

SpokenScenes read_spoken_scenes(PackBrowser& pack, const std::vector<uint32_t>& files, const PackCancel& cancel) {
    SpokenScenes out;
    out.files = static_cast<uint32_t>(files.size());
    out.language = pack.language_number();
    for (const uint32_t file : files) {
        if (cancel()) break;
        for (NpcSceneLine& l : npc_scene_lines(extract::read_cinematic(pack.read_file(file)), file, pack.language_number()))
            if (l.voice && !l.text.empty()) out.lines.try_emplace(l.voice, SpokenScenes::Line{file, std::move(l.text)});
    }
    return out;
}

SpokenFacts spoken_rows(const PackBrowser& pack, const SpokenScenes& scenes) {
    SpokenFacts out;
    out.speakers.emplace_back();
    out.rows.reserve(pack.lines().size());
    for (const txtv::TextVoice& l : pack.lines()) {
        SpokenFacts::Row r;
        r.text = l.text_id;
        r.voice = l.voice_id;
        out.rows.push_back(r);
    }
    std::stable_sort(out.rows.begin(), out.rows.end(), [](const auto& a, const auto& b) { return a.text < b.text; });
    const size_t first = out.rows.size();
    for (const auto& [voice, line] : scenes.lines) {
        SpokenFacts::Row r;
        r.voice = voice;
        r.scene = line.scene;
        out.rows.push_back(r);
    }
    std::sort(out.rows.begin() + static_cast<ptrdiff_t>(first), out.rows.end(),
              [](const auto& a, const auto& b) { return std::tie(a.scene, a.voice) < std::tie(b.scene, b.voice); });
    out.scenes = scenes;
    return out;
}

void add_speakers(SpokenFacts& facts, const PackBrowser& pack) {
    const SpeakerIndex& index = pack.speaker_index();
    const std::vector<uint32_t> names = index.creature_names();
    std::unordered_set<uint32_t> npcs;   // the lines an NPC says
    for (const SpeakerIndex::CreatureLine& l : index.creature_lines()) npcs.insert(l.text);
    std::map<decltype(speaker_key({})), uint32_t> places;
    facts.speakers.assign(1, {});
    places.emplace(speaker_key({}), 0);
    std::unordered_map<uint32_t, uint32_t> said;   // a cutscene's voice -> the textId the tables give it
    for (const SpokenFacts::Row& r : facts.rows)
        if (r.scene) said.emplace(r.voice, 0);
    for (const SpokenFacts::Row& r : facts.rows)
        if (!said.empty() && r.text)
            if (const auto it = said.find(r.voice); it != said.end()) it->second = r.text;
    uint32_t text = 0, who = 0, npc = 0;
    for (SpokenFacts::Row& r : facts.rows) {
        if (const uint32_t t = r.scene ? said[r.voice] : r.text; t != text) {   // the voices of one text stand together
            text = t;
            PackSpeaker s = index.find(text);
            s.code.clear();
            const auto [it, fresh] = places.try_emplace(speaker_key(s), static_cast<uint32_t>(facts.speakers.size()));
            if (fresh) facts.speakers.push_back(s);
            who = it->second;
            npc = s.player             ? 0
                : npcs.contains(text) ? text
                : s.name_text && std::binary_search(names.begin(), names.end(), s.name_text) ? s.name_text
                                                                                              : 0;
        }
        r.who = who;
        r.npc = npc;
    }
    facts.unread = pack.packs_failed();
    facts.who = true;
}

bool save_spoken_facts(const SpokenFacts& facts, const std::filesystem::path& file) {
    if (!facts.who || !facts.sounds) return false;
    std::string out(kMagic, kMagicSize);
    out.reserve(facts.rows.size() * kRowSize + facts.speakers.size() * kSpeakerSize + 256);
    put(out, static_cast<uint32_t>(facts.revision.size()));
    out += facts.revision;
    put(out, facts.language);
    put(out, facts.scenes.files);
    put(out, facts.unread);
    put(out, static_cast<uint32_t>(facts.speakers.size()));
    put(out, static_cast<uint32_t>(facts.rows.size()));
    for (const PackSpeaker& s : facts.speakers)
        for (const uint32_t v : {s.type, s.id, s.name_text, s.other_name, s.role, flags(s)}) put(out, v);
    for (const SpokenFacts::Row& r : facts.rows)
        for (const uint32_t v : {r.text, r.voice, r.scene, r.who, r.npc, r.sound.file, std::bit_cast<uint32_t>(r.sound.seconds),
                                 static_cast<uint32_t>(r.sound.state)})
            put(out, v);
    put(out, facts.scenes.language);
    put(out, static_cast<uint32_t>(facts.scenes.lines.size()));
    for (const auto& [voice, line] : facts.scenes.lines) {
        const std::string text = npc_utf8(line.text);
        for (const uint32_t v : {voice, line.scene, static_cast<uint32_t>(text.size())}) put(out, v);
        out += text;
    }
    put(out, checksum(out));
    std::string error;
    return core::write_atomic(file, out, error);
}

std::optional<SpokenFacts> load_spoken_facts(const std::filesystem::path& file, const std::string& revision, uint32_t language,
                                             uint32_t scenes) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream) return std::nullopt;
    const std::string in((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    const size_t head = kMagicSize + 4 + revision.size() + 20;
    if (in.size() < head + 4 || std::memcmp(in.data(), kMagic, kMagicSize) != 0) return std::nullopt;
    size_t at = kMagicSize;
    if (get(in, at) != revision.size() || in.compare(at, revision.size(), revision) != 0) return std::nullopt;
    at += revision.size();
    SpokenFacts out;
    out.revision = revision;
    out.language = get(in, at);
    out.scenes.files = get(in, at);
    out.unread = get(in, at);
    const size_t speakers = get(in, at), rows = get(in, at);
    if (out.language != language || out.scenes.files != scenes || !speakers || in.size() < head + speakers * kSpeakerSize + rows * kRowSize + 8 + 4) return std::nullopt;
    const size_t end = in.size() - 4;
    if (size_t sum = end; get(in, sum) != checksum(std::string_view(in).substr(0, in.size() - 4))) return std::nullopt;
    out.speakers.resize(speakers);
    for (PackSpeaker& s : out.speakers) {
        for (uint32_t* v : {&s.type, &s.id, &s.name_text, &s.other_name, &s.role}) *v = get(in, at);
        const uint32_t f = get(in, at);
        s.race = static_cast<uint8_t>(f);
        s.sex = static_cast<uint8_t>(f >> 8);
        s.player = (f >> 16 & 1) != 0;
        s.several = (f >> 24 & 1) != 0;
    }
    out.rows.resize(rows);
    for (SpokenFacts::Row& r : out.rows) {
        for (uint32_t* v : {&r.text, &r.voice, &r.scene, &r.who, &r.npc, &r.sound.file}) *v = get(in, at);
        r.sound.seconds = std::bit_cast<float>(get(in, at));
        const uint32_t state = get(in, at);
        if (r.who >= speakers || state > static_cast<uint32_t>(PackVoice::Unplayable)) return std::nullopt;
        r.sound.state = static_cast<PackVoice>(state);
    }
    out.scenes.language = get(in, at);
    for (uint32_t left = get(in, at); left; --left) {
        if (end - at < 12) return std::nullopt;
        const uint32_t voice = get(in, at), scene = get(in, at), size = get(in, at);
        if (end - at < size) return std::nullopt;
        out.scenes.lines[voice] = {scene, wide(std::string_view(in).substr(at, size))};
        at += size;
    }
    if (at != end) return std::nullopt;
    out.who = out.sounds = true;
    return out;
}

namespace {

SpokenNames names_of(PackBrowser& pack, std::vector<uint32_t> ids, const PackCancel& cancel, unsigned threads) {
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    ids.erase(ids.begin(), std::upper_bound(ids.begin(), ids.end(), 0u));
    std::vector<PackName> texts = pack.texts(ids, cancel, threads);
    SpokenNames out;
    out.reserve(ids.size());
    for (size_t i = 0; i < ids.size(); ++i) out.emplace(ids[i], std::move(texts[i]));
    return out;
}

} // namespace

SpokenNames read_spoken_names(PackBrowser& pack, const SpokenFacts& facts, const PackCancel& cancel) {
    std::vector<uint32_t> ids;
    for (const PackSpeaker& s : facts.speakers) ids.insert(ids.end(), {s.name_text, s.other_name});
    return names_of(pack, std::move(ids), cancel, 1);
}

std::shared_ptr<const SpokenTexts> read_spoken_texts(PackBrowser& pack, const SpokenFacts& facts, const SpokenScenes& scenes,
                                                     const PackCancel& cancel, unsigned threads) {
    std::vector<uint32_t> ids;
    ids.reserve(facts.rows.size());
    for (const SpokenFacts::Row& r : facts.rows) ids.push_back(r.text);
    return make_spoken_texts(facts, names_of(pack, std::move(ids), cancel, threads), scenes);
}

// ---- the words ---------------------------------------------------------------------------

std::string spoken_fold(std::wstring_view text) {
    std::wstring w(text);
    if (std::any_of(w.begin(), w.end(), [](wchar_t c) { return c >= 0x80; })) {
        CharLowerBuffW(w.data(), static_cast<DWORD>(w.size()));
        // Letters apart from their accents, then the accents dropped.
        const int n = FoldStringW(MAP_COMPOSITE, w.data(), static_cast<int>(w.size()), nullptr, 0);
        std::wstring apart(static_cast<size_t>(std::max(n, 0)), L'\0');
        if (n > 0 && FoldStringW(MAP_COMPOSITE, w.data(), static_cast<int>(w.size()), apart.data(), n) == n) w = std::move(apart);
        std::wstring plain;
        plain.reserve(w.size());
        for (const wchar_t c : w) {
            if (c >= 0x0300 && c <= 0x036F) continue;
            switch (c) {
            case 0x00DF: plain += L"ss"; break;
            case 0x00E6: plain += L"ae"; break;
            case 0x0153: plain += L"oe"; break;
            case 0x00F8: plain += L'o'; break;
            case 0x2018:
            case 0x2019:
            case 0x201B:
            case 0x02BC: plain += L'\''; break;
            case 0x2026: plain += L"..."; break;
            default: plain += c;
            }
        }
        w = std::move(plain);
    } else {
        for (wchar_t& c : w)
            if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c | 0x20);
    }
    std::wstring out;
    out.reserve(w.size());
    for (const wchar_t c : w) {
        if (!is_space(c) && !is_quote(c)) out += c;
        else if (!out.empty() && out.back() != L' ') out += L' ';
    }
    if (!out.empty() && out.back() == L' ') out.pop_back();
    return npc_utf8(out);
}

std::wstring spoken_plain(std::wstring_view text) {
    std::wstring out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        const std::wstring_view rest = text.substr(i);
        if (rest.starts_with(L"<c=") || rest.starts_with(L"<c>") || rest.starts_with(L"</c>") || rest.starts_with(L"<br>")) {
            const size_t end = rest.find(L'>');
            if (end != std::wstring_view::npos) {
                if (rest[1] == L'b' && !out.empty() && out.back() != L' ') out += L' ';
                i += end;
                continue;
            }
        }
        if (text[i] > L' ') out += text[i];
        else if (!out.empty() && out.back() != L' ') out += L' ';
    }
    if (!out.empty() && out.back() == L' ') out.pop_back();
    return out;
}

std::vector<SpokenTerm> spoken_terms(const std::string& utf8) {
    std::vector<SpokenTerm> out;
    const std::wstring w = wide(utf8);
    const auto add = [&](std::wstring_view part, bool phrase) {
        SpokenTerm t{spoken_fold(part), phrase, 0};
        if (t.text.empty() || out.size() >= kMaxTerms) return;
        if (!phrase) {
            const char* end = t.text.data() + t.text.size();
            if (const auto r = std::from_chars(t.text.data(), end, t.number); r.ec != std::errc{} || r.ptr != end) t.number = 0;
        }
        if (std::find(out.begin(), out.end(), t) == out.end()) out.push_back(std::move(t));
    };
    for (size_t i = 0; i < w.size();) {
        if (is_space(w[i])) {
            ++i;
        } else if (is_quote(w[i])) {
            // To the closing mark; one that is not closed yet runs to the end.
            size_t end = ++i;
            while (end < w.size() && !is_quote(w[end])) ++end;
            add(std::wstring_view(w).substr(i, end - i), true);
            i = end + 1;
        } else {
            size_t end = i;
            while (end < w.size() && !is_space(w[end]) && !is_quote(w[end])) ++end;
            add(std::wstring_view(w).substr(i, end - i), false);
            i = end;
        }
    }
    return out;
}

bool spoken_has(std::string_view text, const SpokenTerm& term) {
    for (size_t at = 0; (at = text.find(term.text, at)) != std::string_view::npos; ++at) {
        if (!term.phrase) return true;
        const size_t end = at + term.text.size();
        // Whole words: not "cat" in "location". (A script without spaces has no such edge.)
        const bool from = at == 0 || !in_word(text[at - 1]) || !in_word(term.text.front()) || static_cast<unsigned char>(text[at]) >= 0xE3;
        const bool to = end == text.size() || !in_word(text[end]) || !in_word(term.text.back()) || static_cast<unsigned char>(text[end]) >= 0xE3;
        if (from && to) return true;
    }
    return false;
}

// ---- the list ----------------------------------------------------------------------------

std::shared_ptr<const SpokenTexts> make_spoken_texts(const SpokenFacts& facts, const SpokenNames& texts, const SpokenScenes& scenes) {
    auto out = std::make_shared<SpokenTexts>();
    out->line_of.reserve(facts.rows.size());
    out->folded = "\n";
    const auto add = [&](const std::wstring* text, uint8_t why) {
        const std::wstring plain = text ? spoken_plain(*text) : std::wstring();
        if (!why && plain.empty()) why = 3;
        if (!why) out->folded += spoken_fold(plain);
        out->folded += '\n';
        out->folded_end.push_back(static_cast<uint32_t>(out->folded.size()));
        out->lines.push_back(npc_utf8(plain));
        out->why.push_back(why);
    };
    const SpokenFacts::Row* last = nullptr;
    for (const SpokenFacts::Row& r : facts.rows) {
        if (r.scene) {
            const auto it = scenes.lines.find(r.voice);
            add(it == scenes.lines.end() ? nullptr : &it->second.text, it == scenes.lines.end() ? 2 : 0);
        } else if (!last || last->text != r.text) {
            const auto it = texts.find(r.text);
            if (it == texts.end() || !it->second.found) add(nullptr, 2);
            else if (it->second.locked) add(nullptr, 1);
            else add(&it->second.text, 0);
        }
        last = &r;
        out->line_of.push_back(static_cast<uint32_t>(out->lines.size() - 1));
    }
    out->order.resize(facts.rows.size());
    for (uint32_t i = 0; i < out->order.size(); ++i) out->order[i] = i;
    std::stable_partition(out->order.begin(), out->order.end(), [&](uint32_t i) { return !out->why[out->line_of[i]]; });
    out->place.resize(out->order.size());
    for (uint32_t i = 0; i < out->order.size(); ++i) out->place[out->order[i]] = i;
    return out;
}

SpokenList::SpokenList(std::shared_ptr<const SpokenFacts> facts, std::shared_ptr<const SpokenTexts> texts, const SpokenNames& names)
    : facts_(std::move(facts)), texts_(std::move(texts)) {
    const auto name = [&](uint32_t id) {
        const auto it = names.find(id);
        return it == names.end() ? PackName{} : it->second;
    };
    whos_.reserve(facts_->speakers.size());
    for (const PackSpeaker& s : facts_->speakers) {
        Who w;
        if (facts_->who) {
            // The voice stands in a column of its own: the label is made without it.
            PackSpeaker bare = s;
            bare.race = bare.sex = PackSpeaker::kNone;
            bare.role = 0;
            const PackWho p = pack_who(bare, name);
            w.label = p.label;
            w.known = p.known && !p.dim;
            if (!p.known && !s.several && s.type != 67 && s.type != 199) w.label = s.role || s.race != PackSpeaker::kNone ? "Not named" : "Not known";
        }
        w.voice = voice_words(s);
        w.folded = spoken_fold(wide(w.label + " " + w.voice));
        whos_.push_back(std::move(w));
    }
}

const std::string& SpokenList::line(uint32_t row) const {
    static const std::string kWhy[] = {"", "Text is encrypted", "No text", "Empty text"};
    const uint32_t i = texts_->line_of[row];
    return texts_->why[i] ? kWhy[texts_->why[i]] : texts_->lines[i];
}

std::vector<uint32_t> SpokenList::find(const SpokenQuery& query) const {
    std::vector<uint32_t> out;
    if (!facts_) return out;
    const std::vector<SpokenTerm> terms = spoken_terms(query.words);
    // Every text a term is in: one walk over all the texts per term.
    const std::string& folded = texts_->folded;
    const std::vector<uint32_t>& ends = texts_->folded_end;
    std::vector<uint64_t> has(terms.empty() ? 0 : ends.size(), 0);
    for (size_t t = 0; t < terms.size(); ++t)
        for (size_t at = 0; (at = folded.find(terms[t].text, at)) != std::string::npos;) {
            const size_t i = static_cast<size_t>(std::upper_bound(ends.begin(), ends.end(), static_cast<uint32_t>(at)) - ends.begin());
            if (i >= ends.size()) break;
            const size_t from = i ? ends[i - 1] : 1;
            if (spoken_has(std::string_view(folded).substr(from, ends[i] - 1 - from), terms[t])) has[i] |= 1ull << t;
            at = ends[i];
        }
    const uint64_t all = terms.empty() ? 0 : ~0ull >> (kMaxTerms - terms.size());

    uint32_t role = 0;
    const bool by_role = pack_voice_query(wide(query.who), role);
    const std::vector<SpokenTerm> who_terms = by_role ? std::vector<SpokenTerm>{} : spoken_terms(query.who);
    std::vector<uint8_t> speaks(whos_.size(), 1);
    for (size_t i = 0; i < whos_.size(); ++i) {
        const PackSpeaker& s = facts_->speakers[i];
        const bool told = s.race < kRaceNotTold && s.sex < 2;
        speaks[i] = (!by_role || (role && s.role == role)) &&
                    std::all_of(who_terms.begin(), who_terms.end(), [&](const SpokenTerm& t) { return spoken_has(whos_[i].folded, t); }) &&
                    (query.race < 0 || (query.race == kRaceNotTold ? !told : told && s.race == query.race)) &&
                    (query.sex < 0 || (told && s.sex == query.sex));
    }
    for (const uint32_t i : texts_->order) {
        const SpokenFacts::Row& r = facts_->rows[i];
        if (!speaks[r.who]) continue;
        if (query.plays && r.sound.state != PackVoice::Play) continue;
        if (query.text && !open(i)) continue;
        if (!query.texts.empty() && (!r.text || !std::binary_search(query.texts.begin(), query.texts.end(), r.text))) continue;
        if (uint64_t found = all ? has[texts_->line_of[i]] : 0; found != all) {
            for (size_t t = 0; t < terms.size(); ++t)
                if (terms[t].number && (terms[t].number == r.text || terms[t].number == r.voice)) found |= 1ull << t;
            if (found != all) continue;
        }
        out.push_back(i);
    }
    return out;
}

SpokenCounts SpokenList::count() const { return facts_ ? count(texts_->order) : SpokenCounts{}; }

SpokenCounts SpokenList::count(const std::vector<uint32_t>& rows) const {
    SpokenCounts c;
    for (const uint32_t i : rows) {
        ++c.lines;
        c.text += open(i);
        c.who += who_known(i);
        if (!facts_->sounds) continue;
        const PackVoice v = facts_->rows[i].sound.state;
        ++(v == PackVoice::Play ? c.plays : v == PackVoice::Locked ? c.locked : c.silent);
    }
    return c;
}

std::string spoken_time(float seconds) {
    if (!(seconds > 0) || seconds > 86400) return {};
    const int s = std::max(1, static_cast<int>(std::lround(seconds)));
    char b[24];
    std::snprintf(b, sizeof b, "%d:%02d", s / 60, s % 60);
    return b;
}

std::string spoken_file_name(const SpokenList& list, uint32_t row) {
    // The first words, at most this many letters, ending on a whole word.
    constexpr size_t kLetters = 60;
    const auto cut = [](std::wstring w, size_t most) {
        if (w.size() <= most) return w;
        w.resize(most);
        if (const size_t space = w.rfind(L' '); space != std::wstring::npos && space > most / 2) w.resize(space);
        else if (w.back() >= 0xD800 && w.back() < 0xDC00) w.pop_back();
        return w;
    };
    const std::string voice = list.voice(row);
    std::string name = list.who_known(row) ? list.who(row) + (list.speaker(row).player && !voice.empty() ? " (" + voice + ")" : "")
                     : voice.empty() ? "Unknown speaker"
                                     : voice;
    name = npc_utf8(cut(wide(name), kLetters));
    if (list.open(row)) name += " - " + npc_utf8(cut(wide(list.line(row)), kLetters));
    for (char& c : name)
        if (static_cast<unsigned char>(c) < 0x20 || std::strchr("<>:\"/\\|?*", c)) c = ' ';
    std::string tidy;
    for (const char c : name)
        if (c != ' ' || (!tidy.empty() && tidy.back() != ' ')) tidy += c;
    while (!tidy.empty() && (tidy.back() == ' ' || tidy.back() == '.')) tidy.pop_back();
    return exportgltf::safe_file_name(tidy + " [voice " + std::to_string(list.fact(row).voice) + "]");
}

} // namespace castlemist::ui::shell
