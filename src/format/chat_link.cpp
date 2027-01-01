/// @file
/// @brief Guild Wars 2 chat links (castlemist/format/chat_link.h).

#include "castlemist/format/chat_link.h"

#include "castlemist/format/content_map.h"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <sstream>

namespace castlemist::chat {
namespace {

// Reverse lookup for the standard base64 alphabet (ABC..xyz0-9+/). 0xFF = skip.
std::array<uint8_t, 256> build_rev() {
    std::array<uint8_t, 256> t{};
    t.fill(0xFF);
    const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (int i = 0; i < 64; ++i) t[static_cast<uint8_t>(a[i])] = static_cast<uint8_t>(i);
    return t;
}

// Reads a payload from front to back.
struct Reader {
    const std::vector<uint8_t>& b;
    size_t at = 1;
    bool ok = true;
    size_t left() const { return b.size() - std::min(at, b.size()); }
    uint64_t take(size_t n) {
        if (left() < n) {
            ok = false;
            return 0;
        }
        uint64_t v = 0;
        for (size_t i = 0; i < n; ++i) v |= static_cast<uint64_t>(b[at + i]) << (8 * i);
        at += n;
        return v;
    }
    uint8_t u8() { return static_cast<uint8_t>(take(1)); }
    uint16_t u16() { return static_cast<uint16_t>(take(2)); }
    uint32_t u32() { return static_cast<uint32_t>(take(4)); }
};

constexpr const char* kTooShort = "It is too short.";
constexpr const char* kTooLong = "It has more bytes than the game reads.";

void add(Decoded& d, std::string label, uint64_t value, bool is_id = false) {
    d.fields.push_back({std::move(label), value, is_id});
}

// One id of 4 bytes. People also write it in 3: that still reads.
void parse_simple_id(Decoded& d, const std::string& id_label) {
    Reader r{d.raw};
    const auto id = static_cast<uint32_t>(r.take(std::clamp<size_t>(r.left(), 3, 4)));
    if (!r.ok) { d.error = "truncated: expected a 4-byte id"; return; }
    add(d, id_label, id, true);
    d.primary_id = id;
    d.primary_label = id_label;
    d.ok = true;
    if (d.raw.size() < 5) d.refused = kTooShort;
    else if (r.left()) d.refused = kTooLong;
}

void parse_channel(Decoded& d) {
    Reader r{d.raw};
    const uint8_t channel = r.u8();
    if (!r.ok) { d.error = "truncated chat channel link"; return; }
    add(d, "Channel", channel);
    d.ok = true;
    if (!channel_name(channel)) d.refused = "It is not a channel you can write in.";
    else if (r.left()) d.refused = kTooLong;
}

void parse_item(Decoded& d) {
    Reader r{d.raw};
    const uint8_t quantity = r.u8();
    const auto id = static_cast<uint32_t>(r.take(3));
    const uint8_t flags = r.u8();
    if (!r.ok) { d.error = "truncated item link"; return; }
    add(d, "Quantity", quantity);
    add(d, "Item id", id, true);
    d.primary_id = id;
    d.primary_label = "Item id";
    d.ok = true;

    // What a flag stands for is only there with the flag: the rest moves up.
    const auto part = [&](uint8_t flag, const char* label) {
        if (!(flags & flag) || !r.ok) return;
        const uint32_t v = r.u32();
        if (r.ok) add(d, label, v, true);
    };
    part(0x80, "Skin id");
    part(0x40, "Upgrade 1 id");
    part(0x20, "Upgrade 2 id");
    for (size_t i = 0; i < kItemTexts; ++i)
        if (flags & 0x10 >> i) d.item_keys |= static_cast<uint8_t>(1 << i);
    // A key for a text the item does not have is left out, so there can be fewer than flags.
    while (r.ok && r.left() >= 8 && d.key_values.size() < kItemTexts) {
        const auto from = static_cast<uint32_t>(r.at);
        d.key_values.push_back(r.take(8));
        d.secret.emplace_back(from, from + 8);
    }
    if (!r.ok) d.refused = kTooShort;
    else if (r.left() || d.key_values.size() > static_cast<size_t>(std::popcount(d.item_keys))) d.refused = kTooLong;
}

void parse_coin(Decoded& d) {
    Reader r{d.raw};
    const uint32_t copper = r.u32();
    if (!r.ok) { d.error = "truncated coin link"; return; }
    add(d, "Total copper", copper);
    add(d, "Gold", copper / 10000);
    add(d, "Silver", (copper / 100) % 100);
    add(d, "Copper", copper % 100);
    d.ok = true;
}

void parse_objective(Decoded& d) {
    Reader r{d.raw};
    const uint32_t objective = r.u32();
    const auto map = static_cast<uint32_t>(r.take(std::clamp<size_t>(r.left(), 3, 4)));
    if (!r.ok) { d.error = "truncated WvW objective link"; return; }
    add(d, "Objective id", objective, true);
    add(d, "Map id", map, true);
    d.primary_id = objective;
    d.primary_label = "Objective id";
    d.ok = true;
    if (d.raw.size() < 9) d.refused = kTooShort;
}

void parse_game(Decoded& d) {
    if (d.raw.size() < 17) { d.error = "truncated PvP game link"; return; }
    std::copy_n(d.raw.begin() + 1, 16, d.game.begin());
    d.ok = true;
    if (d.raw.size() > 17) d.refused = kTooLong;
}

void parse_user(Decoded& d) {
    if (d.raw.size() < 17) { d.error = "truncated user link"; return; }
    UserLink u;
    std::copy_n(d.raw.begin() + 1, 16, u.guid.begin());
    Reader r{d.raw, 17};
    bool closed = false, plain = true;
    while (r.left() >= 2 && !closed) {
        const uint16_t c = r.u16();
        closed = c == 0;
        if (!closed) u.name.push_back(static_cast<char16_t>(c));
        // The game wants letters, digits, spaces and dots; which letters it asks the system.
        plain &= closed || c >= 0x80 || c == ' ' || c == '.' || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
    }
    if (!closed) d.refused = "The name has no end mark.";
    else if (r.left()) d.refused = kTooLong;
    else if (u.name.size() > 72) d.refused = "The name is too long.";
    else if (!plain) d.refused = "The name has a sign that no name can have.";
    d.user = std::move(u);
    d.ok = true;
}

// ---- texts: 16-bit units. A number is written in digits of 15 bits, base 0x7f00, each plus
// 0x100; the high bit says that more follow. Smaller units are marks.

constexpr uint16_t kMore = 0x8000, kDigit = 0x100;
constexpr uint32_t kBase = 0x7f00;

struct TextReader {
    std::vector<uint16_t> units;
    std::vector<TextPiece>& out;
    std::vector<std::pair<uint32_t, uint32_t>> keys;   ///< units: from, to
    size_t at = 0;
    bool closed = false;                               ///< by the 0 unit at the very end

