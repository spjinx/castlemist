/// @file
/// @brief The spoken dialogs of the content packs (castlemist/format/talks.h).

#include "castlemist/format/talks.h"

#include "content_pack_view.h"

#include "castlemist/format/content_names.h"
#include "castlemist/format/content_schema.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <unordered_map>

namespace castlemist::talk {
namespace {

namespace cs = castlemist::cschema;
using cs::Pack, cs::Ref, cs::kNoRef;

enum Type : uint32_t { kCreature = 67, kChatter = 140, kChatterLine = 141, kPlayerSlot = 175, kSlot = 176, kVoiceSlot = 177, kRole = 420 };

constexpr uint32_t kTurnBytes = 72, kLineBytes = 88;
/// A creature's chatters lie in a list from here on.
constexpr uint32_t kCreatureChatters = 608;

struct RawLine {
    Ref line = kNoRef, slot = kNoRef;
};
struct RawTalk {
    Talk talk;
    uint32_t folder = 0;   ///< namespace row
    std::vector<std::vector<RawLine>> turns;
};
struct Slot {
    Ref chatter = kNoRef;
    uint32_t name_text = 0;
    bool player = false;
};
struct Role {
    uint32_t id = 0, race = 0, sex = 0;
};
struct Creature {
    uint32_t id = 0, name_text = 0;
    Ref chatter = kNoRef;
};
struct Part {
    std::vector<RawTalk> talks;
    std::vector<std::pair<Ref, uint32_t>> lines;     ///< a chatter line's text
    std::vector<std::pair<Ref, Slot>> slots;
    std::vector<std::pair<Ref, Ref>> chatters;       ///< a chatter's voice role
    std::vector<std::pair<Ref, Role>> roles;
    std::vector<Creature> creatures;
};

RawTalk read_talk(const Pack& p, uint32_t row, uint32_t number) {
    RawTalk out;
    Talk& t = out.talk;
    t.place = {cs::CONTENT_ROOT_FILE_ID + number, p.rows()[row].offset};
    t.id = p.u32(row, 20);
    const uint32_t kind = p.u32(row, 52);
    t.kind = kind < static_cast<uint32_t>(Kind::Other) ? static_cast<Kind>(kind) : Kind::Other;
    t.again_min = std::bit_cast<float>(p.u32(row, 60)), t.again_max = std::bit_cast<float>(p.u32(row, 64));
    out.folder = p.rows()[row].namespace_index;
    const auto turns = p.list_start(row, 104);
    const uint32_t n = p.u32(row, 112);
    if (!turns || n > cs::kMaxList) return out;
    for (uint32_t i = 0; i < n; ++i) {
        std::vector<RawLine>& turn = out.turns.emplace_back();
        const uint32_t at = turns->second + i * kTurnBytes;
        const auto lines = p.list_start(turns->first, at + 16);
        const uint32_t count = p.u32(turns->first, at + 24);
        if (!lines || count > cs::kMaxList) continue;
        for (uint32_t k = 0; k < count; ++k) {
            const uint32_t line = lines->second + k * kLineBytes;
            const RawLine raw{p.link(lines->first, line), p.link(lines->first, line + 24)};
            if (raw.line != kNoRef) turn.push_back(raw);
        }
    }
    return out;
}

Part read_part(const Pack& p, uint32_t number) {
    Part out;
    for (uint32_t row = 0; row < p.rows().size(); ++row) {
        const Ref here = p.ref(row);
        switch (p.rows()[row].type) {
        case kDialogType: out.talks.push_back(read_talk(p, row, number)); break;
        case kChatterLine: out.lines.emplace_back(here, p.u32(row, 16)); break;
        case kChatter: out.chatters.emplace_back(here, p.link(row, 72)); break;
        case kPlayerSlot: out.slots.emplace_back(here, Slot{p.link(row, 40), 0, true}); break;
        case kSlot: out.slots.emplace_back(here, Slot{p.link(row, 40), p.u32(row, 72), false}); break;
        case kVoiceSlot: out.slots.emplace_back(here, Slot{p.link(row, 40), 0, false}); break;
        case kRole: out.roles.emplace_back(here, Role{p.u32(row, 20), p.u32(row, 40), p.u32(row, 44)}); break;
        case kCreature:
            for (uint32_t at = kCreatureChatters, end = static_cast<uint32_t>(p.bytes(row).size()); at + 8 <= end; at += 8)
                if (const Ref r = p.link(row, at); r != kNoRef) out.creatures.push_back({p.u32(row, 40), p.u32(row, 404), r});
            break;
        default: break;
        }
    }
    return out;
}

template <class V> std::unordered_map<Ref, V> joined(std::vector<Part>& parts, std::vector<std::pair<Ref, V>> Part::* list) {
    std::unordered_map<Ref, V> out;
    size_t n = 0;
    for (const Part& p : parts) n += (p.*list).size();
    out.reserve(n);
    for (Part& p : parts) {
        for (auto& [ref, v] : p.*list) out.emplace(ref, v);
        p.*list = {};
    }
    return out;
}

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

/// "Human female", "Voice 41" or "".
std::string voice_words(const Speaker& s) {
    constexpr const char* kRaces[] = {"Asura", "Charr", "Human", "Norn", "Sylvari"};
    if (s.race < std::size(kRaces) && s.sex < 2) return std::string(kRaces[s.race]) + (s.sex ? " female" : " male");
    return s.voice ? "Voice " + std::to_string(s.voice) : std::string();
}

/// The folder's parts after "Gw2" and "World.Tyria", as far as their names are known.
std::vector<std::string> known_parts(const std::string& folder) {
    std::vector<std::string> out;
    for (size_t at = 0; at < folder.size();) {
        const size_t end = std::min(folder.find('.', at), folder.size());
        std::string part = folder.substr(at, end - at);
        at = end + 1;
        if (part.starts_with("~")) break;
        const bool same = out.empty() && (part == "Gw2" || part == "World" || part == "Tyria");
        if (part.starts_with("_")) part.erase(0, 1);
        if (!same && !part.empty()) out.push_back(std::move(part));
    }
    return out;
}

std::string duration(float seconds) {
    const auto many = [](int n, const char* what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); };
    const int s = static_cast<int>(std::lround(seconds));
    if (s < 60) return many(s, "second");
    if (s % 60 == 0 || s >= 600) return many((s + 30) / 60, "minute");
    return many(s / 60, "minute") + " " + many(s % 60, "second");
}

} // namespace

