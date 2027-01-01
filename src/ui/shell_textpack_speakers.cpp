/// @file Dialogue references in PackContent. No string keys are needed for these joins.
#include "castlemist/ui/shell_textpack.h"

#include "castlemist/extract/entry_extractor.h"

#include <algorithm>

namespace castlemist::ui::shell {
namespace {

uint64_t key(uint32_t pack, uint32_t offset) {
    return (uint64_t(pack + 1) << 32) | offset;
}

uint64_t reference(uint32_t pack, const cntc::Object& o, uint32_t field) {
    auto it = std::lower_bound(o.refs.begin(), o.refs.end(), field,
                               [](const auto& r, uint32_t f) { return r.field < f; });
    if (it == o.refs.end() || it->field != field) return 0;
    return key(it->external ? it->target_file_index : pack, it->target_offset);
}

} // namespace

std::string PackSpeaker::voice() const {
    // The numbers of the five playable races, and 0 male, 1 female: proven on lines of
    // well-known characters. Other race numbers (5-25) and sexes (2, 3) are not named.
    static const char* const kRace[] = {"asura", "charr", "human", "norn", "sylvari"};
    if (race >= 5 || sex >= 2) return {};
    return std::string(kRace[race]) + (sex ? " female" : " male");
}

std::string PackSpeaker::voice_note() const {
    const std::string v = voice();
    if (!role) return v;
    return (v.empty() ? "" : v + ", ") + "voice " + std::to_string(role);
}

std::string PackSpeaker::label(const std::string& name) const {
    const std::string v = voice();
    if (player) return v.empty() ? "Player character" : "Player character (" + v + ")";
    if (type == 67 || type == 199) {
        // 67 is a creature (the NPC catalogue's type), 199 an object the player can use.
        const std::string what = (type == 67 ? "Creature " : "Object ") + std::to_string(id);
        return name.empty() ? what : name + " (" + what + ")";
    }
    if (name_text) return name;   // a scene's or a script's name for the speaker
    if (several) return "More than one speaker";
    // A voice role is not a speaker: it tells the race and sex of the voice at most.
    const std::string note = voice_note();
    if (!note.empty()) return "Speaker not named (" + note + ")";
    return type ? "Not known" : name;   // a bare line group; or nothing at all
}

std::wstring pack_clean_name(const std::wstring& text) {
    // Markup the game puts in a name: [s], [an], [nosep], [null], or a word, a colon
    // and a quoted string ([pl:"Fish"], [f:"..."]). Anything else in brackets stays.
    std::wstring out;
    for (size_t i = 0; i < text.size();) {
        if (text[i] == L'[') {
            size_t j = i + 1;
            while (j < text.size() && ((text[j] >= L'a' && text[j] <= L'z') || (text[j] >= L'A' && text[j] <= L'Z'))) ++j;
            const std::wstring word = text.substr(i + 1, j - i - 1);
            if (j > i + 1 && j < text.size() && text[j] == L':' && j + 1 < text.size() && text[j + 1] == L'"') {
                const size_t close = text.find(L'"', j + 2);
                j = close == std::wstring::npos ? text.size() : close + 1;
            }
            const bool with_text = j > i + 1 + word.size();   // word:"..."
            const bool known = with_text || word == L"s" || word == L"null" || word == L"an" || word == L"nosep";
            if (known && !word.empty() && j < text.size() && text[j] == L']') {
                if (word == L"null") return {};
                i = j + 1;
                continue;
            }
        }
        out += text[i++];
    }
    const size_t first = out.find_first_not_of(L" \t");
    if (first == std::wstring::npos) return {};
    return out.substr(first, out.find_last_not_of(L" \t") - first + 1);
}

bool pack_voice_query(const std::wstring& search, uint32_t& role) {
    size_t i = search.find_first_not_of(L' ');
    if (i == std::wstring::npos || search.size() - i < 6) return false;
    static const wchar_t kWord[] = L"voice";
    for (size_t k = 0; k < 5; ++k)
        if ((search[i + k] | 0x20) != kWord[k]) return false;
    i += 5;
    if (search[i] != L' ') return false;
    i = search.find_first_not_of(L' ', i);
    if (i == std::wstring::npos) return false;
    uint64_t n = 0;
    size_t digits = 0;
    for (; i < search.size() && search[i] >= L'0' && search[i] <= L'9'; ++i, ++digits) {
        n = n * 10 + static_cast<uint64_t>(search[i] - L'0');
        if (n > UINT32_MAX) return false;
    }
    if (!digits || search.find_first_not_of(L' ', i) != std::wstring::npos) return false;
    role = static_cast<uint32_t>(n);
    return true;
}

const char* pack_unlinked(bool ready, bool failed, uint32_t packs_read, uint32_t packs_failed) {
    if (!ready) return "Loading...";
    return failed || !packs_read || packs_failed ? "Not known" : "No speaker link in the game data";
}

namespace {

std::string utf8(const std::wstring& w) {
    std::string out;
    for (size_t i = 0; i < w.size(); ++i) {
        uint32_t c = static_cast<uint16_t>(w[i]);
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < w.size() && (static_cast<uint16_t>(w[i + 1]) & 0xFC00) == 0xDC00)
            c = 0x10000 + ((c - 0xD800) << 10) + (static_cast<uint16_t>(w[++i]) - 0xDC00);
        if (c < 0x80) out += static_cast<char>(c);
        else if (c < 0x800) {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            out += static_cast<char>(0xE0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (c >> 18));
            out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return out;
}

} // namespace

PackWho pack_who(const PackSpeaker& s, const PackNameLookup& name) {
    PackWho who;
    PackSpeaker shown = s;
    // The name: read, cleaned. One that cleans to nothing ("[null]") is no name.
    PackName n;
    std::wstring text;
    if (s.name_text && name) {
        n = name(s.name_text);
        if (n.found && !n.locked) {
            text = pack_clean_name(n.text);
            if (text.empty()) shown.name_text = 0;
        }
    }
    const bool creature = s.type == 67 || s.type == 199;
    if (s.player || creature) {
        if (creature && s.other_name) {
            // The scripts give the line another name id. Two ids often hold one name,
            // so the creature stays only when both read as the same words.
            const PackName other = name ? name(s.other_name) : PackName{};
            const std::wstring theirs = other.found && !other.locked ? pack_clean_name(other.text) : std::wstring();
            if (text.empty() || theirs != text) {
                shown = {};
                shown.type = 140;
                shown.several = true;
                who.label = shown.label();
                return who;
            }
        }
        who.known = true;
        who.dim = false;
        who.name_reads = creature && !text.empty();
        who.name_locked = creature && s.name_text && text.empty() && shown.name_text;
        who.label = shown.label(utf8(text));
        return who;
    }
    if (shown.name_text) {
        who.known = true;
        if (!text.empty()) {
            who.dim = false;
            who.name_reads = true;
            who.label = utf8(text);
            return who;
        }
        // Linked, and it does not read: say so, and keep the voice that is known.
        who.name_locked = true;
        const std::string note = s.voice_note();
        who.label = "Name is encrypted (" + (note.empty() ? "text " + std::to_string(s.name_text) : note) + ")";
        return who;
    }
    who.label = shown.label();
    return who;
}

void SpeakerIndex::add(uint32_t ordinal, const cntc::Pack& pack) {
    for (const auto& o : pack.objects) {
        const auto field = [&](uint32_t f) { return pack.u32(o, f); };
        const uint64_t self = key(ordinal, o.begin);
        if (o.type == 41) {
            // Type 41: lines at +56 (96 bytes each), cast at +72 (72 each).
            // Line +16 selects a cast member, +20 is the global text id.
            // A cast member can name an NPC (+16) and a localized name (+24).
            // The player slot has the wildcard race/sex pair (5,2) and no NPC. One that
            // brings a name of its own is someone else (or can't be told apart).
            auto local_array = [&](uint32_t at, uint32_t stride) -> uint32_t {
                const uint32_t begin = field(at);
                if (begin < o.begin || begin >= o.end || field(at + 8) > (o.end - begin) / stride ||
                    reference(ordinal, o, at) != key(ordinal, begin)) return 0;
                return begin - o.begin;
            };
            const uint32_t lines = local_array(56, 96), cast = local_array(72, 72);
            if (!lines || !cast) continue;
            for (uint32_t i = 0; i < field(64); ++i) {
                const uint32_t line = lines + i * 96, slot = field(line + 16);
                if (slot >= field(80) || !field(line + 20)) continue;
                const uint32_t actor = cast + 72 * slot;
                if (field(actor) != slot) continue;
                Link& link = lines_[field(line + 20)];
                link.character = reference(ordinal, o, actor + 16);
                link.name = field(actor + 24);
                link.player = !link.character && !link.name && field(actor + 8) == 5 &&
                              field(actor + 12) == 2;
            }
            continue;
        }
        if (o.type == 141) {
            if (const uint32_t text = field(16)) lines_[text].records.push_back(self);
            continue;
        }
        if (o.type == 174 || o.type == 175 || o.type == 176) {
            // A dialogue script. 175 is the player's slot and 176 another speaker's
            // (name textId at +72); both point at their line group at +40. The data
            // that follows a script object pairs each line with its slot: a reference
            // to a line record, and 24 bytes on a reference to the slot.
            if (o.type != 174) {
                Slot& slot = slots_[self];
                slot.player = o.type == 175;
                slot.group = reference(ordinal, o, 40);
                slot.name = o.type == 176 ? field(72) : 0;
            }
            // The references are sorted by field. One field read twice (a damaged
            // file) counts once, as its first: so the walk ahead passes at most 24
            // different fields and takes the first at +24, and never costs squared time.
            for (size_t i = 0; i < o.refs.size(); ++i) {
                const auto& line = o.refs[i];
                if (i && o.refs[i - 1].field == line.field) continue;
                if (line.field > UINT32_MAX - 24) break;
                for (size_t j = i + 1; j < o.refs.size() && o.refs[j].field <= line.field + 24; ++j) {
                    if (o.refs[j].field == o.refs[j - 1].field) continue;
                    if (o.refs[j].field != line.field + 24) continue;
                    const auto& who = o.refs[j];
                    // Kept unchecked: the line or the slot may sit in a pack not read
                    // yet. find() only follows a pair whose two ends are what they must be.
                    said_.emplace(key(line.external ? line.target_file_index : ordinal, line.target_offset),
                                  key(who.external ? who.target_file_index : ordinal, who.target_offset));
                    break;
                }
            }
            continue;
        }
        if (o.type == 420) {
            // A voice role: id +20, race +40, sex +44 (80 bytes in the live archive).
            if (o.end - o.begin >= 48) roles_[self] = {field(20), field(40), field(44)};
            continue;
        }
        if (o.type != 140 && o.type != 67 && o.type != 199) continue;
        PackSpeaker& obj = objects_[self];
        obj.type = o.type;
        obj.id = o.type == 67 ? field(40) : field(20);
        if (o.type == 67) obj.name_text = field(404);   // 0 when the object is shorter
        obj.code = o.code_name;   // from its name field: a string in its bytes can be another object's
        if (o.type == 140) {
            // The group points at a run of type 141 records (GUID, text id,
            // role) and at its voice object. A role alone is not an NPC id.
            voices_[self] = reference(ordinal, o, 72);
            const uint32_t first = field(40);
            if (reference(ordinal, o, 40) != key(ordinal, first) || first != o.end) continue;
            for (uint32_t i = 0; i < field(48); ++i) {
                const uint64_t at = uint64_t(first) + uint64_t(i) * 24;
                if (at + 24 > pack.content.size()) break;
                const auto* line = pack.object_at(static_cast<uint32_t>(at));
                if (!line || line->type != 141) break;
                if (uint32_t id = pack.u32(*line, 16)) {
                    auto& groups = lines_[id].groups;
                    if (std::find(groups.begin(), groups.end(), self) == groups.end()) groups.push_back(self);
                }
            }
        } else if (o.type == 67 || o.type == 199) {
            for (const auto& ref : o.refs) {
                const auto target = key(ref.external ? ref.target_file_index : ordinal, ref.target_offset);
                if (keep_creatures_ && o.type == 67) creature_refs_.emplace_back(target, self);
                auto [it, inserted] = owners_.emplace(target, self);
                // More than one creature can use a voice. Do not pick one arbitrarily.
                if (!inserted && it->second != self) it->second = 0;
            }
        }
    }
}

std::vector<SpeakerIndex::CreatureLine> SpeakerIndex::creature_lines() const {
    std::vector<CreatureLine> out;
    if (!keep_creatures_) return out;
    // Only what points at a line group: most of a creature's references are something else.
    std::unordered_map<uint64_t, std::vector<uint32_t>> owners;
    for (const auto& [target, creature] : creature_refs_) {
        const auto t = objects_.find(target);
        const auto c = objects_.find(creature);
        if (t != objects_.end() && t->second.type == 140 && c != objects_.end() && c->second.id)
            owners[target].push_back(c->second.id);
    }
    for (const auto& [text, link] : lines_) {
        for (const uint64_t group : link.groups)
            if (const auto it = owners.find(group); it != owners.end())
                for (const uint32_t id : it->second) out.push_back({id, text});
        if (const auto c = objects_.find(link.character); c != objects_.end() && c->second.type == 67 && c->second.id)
            out.push_back({c->second.id, text});
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::vector<uint32_t> SpeakerIndex::creature_names() const {
    std::vector<uint32_t> out;
    for (const auto& [at, o] : objects_)
        if (o.type == 67 && o.name_text) out.push_back(o.name_text);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

PackSpeaker SpeakerIndex::find(uint32_t text) const {
    auto it = lines_.find(text);
    if (it == lines_.end()) return {};
    const Link& link = it->second;
    PackSpeaker result;

    // The slots the scripts give this line, and every group that has to do with it.
    std::vector<uint64_t> groups = link.groups;
    bool slot = false, player = true, unnamed = false, several = false;
    uint32_t name = 0;
    for (const uint64_t record : link.records) {
        const auto pairs = said_.equal_range(record);
        for (auto p = pairs.first; p != pairs.second; ++p) {
            const auto s = slots_.find(p->second);
            if (s == slots_.end()) continue;
            slot = true;
            if (!s->second.player) player = false;
            if (!s->second.name) unnamed = true;
            else if (name && name != s->second.name) several = true;
            else name = s->second.name;
            if (s->second.group && std::find(groups.begin(), groups.end(), s->second.group) == groups.end())
                groups.push_back(s->second.group);
        }
    }
    // The voice role: its race and sex when every group agrees, its id when they share it.
    bool first = true, same_voice = true, same_role = true;
    Role role;
    for (const uint64_t group : groups) {
        const auto v = voices_.find(group);
        const auto r = v == voices_.end() ? roles_.end() : roles_.find(v->second);
        if (r == roles_.end()) {
            same_voice = same_role = false;
            break;
        }
        if (first) role = r->second;
        else {
            if (r->second.race != role.race || r->second.sex != role.sex) same_voice = false;
            if (r->second.id != role.id) same_role = false;
        }
        first = false;
    }
    const auto describe = [&](PackSpeaker& s) {
        if (first) return;
        if (same_voice && role.race < PackSpeaker::kNone && role.sex < PackSpeaker::kNone) {
            s.race = static_cast<uint8_t>(role.race);
            s.sex = static_cast<uint8_t>(role.sex);
        }
        if (same_role) s.role = role.id;
    };

    // A scene's cast comes first: the player, a creature, or a name.
    if (link.player || link.name) {
        result.player = link.player;
        result.name_text = link.name;
    }
    const auto actor = objects_.find(link.character);
    if (!link.player && actor != objects_.end() && (actor->second.type == 67 || actor->second.type == 199)) {
        result = actor->second;
        if (link.name) result.name_text = link.name;   // the scene's name for it comes first
    }
    if (result.known()) {
        describe(result);
        return result;
    }

    // A text can sit in several groups. It names a creature only when every one of
    // them belongs to that creature alone.
    uint64_t speaker = 0;
    for (const uint64_t group : link.groups) {
        const auto owner = owners_.find(group);
        const uint64_t who = owner == owners_.end() ? 0 : owner->second;
        if (!who || (speaker && who != speaker)) {
            speaker = 0;
            break;
        }
        speaker = who;
    }
    if (speaker) {
        PackSpeaker owner = objects_.at(speaker);
        if (several) {   // the scripts give it to speakers with different names
            result.type = 140;
            result.several = true;
            return result;
        }
        // A slot gives a name, and it is not the creature's own textId: kept
        // for pack_who(), which reads both and shows the creature only if they agree.
        // A slot without a name beside it says nothing against that name.
        if (name != 0 && name != owner.name_text) owner.other_name = name;
        describe(owner);
        return owner;
    }
    if (slot && player) {
        // Only the player's slots: the line is the player's, in this race and sex.
        result.player = true;
        describe(result);
        return result;
    }
    if (slot && name && !unnamed && !several) {
        result.name_text = name;   // every slot gives the one name
        describe(result);
        return result;
    }
    describe(result);
    if (result.role || result.race != PackSpeaker::kNone) {
        result.type = 420;
        result.id = role.id;
    } else if (!link.groups.empty()) {
        result = objects_.at(link.groups.front());
        result.name_text = 0;   // a group has no name of its own
    } else if (slot) {
        result.type = 140;   // in a script, with nothing more told
    }
    result.several = several;
    return result;
}

} // namespace castlemist::ui::shell