    explicit TextReader(const std::vector<uint8_t>& raw, std::vector<TextPiece>& pieces) : out(pieces) {
        for (size_t i = 1; i + 1 < raw.size(); i += 2) units.push_back(static_cast<uint16_t>(raw[i] | raw[i + 1] << 8));
    }
    bool more() const { return at < units.size(); }
    bool number(uint64_t& v, uint64_t most) {
        for (v = 0; more();) {
            const uint16_t u = units[at++], digit = u & ~kMore;
            if (digit < kDigit || digit - kDigit > most - v) return false;
            v += digit - kDigit;
            if (!(u & kMore)) return true;
            if (v > most / kBase) return false;
            v *= kBase;
        }
        return false;
    }
    bool words(uint8_t depth) {   // up to the mark 1
        TextPiece p;
        p.kind = TextPiece::Kind::Words;
        p.depth = depth;
        while (more()) {
            const uint16_t u = units[at++];
            if (u == 1) {
                out.push_back(std::move(p));
                return true;
            }
            if (u < 10) return false;
            p.words.push_back(static_cast<char16_t>(u));
        }
        return false;
    }
    // A text with what fills its places, up to its end. @p depth 0: the link's own.
    bool text(uint8_t depth) {
        if (depth > 8) return false;
        for (;;) {
            if (!more()) return false;
            const uint16_t mark = units[at];
            if (mark == 0 || mark == 1) return end(depth);
            if (mark == 3) {
                ++at;
                if (!words(depth)) return false;
                continue;
            }
            if (mark == 2) ++at;
            TextPiece p;
            p.depth = depth;
            uint64_t v = 0;
            if (!number(v, 0xFFFFFFFF)) return false;
            p.text = static_cast<uint32_t>(v);
            if (more() && units[at] & kMore) {
                const auto from = static_cast<uint32_t>(at);
                if (!number(p.key, ~uint64_t(0))) return false;
                keys.emplace_back(from, static_cast<uint32_t>(at));
            }
            out.push_back(p);
            for (;;) {
                if (!more()) return false;
                const uint16_t u = units[at];
                if (u == 0 || u == 1) return end(depth);
                if (u == 2 || u == 3) break;   // the next part
                if (u < 0x101 || u > 0x112) return false;
                ++at;
                if (u >= 0x10d) {
                    if (!text(static_cast<uint8_t>(depth + 1))) return false;
                } else if (u >= 0x107) {
                    if (!words(static_cast<uint8_t>(depth + 1))) return false;
                } else {
                    TextPiece n;
                    n.kind = TextPiece::Kind::Number;
                    n.depth = static_cast<uint8_t>(depth + 1);
                    if (!number(n.number, ~uint64_t(0))) return false;
                    out.push_back(n);
                }
            }
        }
    }
    bool end(uint8_t depth) {
        const uint16_t mark = units[at++];
        if (mark == 1) return depth > 0;   // more must follow
        closed = !more();
        return closed && depth == 0;
    }
};

void parse_text(Decoded& d) {
    TextReader r(d.raw, d.texts);
    if (!r.text(0) || d.texts.empty()) {
        d.texts.clear();
        d.error = d.raw.size() < 3 ? "truncated text link" : "this is not a text the game can read";
        return;
    }
    if (d.raw.size() % 2 == 0) d.refused = kTooLong;
    for (const auto& [from, to] : r.keys) d.secret.emplace_back(1 + 2 * from, 1 + 2 * to);
    for (const TextPiece& p : d.texts)
        if (p.kind == TextPiece::Kind::Text) {
            add(d, "Text number", p.text, true);
            if (!d.primary_id) d.primary_id = p.text, d.primary_label = "Text number";
        }
    d.ok = true;
}

constexpr const char* kSkillSlots[] = {"Heal", "Utility 1", "Utility 2", "Utility 3", "Elite"};

void parse_build(Decoded& d) {
    Reader r{d.raw};
    BuildLink b;
    b.profession = r.u8();
    for (BuildLink::Spec& s : b.specs) {
        s.id = r.u8();
        const uint8_t picks = r.u8();
        for (size_t i = 0; i < 3; ++i) s.picks[i] = picks >> (2 * i) & 3;
    }
    for (uint16_t& p : b.skills) p = r.u16();
    for (uint8_t& v : b.own) v = r.u8();
    if (!r.ok) { d.error = "truncated build template"; return; }
    // Links from before June 2023 end here.
    b.lists = r.left() > 0;
    if (b.lists) {
        const uint8_t weapons = r.u8();
        for (size_t i = 0; i < weapons && r.ok; ++i)
            if (const uint16_t w = r.u16(); r.ok) b.weapons.push_back(w);
        const uint8_t variants = r.u8();
        for (size_t i = 0; i < variants && r.ok; ++i)
            if (const uint32_t s = r.u32(); r.ok) b.variants.push_back(s);
        if (!r.ok) d.refused = kTooShort;
        else if (r.left()) d.refused = kTooLong;
        else if (weapons > BuildLink::kMostWeapons) d.refused = "It has more than 8 weapons.";
        else if (variants > BuildLink::kMostVariants) d.refused = "It has too many skills.";
    }
    if (!profession_name(b.profession)) d.refused = "It has no profession the game knows.";
    for (size_t water = 0; water < 2 && d.refused.empty(); ++water)
        for (size_t i = 0; i < 5; ++i)
            for (size_t k = i + 1; k < 5; ++k)
                if (b.skills[2 * i + water] && b.skills[2 * i + water] == b.skills[2 * k + water]) d.refused = "It has the same skill twice.";

    add(d, "Profession", b.profession);
    for (size_t i = 0; i < 3; ++i) {
        const std::string n = "Specialization " + std::to_string(i + 1);
        add(d, n, b.specs[i].id, b.specs[i].id != 0);
        for (size_t k = 0; k < 3; ++k) add(d, n + ", trait " + std::to_string(k + 1), b.specs[i].picks[k]);
    }
    for (size_t i = 0; i < b.skills.size(); ++i) add(d, std::string(kSkillSlots[i / 2]) + (i % 2 ? ", under water" : "") + " (palette)", b.skills[i]);
    if (b.profession == BuildLink::kRanger || b.profession == BuildLink::kRevenant)
        for (size_t i = 0; i < 4; ++i)
            add(d, (b.profession == BuildLink::kRanger ? "Pet " : "Legend ") + std::to_string(i % 2 + 1) + (i > 1 ? ", under water" : ""), b.companion(i));
    if (b.profession == BuildLink::kRevenant)
        for (size_t i = 0; i < 6; ++i)
            add(d, "Other legend's utility " + std::to_string(i % 3 + 1) + (i > 2 ? ", under water" : "") + " (palette)", b.inactive(i));
    for (uint16_t w : b.weapons) add(d, "Weapon", w);
    for (uint32_t s : b.variants) add(d, "Changed weapon skill", s, true);
    d.build = std::move(b);
    d.ok = true;
}

void parse_look(Decoded& d) {
    Reader r{d.raw};
    LookLink l;
    l.header = d.header;
    const auto kinds = look_slots(d.header);
    for (const LookSlot& k : kinds) {
        LookLink::Slot s;
        s.skin = r.u16();
        if (k.dyes)
            for (uint16_t& dye : s.dyes) dye = r.u16();
        l.slots.push_back(s);
        add(d, k.name, s.skin, s.skin != 0);
        if (k.dyes)
            for (uint16_t dye : s.dyes)
                if (dye != LookLink::kNoDye) add(d, std::string(k.name) + ", dye", dye);
    }
    l.shown = r.u16();
    if (!r.ok) {
        d.fields.clear();
        d.error = "truncated template";
        return;
    }
    add(d, "Shown (one bit for each slot)", l.shown);
    if (r.left()) d.refused = kTooLong;
    d.look = std::move(l);
    d.ok = true;
}

void add_u16(std::vector<uint8_t>& p, uint16_t v) {
    p.push_back(static_cast<uint8_t>(v));
    p.push_back(static_cast<uint8_t>(v >> 8));
}
void add_u32(std::vector<uint8_t>& p, uint32_t v) {
    for (int i = 0; i < 4; ++i) p.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

void add_number(std::vector<uint8_t>& p, uint64_t v, bool open) {
    std::vector<uint16_t> digits;
    do digits.push_back(static_cast<uint16_t>(kDigit + v % kBase));
    while (v /= kBase);
    // A key must start with the high bit: that is how it is told from what may follow a text.
    if (open && digits.size() == 1) digits.push_back(kDigit);
    for (size_t i = digits.size(); i-- > 0;) add_u16(p, static_cast<uint16_t>(digits[i] | (i ? kMore : 0)));
}

} // namespace

const char* header_name(uint8_t header) {
    static constexpr const char* kNames[] = {"Chat channel", "Coin", "Item", "NPC text", "Map point", "PvP game",
                                             "Skill", "Trait", "User", "Recipe", "Wardrobe skin", "Outfit",
                                             "WvW objective", "Build template", "Achievement", "Wardrobe template", "Travel template"};
    static_assert(std::size(kNames) == kHeaders);
    return header < kHeaders ? kNames[header] : "";
}

void BuildLink::set_inactive(size_t i, uint16_t palette) {
    own[4 + 2 * i] = static_cast<uint8_t>(palette);
    own[5 + 2 * i] = static_cast<uint8_t>(palette >> 8);
}

std::span<const LookSlot> look_slots(uint8_t header) {
    constexpr uint32_t kSkin = cmap::CONTENT_TYPE_SKIN, kMountSkin = cmap::CONTENT_TYPE_MOUNT_SKIN, kGlider = 23, kDoorway = 42;
    static constexpr LookSlot kWardrobe[] = {
        {"Aquabreather", kSkin, false}, {"Back item", kSkin, true}, {"Chest", kSkin, true}, {"Boots", kSkin, true},
        {"Gloves", kSkin, true}, {"Helm", kSkin, true}, {"Leggings", kSkin, true}, {"Shoulders", kSkin, true},
        {"Outfit", cmap::CONTENT_TYPE_OUTFIT, true}, {"Water weapon 1", kSkin, false}, {"Water weapon 2", kSkin, false},
        {"Weapon set 1, main hand", kSkin, false}, {"Weapon set 1, off hand", kSkin, false},
        {"Weapon set 2, main hand", kSkin, false}, {"Weapon set 2, off hand", kSkin, false}};
    static constexpr LookSlot kTravel[] = {
        {"Glider", kGlider, true}, {"Conjured doorway", kDoorway, true}, {"Jackal", kMountSkin, true}, {"Griffon", kMountSkin, true},
        {"Springer", kMountSkin, true}, {"Skimmer", kMountSkin, true}, {"Raptor", kMountSkin, true}, {"Roller beetle", kMountSkin, true},
        {"Warclaw", kMountSkin, true}, {"Skyscale", kMountSkin, true}, {"Skiff", kMountSkin, true}, {"Siege turtle", kMountSkin, true}};
    if (header == kWardrobeLink) return kWardrobe;
    if (header == kTravelLink) return kTravel;
    return {};
}

const char* item_text_name(ItemText text) {
    switch (text) {
    case ItemText::Name: return "the item's name";
    case ItemText::Description: return "the item's description";
    case ItemText::Suffix: return "the words the upgrade adds to the name";
    case ItemText::Upgrade1: return "the name of upgrade 1";
    case ItemText::Upgrade2: return "the name of upgrade 2";
    }
    return "";
}

std::vector<uint8_t> base64_decode(const std::string& in) {
    static const std::array<uint8_t, 256> rev = build_rev();
    std::vector<uint8_t> out;
    int bits = 0, acc = 0;
    for (unsigned char c : in) {
        if (c == '=') break;
        uint8_t v = rev[c];
        if (v == 0xFF) continue;  // skip whitespace/invalid
        acc = (acc << 6 | v) & 0xFFFFFF;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFF));
        }
    }
    return out;
}