const char* kind_name(Kind kind) {
    constexpr const char* kNames[kKinds] = {"Ambient", "Greeting", "Battle", "Event", "Meta event", "Story", "Other"};
    return kNames[std::min(static_cast<size_t>(kind), kKinds - 1)];
}

std::optional<Kind> kind_of(const std::string& name) {
    for (size_t i = 0; i < kKinds; ++i)
        if (lower(name) == lower(kind_name(static_cast<Kind>(i)))) return static_cast<Kind>(i);
    return std::nullopt;
}

Talks load_talks(const cs::ReadContentPack& read_pack, const std::function<void(size_t)>& progress, const std::function<bool()>& stop) {
    Talks out;
    auto got = cs::read_pack_parts<Part>(read_pack, read_part, progress, stop);
    out.error = std::move(got.error), out.stopped = got.stopped;
    if (got.parts.empty()) return out;

    const auto lines = joined(got.parts, &Part::lines);
    const auto slots = joined(got.parts, &Part::slots);
    const auto chatters = joined(got.parts, &Part::chatters);
    const auto roles = joined(got.parts, &Part::roles);
    // A chatter that one creature alone has is that creature's.
    std::unordered_map<Ref, Creature> owners;
    for (const Part& p : got.parts)
        for (const Creature& c : p.creatures) {
            if (!chatters.contains(c.chatter)) continue;
            const auto [it, first] = owners.emplace(c.chatter, c);
            if (!first && it->second.id != c.id) it->second.id = 0;
        }

    std::optional<cs::ContentMetadata> tables = cs::parse_content_metadata(read_pack(cs::CONTENT_ROOT_FILE_ID));
    std::optional<cs::ContentObjectIndex> folders;
    if (tables && tables->namespaces) folders.emplace(*tables->namespaces, "");

    out.speakers.emplace_back();
    std::unordered_map<Ref, uint32_t> speakers;
    const auto speaker_at = [&](Ref slot) -> uint32_t {
        const auto s = slots.find(slot);
        if (s == slots.end()) return 0;
        const auto [it, fresh] = speakers.emplace(slot, static_cast<uint32_t>(out.speakers.size()));
        if (!fresh) return it->second;
        Speaker who;
        who.player = s->second.player, who.name_text = s->second.name_text;
        if (const auto c = chatters.find(s->second.chatter); c != chatters.end())
            if (const auto r = roles.find(c->second); r != roles.end())
                who.voice = r->second.id, who.race = static_cast<uint8_t>(std::min(r->second.race, 255u)),
                who.sex = static_cast<uint8_t>(std::min(r->second.sex, 255u));
        if (const auto o = owners.find(s->second.chatter); o != owners.end() && o->second.id && !who.player && !who.name_text)
            who.creature = o->second.id, who.name_text = o->second.name_text;
        out.speakers.push_back(who);
        return it->second;
    };
    for (Part& p : got.parts)
        for (RawTalk& raw : p.talks) {
            if (folders) raw.talk.folder = folders->folder(raw.folder);
            for (const auto& turn : raw.turns) {
                Turn& t = raw.talk.turns.emplace_back();
                for (const RawLine& l : turn)
                    if (const auto text = lines.find(l.line); text != lines.end()) t.push_back({text->second, speaker_at(l.slot)});
            }
            out.list.push_back(std::move(raw.talk));
        }
    std::ranges::sort(out.list, [](const Talk& a, const Talk& b) { return std::pair(std::string_view(a.folder), a.id) < std::pair(std::string_view(b.folder), b.id); });
    if (out.list.empty()) out.error = "This archive has no dialogs.";
    return out;
}

