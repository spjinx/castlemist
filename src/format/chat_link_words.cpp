/// @file
/// @brief Chat links in words (castlemist/format/chat_link_words.h).

#include "castlemist/format/chat_link_words.h"

#include "castlemist/format/chat_link_list.h"
#include "castlemist/format/chat_link_texts.h"
#include "castlemist/format/content_map.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <optional>

namespace castlemist::chat {

namespace {

constexpr uint32_t kItemType = cmap::CONTENT_TYPE_ITEM, kSkinType = cmap::CONTENT_TYPE_SKIN, kSkillType = 64, kTraitType = 77;

// LinkPart::change: which line it is.
constexpr int kCoin = 1, kText = 2, kObjective = 3, kObjectiveMap = 4, kProfession = 10, kSpec = 20, kTrait = 30, kSkill = 40, kCompanion = 50,
              kInactive = 60, kWeapons = 70, kVariant = 80, kSlot = 200;

using Choice = std::pair<uint32_t, std::string>;

std::string utf8(const std::u16string& w) {
    const auto* s = reinterpret_cast<const wchar_t*>(w.data());
    const int n = w.empty() ? 0 : WideCharToMultiByte(CP_UTF8, 0, s, static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(n > 0 ? static_cast<size_t>(n) : 0, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, s, static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::string trimmed(const std::string& s) {
    const size_t b = s.find_first_not_of(" \t\r\n");
    return b == std::string::npos ? std::string() : s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}
std::string lower(std::string s) {   // the names in question have plain letters
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return s;
}
std::string capital(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}
std::optional<uint32_t> number(const std::string& s) {
    if (s.empty() || s.size() > 9 || !std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; })) return std::nullopt;
    return static_cast<uint32_t>(std::stoul(s));
}

const char* type_word(uint32_t type) {
    switch (type) {
    case kItemType: return "item";
    case kSkinType: case cmap::CONTENT_TYPE_MOUNT_SKIN: return "skin";
    case cmap::CONTENT_TYPE_OUTFIT: return "outfit";
    case kSkillType: return "skill";
    case kTraitType: return "trait";
    case kColorType: return "dye";
    case kPetType: return "pet";
    case kGliderType: return "glider";
    case kDoorwayType: return "doorway";
    case kMapType: return "map";
    case kObjectiveType: return "objective";
    case kSpecializationType: return "specialization";
    default: return "number";
    }
}
/// The first byte of the links that name an object of @p type; 0xff: none does.
uint8_t header_of(uint32_t type) {
    for (const LinkKind& k : link_kinds())
        if (k.type == type) return k.header;
    return 0xff;
}

// ---- names

std::string stored_text(const LinkWords& w, uint32_t text) { return text && w.text ? w.text(text) : std::string(); }

std::string known_name(const LinkWords& w, uint32_t type, uint32_t id) {
    // The place before what stands there: an objective's own name is only "Red Mill".
    if (const auto* o = type == kObjectiveType && w.facts ? w.facts->objective(id) : nullptr) {
        const std::string what = cmap::clean_text_name(stored_text(w, o->text)), area = cmap::clean_text_name(stored_text(w, o->area));
        if (!area.empty()) return what.empty() || area == what ? area : area + " (" + what + ")";
        if (!what.empty()) return what;
    }
    std::string name = w.name ? w.name(type, id) : std::string();
    if (name.empty() && type == kPetType && w.facts)
        if (const auto* pet = w.facts->pet(id)) return cmap::clean_text_name(stored_text(w, pet->text));
    return name;
}
std::string shown_name(const LinkWords& w, uint32_t type, uint32_t id) {
    const std::string name = known_name(w, type, id);
    return name.empty() ? capital(type_word(type)) + " " + std::to_string(id) : name;
}

LinkPart part(std::string label, const LinkWords& w, uint32_t type, uint32_t id, int change = -1) {
    LinkPart p;
    p.label = std::move(label);
    p.change = change;
    p.empty = id == 0;
    p.value = id ? shown_name(w, type, id) : "None";
    if (id) p.type = type, p.id = id;
    return p;
}
LinkPart line(std::string label, std::string value, int change = -1) {
    LinkPart p;
    p.label = std::move(label);
    p.empty = value.empty();
    p.value = value.empty() ? "None" : std::move(value);
    p.change = change;
    return p;
}

// ---- builds

constexpr const char* kSkillSlots[] = {"Heal", "Utility 1", "Utility 2", "Utility 3", "Elite"};

LinkPart palette_part(std::string label, const LinkWords& w, const BuildLink& b, uint16_t palette, uint8_t legend_code, int change) {
    if (!palette) return part(std::move(label), w, kSkillType, 0, change);
    if (w.facts)
        // Without a legend it knows, a revenant's number does not say which skill it is.
        if (const auto* s = w.facts->skill(palette, b.profession, legend_code); s && (legend(legend_code) || !w.facts->by_legend(palette, b.profession)))
            return part(std::move(label), w, kSkillType, s->skill, change);
    return line(std::move(label), "Skill place " + std::to_string(palette), change);
}
uint8_t legend_of(const BuildLink& b, size_t i) { return b.profession == BuildLink::kRevenant ? b.companion(i) : uint8_t{0}; }

std::string weapon_words(const BuildLink& b) {
    std::string out;
    for (uint16_t t : b.weapons) {
        const char* name = weapon_name(t);
        out += (out.empty() ? "" : ", ") + (name ? std::string(name) : "Weapon " + std::to_string(t));
    }
    return out;
}

void build_parts(const BuildLink& b, const LinkWords& w, std::vector<LinkPart>& out) {
    const char* profession = profession_name(b.profession);
    out.push_back(line("Profession", profession ? profession : "Unknown (" + std::to_string(b.profession) + ")", kProfession));
    for (size_t i = 0; i < 3; ++i) {
        const BuildLink::Spec& s = b.specs[i];
        out.push_back(part("Specialization " + std::to_string(i + 1), w, kSpecializationType, s.id, kSpec + static_cast<int>(i)));
        if (!s.id) continue;
        const auto* spec = w.facts ? w.facts->specialization(s.id) : nullptr;
        for (size_t c = 0; c < 3; ++c) {
            static constexpr const char* kPlace[] = {"", "The top one", "The middle one", "The bottom one"};
            const uint8_t pick = s.picks[c];
            const uint32_t trait = pick && spec ? spec->traits[3 * c + pick - 1] : 0;
            const std::string label = "Trait " + std::to_string(c + 1);
            const int change = kTrait + static_cast<int>(3 * i + c);
            LinkPart p = trait ? part(label, w, kTraitType, trait, change) : line(label, kPlace[pick], change);
            p.depth = 1;
            out.push_back(std::move(p));
        }
    }
    const bool ranger = b.profession == BuildLink::kRanger, revenant = b.profession == BuildLink::kRevenant;
    for (size_t water = 0; water < 2; ++water) {
        const std::string where = water ? ", under water" : "";
        for (size_t i = 0; i < 2 && (ranger || revenant); ++i) {
            const size_t at = 2 * water + i;
            const int change = kCompanion + static_cast<int>(at);
            const uint8_t code = b.companion(at);
            if (ranger) {
                out.push_back(part("Pet " + std::to_string(i + 1) + where, w, kPetType, code, change));
                continue;
            }
            LinkPart p = line("Legend " + std::to_string(i + 1) + where, legend(code) ? legend(code)->name : code ? "Legend " + std::to_string(code) : "", change);
            if (const Legend* l = legend(code)) p.type = kSkillType, p.id = l->skill;
            out.push_back(std::move(p));
        }
        for (size_t i = 0; i < 5; ++i) {
            const size_t at = 2 * i + water;
            out.push_back(palette_part(kSkillSlots[i] + where, w, b, b.skills[at], legend_of(b, 2 * water), kSkill + static_cast<int>(at)));
        }
        for (size_t i = 0; i < 3 && revenant; ++i) {
            const size_t at = 3 * water + i;
            out.push_back(palette_part("Legend 2, utility " + std::to_string(i + 1) + where, w, b, b.inactive(at), b.companion(2 * water + 1),
                                       kInactive + static_cast<int>(at)));
        }
    }
    out.push_back(line("Weapons", weapon_words(b), kWeapons));
    for (size_t i = 0; i < b.variants.size(); ++i)
        out.push_back(part("Changed weapon skill", w, kSkillType, b.variants[i], kVariant + static_cast<int>(i)));
}

// ---- finding what was typed

/// One of @p choices by what the user typed: its number, its name, or the start or a piece of it.
std::optional<uint32_t> choose(const std::string& typed, const std::vector<Choice>& choices, const std::string& what, std::string& wrong) {
    const std::string want = lower(trimmed(typed));
    if (const auto id = number(want)) {
        if (std::ranges::any_of(choices, [&](const Choice& c) { return c.first == *id; })) return id;
        wrong = "There is no " + what + " " + want + " for this place.";
        return std::nullopt;
    }
    std::vector<const Choice*> hits;
    for (int pass = 0; pass < 3 && hits.empty(); ++pass)
        for (const Choice& c : choices) {
            const std::string name = lower(c.second);
            if (name.empty()) continue;
            if (pass == 0 ? name == want : pass == 1 ? name.starts_with(want) : name.find(want) != std::string::npos) hits.push_back(&c);
        }
    if (hits.empty()) {
        wrong = "No " + what + " for this place is called \"" + trimmed(typed) + "\".";
        return std::nullopt;
    }
    // Two with one name are the same to the user: the first will do.
    if (std::ranges::all_of(hits, [&](const Choice* c) { return c->second == hits[0]->second; })) return hits[0]->first;
    wrong = "More than one fits: ";
    for (size_t i = 0; i < std::min<size_t>(hits.size(), 4); ++i) wrong += (i ? ", " : "") + hits[i]->second;
    wrong += hits.size() > 4 ? " and more." : ".";
    return std::nullopt;
}

bool is_link(const std::string& s) { return s.starts_with("[&") || s.starts_with("&"); }

/// An object of a type, by its link when it has one, or by its number or name.
std::optional<uint32_t> object_of(const std::string& typed, uint32_t type, const LinkWords& w, std::string& wrong) {
    const std::string text = trimmed(typed), what = type_word(type);
    if (is_link(text)) {
        const Decoded d = decode(text);
        if (d.ok && d.header == header_of(type)) return d.primary_id;
        wrong = "This is not the link of " + std::string(what == "item" || what == "outfit" ? "an " : "a ") + what + ".";
        return std::nullopt;
    }
    return choose(text, w.all ? w.all(type) : std::vector<Choice>(), what, wrong);
}

bool none(const std::string& typed) {
    const std::string s = lower(trimmed(typed));
    return s.empty() || s == "none" || s == "0";
}

LinkChange failed(std::string why) { return {{}, std::move(why)}; }

LinkChange change_build(BuildLink b, int change, const std::string& typed, const LinkWords& w) {
    std::string wrong;
    const auto done = [&] {
        std::string link = encode_build(b);
        if (link.empty()) return failed("The link would be too long.");
        if (const std::string why = decode(link).refused; !why.empty()) return failed("The game would not take that. " + why);
        return LinkChange{std::move(link), {}};
    };
    if (change == kProfession) {
        std::vector<Choice> all;
        for (uint8_t i = 1; profession_name(i); ++i) all.emplace_back(i, profession_name(i));
        const auto id = choose(typed, all, "profession", wrong);
        if (!id) return failed(wrong);
        if (*id != b.profession) b = {};   // nothing of one profession fits another
        b.profession = static_cast<uint8_t>(*id);
        return done();
    }
    if (change == kWeapons) {
        std::vector<Choice> all;
        for (uint16_t t : weapon_types()) all.emplace_back(t, weapon_name(t));
        b.weapons.clear();
        for (size_t at = 0; !none(typed) && at <= typed.size();) {
            const size_t end = std::min(typed.find(',', at), typed.size());
            if (const std::string one = trimmed(typed.substr(at, end - at)); !one.empty()) {
                const auto id = choose(one, all, "weapon", wrong);
                if (!id) return failed(wrong);
                b.weapons.push_back(static_cast<uint16_t>(*id));
            }
            at = end + 1;
        }
        if (b.weapons.size() > BuildLink::kMostWeapons) return failed("A build has 8 weapons at most.");
        return done();
    }
    if (change >= kVariant && change < kVariant + static_cast<int>(b.variants.size())) {
        const auto at = static_cast<size_t>(change - kVariant);
        if (none(typed)) {
            b.variants.erase(b.variants.begin() + static_cast<std::ptrdiff_t>(at));
            return done();
        }
        const auto id = object_of(typed, kSkillType, w, wrong);
        if (!id) return failed(wrong);
        b.variants[at] = *id;
        return done();
    }
    if (!w.facts) return failed("The game's content is not read yet.");
    if (change >= kSpec && change < kSpec + 3) {
        BuildLink::Spec& s = b.specs[static_cast<size_t>(change - kSpec)];
        if (none(typed)) {
            s = {};
            return done();
        }
        std::vector<Choice> all;
        for (const auto& x : w.facts->specializations)
            if (x.id < 0x100) all.emplace_back(x.id, known_name(w, kSpecializationType, x.id));
        const auto id = choose(typed, all, "specialization", wrong);
        if (!id) return failed(wrong);
        if (std::ranges::any_of(b.specs, [&](const auto& o) { return &o != &s && o.id == *id; })) return failed("The build has this specialization already.");
        if (*id != s.id) s = {static_cast<uint8_t>(*id), {}};
        return done();
    }
    if (change >= kTrait && change < kTrait + 9) {
        const auto at = static_cast<size_t>(change - kTrait);
        BuildLink::Spec& s = b.specs[at / 3];
        uint8_t& pick = s.picks[at % 3];
        if (none(typed)) {
            pick = 0;
            return done();
        }
        const auto* spec = w.facts->specialization(s.id);
        if (!spec) return failed("Pick the specialization first.");
        std::vector<Choice> all;
        for (size_t i = 0; i < 3; ++i) {
            const uint32_t trait = spec->traits[3 * (at % 3) + i];
            all.emplace_back(trait, known_name(w, kTraitType, trait));
        }
        const std::string text = trimmed(typed), low = lower(text);
        std::optional<uint32_t> id;
        if (low == "1" || low == "top") id = all[0].first;
        else if (low == "2" || low == "middle") id = all[1].first;
        else if (low == "3" || low == "bottom") id = all[2].first;
        else if (const Decoded d = is_link(text) ? decode(text) : Decoded{}; d.ok && d.header == kTraitLink) id = choose(std::to_string(d.primary_id), all, "trait", wrong);
        else id = choose(text, all, "trait", wrong);
        if (!id) return failed(wrong);
        for (uint8_t i = 0; i < 3; ++i)
            if (all[i].first == *id) pick = static_cast<uint8_t>(i + 1);
        return done();
    }
    if (change >= kCompanion && change < kCompanion + 4) {
        uint8_t& own = b.own[static_cast<size_t>(change - kCompanion)];
        if (none(typed)) {
            own = 0;
            return done();
        }
        std::vector<Choice> all;
        const bool ranger = b.profession == BuildLink::kRanger;
        if (ranger) {
            for (const auto& x : w.facts->pets)
                if (x.id < 0x100) all.emplace_back(x.id, known_name(w, kPetType, x.id));
        } else {
            for (uint8_t i = 1; legend(i); ++i) all.emplace_back(i, legend(i)->name);
        }
        const auto id = choose(typed, all, ranger ? "pet" : "legend", wrong);
        if (!id) return failed(wrong);
        own = static_cast<uint8_t>(*id);
        return done();
    }
    const bool skill = change >= kSkill && change < kSkill + 10, inactive = change >= kInactive && change < kInactive + 6;
    if (!skill && !inactive) return failed("This line cannot be changed.");
    const auto at = static_cast<size_t>(change - (skill ? kSkill : kInactive));
    const size_t water = skill ? at % 2 : at / 3;
    const auto put = [&](uint16_t palette) {
        if (skill) b.skills[at] = palette;
        else b.set_inactive(at, palette);
    };
    if (none(typed)) {
        put(0);
        return done();
    }
    using Use = LinkFacts::Use;
    const Use use = !skill ? Use::Utility : at / 2 == 0 ? Use::Heal : at / 2 == 4 ? Use::Elite : Use::Utility;
    const uint8_t legend_code = legend_of(b, 2 * water + (skill ? 0 : 1));
    if (b.profession == BuildLink::kRevenant && !legend_code) return failed("Pick the legend first.");
    std::vector<Choice> all;   // by skill
    std::vector<uint16_t> palettes;
    for (const auto& s : w.facts->skills)
        if (s.use == use && s.profession == b.profession && s.legend == legend_code) {
            all.emplace_back(s.skill, known_name(w, kSkillType, s.skill));
            palettes.push_back(s.palette);
        }
    std::string text = trimmed(typed);
    if (is_link(text)) {
        const Decoded d = decode(text);
        if (!d.ok || d.header != kSkillLink) return failed("This is not the link of a skill.");
        text = std::to_string(d.primary_id);
    }
    const auto id = choose(text, all, "skill", wrong);
    if (!id) return failed(wrong);
    put(palettes[static_cast<size_t>(std::ranges::find(all, *id, &Choice::first) - all.begin())]);
    return done();
}

uint32_t field(const Decoded& d, size_t i) { return i < d.fields.size() ? static_cast<uint32_t>(d.fields[i].value) : 0; }

} // namespace

bool read_coins(const std::string& typed, uint32_t& copper) {
    uint64_t total = 0;
    size_t at = 0;
    bool any = false, bare = false;
    const std::string s = lower(typed);
    const auto space = [&] {
        while (at < s.size() && (s[at] == ' ' || s[at] == ',' || s[at] == '\t')) ++at;
    };
    for (space(); at < s.size(); space()) {
        const size_t from = at;
        uint64_t n = 0;
        while (at < s.size() && s[at] >= '0' && s[at] <= '9' && at - from < 11) n = n * 10 + static_cast<uint64_t>(s[at++] - '0');
        if (at == from) return false;
        space();
        const size_t word = at;
        while (at < s.size() && s[at] >= 'a' && s[at] <= 'z') ++at;
        const std::string unit = s.substr(word, at - word);
        if (unit == "g" || unit == "gold") total += n * 10000;
        else if (unit == "s" || unit == "silver") total += n * 100;
        else if (unit.empty() || unit == "c" || unit == "copper") total += n;
        else return false;
        if (any && (unit.empty() || bare)) return false;   // a number alone is all copper
        bare = unit.empty();
        any = true;
    }
    if (!any || total > 0xFFFFFFFF) return false;
    copper = static_cast<uint32_t>(total);
    return true;
}

std::string link_title(const Decoded& d, const LinkWords& w) {
    if (!d.ok) return {};
    switch (d.header) {
    case kChannelLink: {
        const char* name = channel_name(static_cast<uint8_t>(field(d, 0)));
        return name ? std::string(name) + " chat" : "Chat channel " + std::to_string(field(d, 0));
    }
    case kCoinLink: return coin_words(field(d, 0));
    case kTextLink: {
        const std::string text = cmap::clean_text_name(plain_text(stored_text(w, d.primary_id)));   // coloured words too
        return text.empty() ? "Text " + std::to_string(d.primary_id) : text;
    }
    case kPvpGameLink: return "PvP game";
    case kUserLink: return d.user->name.empty() ? "A player" : utf8(d.user->name);
    case kObjectiveLink: return shown_name(w, kObjectiveType, d.primary_id);
    case kBuildLink: {
        const char* p = profession_name(d.build->profession);
        return p ? std::string(p) + " build" : "Build";
    }
    case kWardrobeLink: case kTravelLink: return d.type;
    default: break;
    }
    const int kind = link_kind_of_header(d.header);
    if (kind < 0) return d.type;
    const LinkKind& k = link_kinds()[static_cast<size_t>(kind)];
    const std::string name = known_name(w, k.type, d.primary_id);
    return name.empty() ? std::string(k.name) + " " + std::to_string(d.primary_id) : name;
}

std::vector<LinkPart> link_parts(const Decoded& d, const LinkWords& w) {
    std::vector<LinkPart> out;
    if (!d.ok) return out;
    switch (d.header) {
    case kChannelLink: {
        const char* name = channel_name(static_cast<uint8_t>(field(d, 0)));
        out.push_back(line("Channel", name ? name : "Unknown"));
        break;
    }
    case kCoinLink: out.push_back(line("Amount", coin_words(field(d, 0)), kCoin)); break;
    case kItemLink:
        if (const auto item = item_of(d)) {
            out.push_back(part("Item", w, kItemType, item->item));
            out.push_back(line("How many", std::to_string(item->quantity)));
            if (item->skin) out.push_back(part("Skin", w, kSkinType, item->skin));
            if (item->upgrade1) out.push_back(part("Upgrade 1", w, kItemType, item->upgrade1));
            if (item->upgrade2) out.push_back(part("Upgrade 2", w, kItemType, item->upgrade2));
        }
        break;
    case kTextLink:
        for (const TextPiece& t : d.texts) {
            LinkPart p;
            if (t.kind == TextPiece::Kind::Words) {
                p = line(t.depth ? "Filled in" : "Words", utf8(t.words));
            } else if (t.kind == TextPiece::Kind::Number) {
                p = line("Filled in", std::to_string(t.number));
            } else {
                const std::string stored = stored_text(w, t.text);
                // A text on its own can be changed; one with more in it stays as it is.
                p = line("Text " + std::to_string(t.text), stored.empty() ? "This text is locked, or there is none." : plain_text(stored), d.texts.size() == 1 ? kText : -1);
                p.empty = stored.empty();
            }
            p.depth = t.depth ? 1 : 0;
            out.push_back(std::move(p));
        }
        break;
    case kPvpGameLink: out.push_back(line("Game", guid_text(d.game))); break;
    case kUserLink:
        out.push_back(line("Name", utf8(d.user->name)));
        out.push_back(line("Account", guid_text(d.user->guid)));
        break;
    case kObjectiveLink:
        out.push_back(part("Objective", w, kObjectiveType, field(d, 0), kObjective));
        out.push_back(part("Map", w, kMapType, field(d, 1), kObjectiveMap));
        break;
    case kBuildLink: build_parts(*d.build, w, out); break;
    case kWardrobeLink: case kTravelLink: {
        const auto kinds = look_slots(d.header);
        for (size_t i = 0; i < kinds.size(); ++i) {
            const LookLink::Slot& s = d.look->slots[i];
            LinkPart p = part(kinds[i].name, w, kinds[i].type, s.skin, kSlot + static_cast<int>(i));
            p.hidden = !(d.look->shown >> i & 1);
            p.has_dyes = kinds[i].dyes;
            p.dyes = s.dyes;
            for (size_t k = 0; k < 4 && p.has_dyes; ++k)
                if (s.dyes[k] > LookLink::kNoDye) p.dye_names[k] = shown_name(w, kColorType, s.dyes[k]);
            out.push_back(std::move(p));
        }
        break;
    }
    default:
        if (const int kind = link_kind_of_header(d.header); kind >= 0)
            out.push_back(part(link_kinds()[static_cast<size_t>(kind)].name, w, link_kinds()[static_cast<size_t>(kind)].type, d.primary_id));
    }
    return out;
}

std::vector<std::string> link_notes(const Decoded& d) {
    std::vector<std::string> out;
    if (!d.ok) return out;
    if (!d.refused.empty()) out.push_back("The game does not take this link. " + d.refused);
    if (no_longer_shown(d.header)) out.push_back("The game no longer shows links of this kind, says the Guild Wars 2 Wiki.");
    if (d.header == kPvpGameLink) out.push_back("The game makes these links itself, for one match.");
    if (d.header == kUserLink) out.push_back("This link names a player. The app does not keep it.");
    if (d.header == kItemLink) out.push_back("Players say that some item links only work while the item is in your bags.");
    return out;
}

LinkChange change_part(const Decoded& d, int change, const std::string& typed, const LinkWords& w) {
    if (!d.ok) return failed("There is no link to change.");
    std::string wrong;
    if (d.header == kBuildLink) return change_build(*d.build, change, typed, w);
    if (d.header == kCoinLink && change == kCoin) {
        uint32_t copper = 0;
        if (!read_coins(typed, copper)) return failed("Type an amount, like 12g 50s 3c. The most is 429496g 72s 95c.");
        return {encode_coin(copper), {}};
    }
    if (d.header == kTextLink && change == kText) {
        const auto id = number(trimmed(typed));
        if (!id) return failed("Type the number of a text.");
        return {encode_id(kTextLink, *id), {}};
    }
    if (d.header == kObjectiveLink && change == kObjectiveMap) {
        const auto id = number(trimmed(typed));
        if (!id) return failed("Type the number of a map.");
        return {encode_objective(field(d, 0), *id), {}};
    }
    if (d.header == kObjectiveLink && change == kObjective) {
        if (!w.facts) return failed("The game's content is not read yet.");
        std::vector<Choice> all;
        for (const auto& o : w.facts->objectives) all.emplace_back(o.id, known_name(w, kObjectiveType, o.id));
        const auto id = choose(typed, all, "objective", wrong);
        if (!id) return failed(wrong);
        const auto* o = w.facts->objective(*id);
        return {encode_objective(*id, o && o->map ? o->map : field(d, 1)), {}};
    }
    if (d.look && change >= kSlot && change < kSlot + static_cast<int>(d.look->slots.size())) {
        LookLink l = *d.look;
        const auto at = static_cast<size_t>(change - kSlot);
        uint32_t skin = 0;
        if (!none(typed)) {
            const auto id = object_of(typed, look_slots(l.header)[at].type, w, wrong);
            if (!id) return failed(wrong);
            skin = *id;
        }
        if (skin > 0xffff) return failed("This number does not fit in a link.");
        l.slots[at].skin = static_cast<uint16_t>(skin);
        if (skin) l.shown = static_cast<uint16_t>(l.shown | 1u << at);
        return {encode_look(l), {}};
    }
    return failed("This line cannot be changed.");
}

LinkChange change_dyes(const Decoded& d, int change, const std::string& typed, const LinkWords& w) {
    if (!d.look || change < kSlot || change >= kSlot + static_cast<int>(d.look->slots.size()) || !look_slots(d.header)[static_cast<size_t>(change - kSlot)].dyes)
        return failed("This line has no dyes.");
    std::array<uint16_t, 4> dyes;
    dyes.fill(LookLink::kNoDye);
    std::string wrong;
    size_t n = 0;
    for (size_t from = 0; from <= typed.size() && !trimmed(typed).empty(); ++n) {
        if (n == dyes.size()) return failed("There are four dyes at most.");
        const size_t end = std::min(typed.find(',', from), typed.size());
        if (const std::string one = typed.substr(from, end - from); !none(one)) {
            const auto id = object_of(one, kColorType, w, wrong);
            if (!id) return failed(wrong);
            if (*id > 0xffff) return failed("This number does not fit in a link.");
            dyes[n] = static_cast<uint16_t>(*id);
        }
        from = end + 1;
    }
    LookLink l = *d.look;
    l.slots[static_cast<size_t>(change - kSlot)].dyes = dyes;
    return {encode_look(l), {}};
}

LinkChange change_shown(const Decoded& d, int change, bool shown) {
    if (!d.look || change < kSlot || change >= kSlot + static_cast<int>(d.look->slots.size())) return failed("This line is always shown.");
    LookLink l = *d.look;
    const auto bit = static_cast<uint16_t>(1u << (change - kSlot));
    l.shown = static_cast<uint16_t>(shown ? l.shown | bit : l.shown & ~bit);
    return {encode_look(l), {}};
}

std::string change_hint(const Decoded& d, int change) {
    if (change == kCoin) return "Like 12g 50s 3c";
    if (change == kText) return "The text's number";
    if (change == kObjective) return "Objective name or ID";
    if (change == kObjectiveMap) return "Map ID";
    if (change == kProfession) return "Profession name";
    if (change >= kSpec && change < kSpec + 3) return "Specialization name, or none";
    if (change >= kTrait && change < kTrait + 9) return "Trait name, or 1, 2, 3 from the top";
    if (change >= kCompanion && change < kCompanion + 4) return d.build && d.build->profession == BuildLink::kRanger ? "Pet name, or none" : "Legend name, or none";
    if (change == kWeapons) return "Like Axe, Sword, Staff";
    if (change >= kSlot && d.look && change < kSlot + static_cast<int>(d.look->slots.size())) {
        const uint32_t type = look_slots(d.header)[static_cast<size_t>(change - kSlot)].type;
        return capital(type_word(type)) + (header_of(type) != 0xff ? " name, ID, link or none" : " name, ID or none");
    }
    return "Skill name, ID, link or none";
}

const std::vector<LinkStart>& link_starts() {
    static const std::vector<LinkStart> all = [] {
        BuildLink build;
        build.profession = 1;
        const auto look = [](uint8_t header) {
            LookLink l;
            l.header = header;
            l.slots.resize(look_slots(header).size());
            l.shown = static_cast<uint16_t>((1u << l.slots.size()) - 1);
            return encode_look(l);
        };
        return std::vector<LinkStart>{{"Coins", encode_coin(10000)},      {"NPC text", encode_id(kTextLink, 7)}, {"WvW objective", encode_objective(6, 38)},
                                      {"Build", encode_build(build)},     {"Wardrobe", look(kWardrobeLink)},        {"Travel", look(kTravelLink)}};
    }();
    return all;
}

std::string link_report(const Decoded& d, const LinkWords& w) {
    if (!d.ok) return "This is not a chat link that can be read" + (d.error.empty() ? std::string() : ": " + d.error) + ".\n";
    std::string out = d.type + ": " + link_title(d, w) + "\n";
    for (const LinkPart& p : link_parts(d, w)) {
        out += std::string(p.depth ? 4 : 2, ' ') + p.label + ": " + p.value;
        if (const std::string id = std::to_string(p.id); p.type != LinkPart::kNoType && !p.value.ends_with(" " + id)) out += " (" + std::string(type_word(p.type)) + " " + id + ")";
        std::string dyes;
        for (const std::string& n : p.dye_names)
            if (!n.empty()) dyes += (dyes.empty() ? "" : ", ") + n;
        if (!dyes.empty()) out += "; dyes: " + dyes;
        if (p.hidden && !p.empty) out += "; hidden";
        out += "\n";
    }
    for (const std::string& n : link_notes(d)) out += n + "\n";
    return out;
}

} // namespace castlemist::chat