Decoded decode(const std::string& text) {
    Decoded d;

    // Trim, then strip an optional "[&" prefix and "]" suffix.
    std::string s;
    for (char c : text)
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') s.push_back(c);
    if (!s.empty() && s.front() == '[') s.erase(s.begin());
    if (!s.empty() && s.front() == '&') s.erase(s.begin());
    if (!s.empty() && s.back() == ']') s.pop_back();
    if (s.empty()) { d.error = "empty input"; return d; }

    d.raw = base64_decode(s);
    if (d.raw.empty()) { d.error = "not valid base64"; return d; }

    d.header = d.raw[0];
    d.type = header_name(d.header);
    switch (d.header) {
    case kChannelLink: parse_channel(d); break;
    case kCoinLink: parse_coin(d); break;
    case kItemLink: parse_item(d); break;
    case kTextLink: parse_text(d); break;
    case kPointLink: parse_simple_id(d, "Point id"); break;
    case kPvpGameLink: parse_game(d); break;
    case kSkillLink: parse_simple_id(d, "Skill id"); break;
    case kTraitLink: parse_simple_id(d, "Trait id"); break;
    case kUserLink: parse_user(d); break;
    case kRecipeLink: parse_simple_id(d, "Recipe id"); break;
    case kSkinLink: parse_simple_id(d, "Skin id"); break;
    case kOutfitLink: parse_simple_id(d, "Outfit id"); break;
    case kObjectiveLink: parse_objective(d); break;
    case kBuildLink: parse_build(d); break;
    case kAchievementLink: parse_simple_id(d, "Achievement id"); break;
    case kWardrobeLink: case kTravelLink: parse_look(d); break;
    default: {
        char e[64];
        std::snprintf(e, sizeof(e), "unknown header byte 0x%02X", d.header);
        d.error = e;
        break;
    }
    }
    return d;
}