const Words::Entry& Words::of(uint32_t text) const {
    static const Entry none;
    const auto it = std::ranges::lower_bound(list, text, {}, &Entry::text);
    return text && it != list.end() && it->text == text ? *it : none;
}

Words read_words(const Talks& talks, const cmap::TextSource& source, const std::function<bool()>& stop) {
    Words out;
    std::vector<uint32_t> numbers;
    for (const Speaker& s : talks.speakers) numbers.push_back(s.name_text);
    for (const Talk& t : talks.list)
        for (const Turn& turn : t.turns)
            for (const Line& l : turn) numbers.push_back(l.text);
    std::ranges::sort(numbers);
    numbers.erase(std::unique(numbers.begin(), numbers.end()), numbers.end());
    std::erase(numbers, 0u);
    out.list.reserve(numbers.size());
    cmap::GameTexts reader(source);   // by number, so each text file is read once
    for (size_t i = 0; i < numbers.size(); ++i) {
        if (i % 256 == 0 && stop && stop()) return {};
        cmap::GameText t = reader.read(numbers[i]);
        out.list.push_back({numbers[i], t.locked, std::move(t.text)});
    }
    return out;
}

std::string speaker_words(const Speaker& s, const Words& words) {
    if (s.player) return "Your character";
    const Words::Entry& name = words.of(s.name_text);
    if (!name.words.empty()) return name.words;
    const std::string voice = voice_words(s);
    if (s.creature) return "Creature " + std::to_string(s.creature) + (voice.empty() ? "" : " (" + lower(voice) + ")");
    if (name.locked) return "Name is locked" + (voice.empty() ? std::string() : " (" + lower(voice) + ")");
    return voice.empty() ? "Not named" : voice;
}

bool speaker_known(const Speaker& s, const Words& words) { return s.player || s.creature || !words.of(s.name_text).words.empty(); }

std::vector<Say> script(const Talks& talks, const Talk& talk, const Words& words) {
    std::vector<Say> out;
    for (uint32_t i = 0; i < talk.turns.size(); ++i) {
        const Turn& turn = talk.turns[i];
        const size_t from = out.size();
        std::vector<size_t> same;   // how many lines each row stands for
        for (const Line& l : turn) {
            const Speaker& s = talks.speakers[l.speaker];
            const Words::Entry& t = words.of(l.text);
            std::string who = speaker_words(s, words);
            const char* why = !t.words.empty() ? "" : t.locked ? "Locked" : "No text";
            size_t at = from;
            while (at < out.size() && !(out[at].who == who && out[at].words == t.words && out[at].why == why)) ++at;
            if (at < out.size()) {
                ++same[at - from];
                continue;
            }
            out.push_back({.who = std::move(who), .words = t.words, .why = why, .note = {}, .turn = i, .text = l.text, .player = s.player, .first = at == from});
            same.push_back(1);
        }
        for (size_t at = from; at < out.size(); ++at) {
            Say& say = out[at];
            const size_t more = same[at - from] - 1;
            if (say.why == "Locked")
                say.why += " (text " + std::to_string(say.text) + (more ? " and " + std::to_string(more) + " more)" : ")");
        }
        if (turn.size() < 2) continue;
        const bool player = std::ranges::all_of(turn, [&](const Line& l) { return talks.speakers[l.speaker].player; });
        // Ten lines, one for each race and sex, are one line to a reader.
        const size_t lines = player && turn.size() % 10 == 0 ? turn.size() / 10 : turn.size();
        const bool differ = player && out.size() - from > lines;
        if (lines > 1) out[from].note = differ ? "One is said, by race and sex" : "One of " + std::to_string(lines) + " is said";
        else if (differ) out[from].note = "Not the same for every race and sex";
    }
    return out;
}

std::string script_text(const std::vector<Say>& says) {
    std::string out;
    for (const Say& s : says) out += s.who + ": " + (s.why.empty() ? s.words : "[" + s.why + "]") + "\n";
    return out;
}

Facts facts_of(const Talks& talks, const Talk& talk, const Words& words) {
    Facts f;
    for (const Turn& turn : talk.turns)
        for (const Line& l : turn) {
            const Words::Entry& t = words.of(l.text);
            const Speaker& s = talks.speakers[l.speaker];
            ++f.lines, f.open += !t.words.empty(), f.locked += t.locked;
            f.named = f.named || (!s.player && speaker_known(s, words));
        }
    return f;
}

std::string place_of(const std::string& folder) {
    const auto parts = known_parts(folder);
    return parts.empty() ? std::string() : parts.front();
}

std::string shown_folder(const std::string& folder) {
    std::string out;
    for (const std::string& part : known_parts(folder)) {
        if (part == "Dialog" && !out.empty()) continue;   // they all are
        out += (out.empty() ? "" : " > ") + part;
    }
    return out;
}

std::string again_words(const Talk& t) {
    if (!(t.again_max >= 0.5f)) return "at once";
    const std::string from = duration(t.again_min), to = duration(t.again_max);
    if (from == to || t.again_min < 0.5f) return (from == to ? "after " : "after up to ") + to;
    return "after " + from + " to " + to;
}

} // namespace castlemist::talk