std::string wrap_link(std::span<const uint8_t> p) {
    static const char* kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out = "[&";
    for (size_t i = 0; i < p.size(); i += 3) {
        uint32_t n = static_cast<uint32_t>(p[i]) << 16;
        if (i + 1 < p.size()) n |= static_cast<uint32_t>(p[i + 1]) << 8;
        if (i + 2 < p.size()) n |= p[i + 2];
        out += kAlphabet[(n >> 18) & 63];
        out += kAlphabet[(n >> 12) & 63];
        out += i + 1 < p.size() ? kAlphabet[(n >> 6) & 63] : '=';
        out += i + 2 < p.size() ? kAlphabet[n & 63] : '=';
    }
    return out + "]";
}

std::vector<uint8_t> text_payload(uint32_t text, uint64_t key) {
    std::vector<uint8_t> p{kTextLink};
    add_number(p, text, false);
    if (key) add_number(p, key, true);
    add_u16(p, 0);
    return p;
}

std::string encode_id(uint8_t header, uint32_t id) {
    std::vector<uint8_t> p{header};
    switch (header) {
    case kItemLink: p.push_back(1); break;  // quantity
    case kTextLink: return wrap_link(text_payload(id));
    case kPointLink: case kSkillLink: case kTraitLink: case kRecipeLink: case kSkinLink: case kOutfitLink: case kAchievementLink: break;
    default: return {};
    }
    // Item: 3-byte id + a zero flag byte; the rest: a u32. Same bytes either way.
    add_u32(p, id);
    return wrap_link(p);
}

std::string encode_item(const ItemLink& item) {
    for (uint32_t id : {item.item, item.skin, item.upgrade1, item.upgrade2})
        if (id > 0xFFFFFF) return {};
    const uint32_t flags = (item.skin ? 0x80u : 0u) | (item.upgrade1 ? 0x40u : 0u) | (item.upgrade2 ? 0x20u : 0u);
    std::vector<uint8_t> p{kItemLink, item.quantity};
    add_u32(p, item.item | flags << 24);
    for (uint32_t id : {item.skin, item.upgrade1, item.upgrade2})
        if (id) add_u32(p, id);
    return wrap_link(p);
}

std::optional<ItemLink> item_of(const Decoded& d) {
    if (!d.ok || d.header != kItemLink) return std::nullopt;
    ItemLink out;
    for (const Field& f : d.fields) {
        const auto v = static_cast<uint32_t>(f.value);
        if (f.label == "Quantity") out.quantity = static_cast<uint8_t>(v);
        else if (f.label == "Item id") out.item = v;
        else if (f.label == "Skin id") out.skin = v;
        else if (f.label == "Upgrade 1 id") out.upgrade1 = v;
        else if (f.label == "Upgrade 2 id") out.upgrade2 = v;
    }
    return out;
}

std::string encode_coin(uint32_t copper) {
    std::vector<uint8_t> p{kCoinLink};
    add_u32(p, copper);
    return wrap_link(p);
}

std::string encode_objective(uint32_t objective, uint32_t map) {
    std::vector<uint8_t> p{kObjectiveLink};
    add_u32(p, objective);
    add_u32(p, map);
    return wrap_link(p);
}

std::string encode_channel(uint8_t channel) {
    return channel_name(channel) ? wrap_link(std::array<uint8_t, 2>{kChannelLink, channel}) : std::string();
}

std::string encode_build(const BuildLink& b) {
    if (b.weapons.size() > BuildLink::kMostWeapons || b.variants.size() > BuildLink::kMostVariants) return {};
    std::vector<uint8_t> p{kBuildLink, b.profession};
    for (const BuildLink::Spec& s : b.specs) {
        p.push_back(s.id);
        p.push_back(static_cast<uint8_t>((s.picks[0] & 3) | (s.picks[1] & 3) << 2 | (s.picks[2] & 3) << 4));
    }
    for (uint16_t s : b.skills) add_u16(p, s);
    p.insert(p.end(), b.own.begin(), b.own.end());
    if (!b.lists && b.weapons.empty() && b.variants.empty()) return wrap_link(p);
    p.push_back(static_cast<uint8_t>(b.weapons.size()));
    for (uint16_t w : b.weapons) add_u16(p, w);
    p.push_back(static_cast<uint8_t>(b.variants.size()));
    for (uint32_t s : b.variants) add_u32(p, s);
    return wrap_link(p);
}

std::string encode_look(const LookLink& l) {
    const auto kinds = look_slots(l.header);
    if (kinds.empty() || l.slots.size() != kinds.size()) return {};
    std::vector<uint8_t> p{l.header};
    for (size_t i = 0; i < kinds.size(); ++i) {
        add_u16(p, l.slots[i].skin);
        if (kinds[i].dyes)
            for (uint16_t dye : l.slots[i].dyes) add_u16(p, dye);
    }
    add_u16(p, l.shown);
    return wrap_link(p);
}

std::string without_keys(const Decoded& d) {
    if (!d.ok) return {};
    std::vector<uint8_t> p = d.raw;
    for (size_t i = d.secret.size(); i-- > 0;) p.erase(p.begin() + d.secret[i].first, p.begin() + d.secret[i].second);
    if (d.header == kItemLink) p[5] &= 0xE0;
    return wrap_link(p);
}

const char* profession_name(uint8_t code) {
    static constexpr const char* kNames[] = {"Guardian", "Warrior", "Engineer", "Ranger", "Thief", "Elementalist", "Mesmer", "Necromancer", "Revenant"};
    return code >= 1 && code <= std::size(kNames) ? kNames[code - 1] : nullptr;
}

namespace {
constexpr uint16_t kWeaponTypes[] = {5, 35, 47, 49, 50, 51, 53, 54, 85, 86, 87, 89, 90, 102, 103, 107, 265};
constexpr const char* kWeaponNames[] = {"Axe", "Longbow", "Dagger", "Focus", "Greatsword", "Hammer", "Mace", "Pistol", "Rifle",
                                        "Scepter", "Shield", "Staff", "Sword", "Torch", "Warhorn", "Shortbow", "Spear"};
static_assert(std::size(kWeaponTypes) == std::size(kWeaponNames));
} // namespace

std::span<const uint16_t> weapon_types() { return kWeaponTypes; }
const char* weapon_name(uint16_t type) {
    const auto at = std::ranges::find(kWeaponTypes, type);
    return at == std::end(kWeaponTypes) ? nullptr : kWeaponNames[at - std::begin(kWeaponTypes)];
}

const char* channel_name(uint8_t channel) {
    switch (channel) {
    case 0x11: return "Guild";
    case 0x12: return "Guild 1";
    case 0x13: return "Guild 2";
    case 0x14: return "Guild 3";
    case 0x15: return "Guild 4";
    case 0x16: return "Guild 5";
    case 0x17: return "Guild 6";
    case 0x23: return "Say";
    case 0x24: return "Map";
    case 0x25: return "Party";
    case 0x26: return "Squad";
    case 0x28: return "Team";
    case 0x2a: return "Whisper";
    default: return nullptr;
    }
}

std::string coin_words(uint32_t copper) {
    std::string out;
    const auto part = [&](uint32_t n, const char* what) {
        if (n) out += (out.empty() ? "" : " ") + std::to_string(n) + " " + what;
    };
    part(copper / 10000, "gold");
    part(copper / 100 % 100, "silver");
    part(copper % 100, "copper");
    return out.empty() ? "0 copper" : out;
}

std::string guid_text(const std::array<uint8_t, 16>& g) {
    char s[40];
    std::snprintf(s, sizeof s, "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X", g[3], g[2], g[1], g[0], g[5], g[4], g[7],
                  g[6], g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
    return s;
}

bool no_longer_shown(uint8_t header) {
    return header == kCoinLink || header == kTextLink || header == kUserLink || header == kAchievementLink;
}

std::string to_report(const Decoded& d) {
    std::ostringstream os;
    if (!d.ok && d.error.empty() && d.type.empty()) { os << "(nothing decoded)\r\n"; return os.str(); }
    os << "Type: " << (d.type.empty() ? "?" : d.type) << "  (header 0x";
    char hb[4]; std::snprintf(hb, sizeof(hb), "%02X", d.header); os << hb << ")\r\n";
    if (!d.error.empty()) os << "Error: " << d.error << "\r\n";
    if (!d.refused.empty()) os << "The game does not take this link: " << d.refused << "\r\n";
    for (const auto& f : d.fields) os << "  " << f.label << " = " << f.value << (f.is_id ? "   [id]" : "") << "\r\n";
    if (d.user) os << "  GUID " << guid_text(d.user->guid) << "\r\n";
    if (d.header == kPvpGameLink && d.ok) os << "  Game " << guid_text(d.game) << "\r\n";
    if (d.has_keys()) os << "  It has a key for a locked text.\r\n";
    // Raw bytes as hex. In a text that did not read, a key could stand anywhere.
    if (d.header == kTextLink && !d.ok) return os.str();
    os << "Raw (" << d.raw.size() << " bytes): ";
    for (size_t i = 0; i < d.raw.size(); ++i) {
        const bool secret = std::ranges::any_of(d.secret, [&](const auto& s) { return i >= s.first && i < s.second; });
        char hx[4]; std::snprintf(hx, sizeof(hx), "%02X", d.raw[i]); os << (secret ? "**" : hx);
        if (i + 1 < d.raw.size()) os << ' ';
    }
    os << "\r\n";
    return os.str();
}

} // namespace castlemist::chat
