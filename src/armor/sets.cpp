#include "castlemist/armor/sets.h"

#include "castlemist/format/content_text_names.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <map>
#include <numeric>
#include <set>

namespace castlemist::armor {
namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::vector<std::string> words(std::string_view s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && s[i] == ' ') ++i;
        size_t j = i;
        while (j < s.size() && s[j] != ' ') ++j;
        if (j > i) out.emplace_back(s.substr(i, j - i));
        i = j;
    }
    return out;
}

/// A name without a trailing " (...)" note.
std::string_view without_note(std::string_view name) {
    while (!name.empty() && name.back() == ' ') name.remove_suffix(1);
    if (!name.empty() && name.back() == ')') {
        const size_t open = name.rfind(" (");
        if (open != std::string_view::npos && open > 0) name = name.substr(0, open);
    }
    return name;
}

bool is_weight_word(const std::string& w) {
    const std::string l = lower(w);
    return l == "light" || l == "medium" || l == "heavy";
}

constexpr uint32_t kLandMask = (1u << Helm) | (1u << Shoulders) | (1u << Coat) | (1u << Gloves) | (1u << Leggings) |
                               (1u << Boots);

char weight_letter(uint8_t w) {
    static const char k[] = {'c', 'l', 'm', 'h'};
    return w < 4 ? k[w] : 'x';
}

std::string guid_hex(const std::array<uint8_t, 16>& g) {
    std::string out;
    char b[3];
    for (uint8_t v : g) {
        std::snprintf(b, sizeof b, "%02x", v);
        out += b;
    }
    return out;
}

std::string slug(std::string_view s) {
    std::string out;
    for (char c : s) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (std::isalnum(u)) out.push_back(static_cast<char>(std::tolower(u)));
        else if (!out.empty() && out.back() != '-') out.push_back('-');
    }
    while (!out.empty() && out.back() == '-') out.pop_back();
    return out;
}

/// One skin while grouping.
struct Sk {
    const cmap::ArmorSkinFacts* f = nullptr;
    std::string name, stem, stem_key;  // stem_key: the stem in lower case, "" = no usable name
    std::string code, cstem;           // cstem "" = no internal group
    int cluster = -1;
};

Piece piece_of(const Sk& s) {
    Piece p;
    p.skin_id = s.f->skin_id;
    p.name = s.name;
    p.code = s.code;
    p.token = s.f->token;
    p.default_dyes = s.f->default_dyes;
    p.sibling = s.f->sibling;
    p.races = s.f->races;
    return p;
}

/// Builds a set from its skins: slots, primaries, names and the Name / Internal flags.
ArmorSet make_set(const std::vector<const Sk*>& members, uint8_t weight) {
    ArmorSet set;
    set.weight = weight;
    uint32_t mask = 0;
    for (const Sk* s : members) mask |= 1u << s->f->slot;

    // The name stems and internal codes in the set, each with the slots it covers.
    struct Cover {
        std::string shown;
        uint32_t slots = 0;
        size_t count = 0;
    };
    std::map<std::string, Cover> names, codes;
    for (const Sk* s : members) {
        if (!s->stem_key.empty()) {
            Cover& c = names[s->stem_key];
            if (c.shown.empty()) c.shown = s->stem;
            c.slots |= 1u << s->f->slot;
            ++c.count;
        }
        if (!s->cstem.empty()) {
            Cover& c = codes[s->cstem];
            c.shown = s->cstem;
            c.slots |= 1u << s->f->slot;
            ++c.count;
        }
    }
    auto best = [](const std::map<std::string, Cover>& m) -> const std::pair<const std::string, Cover>* {
        const std::pair<const std::string, Cover>* b = nullptr;
        for (const auto& e : m) {
            const int a = __builtin_popcount(e.second.slots), o = b ? __builtin_popcount(b->second.slots) : -1;
            if (!b || a > o || (a == o && e.second.count > b->second.count)) b = &e;
        }
        return b;
    };
    std::string shown_key;
    if (const auto* n = best(names)) {
        set.display_name = n->second.shown;
        shown_key = n->first;
        for (const auto& e : names)
            if (e.first != n->first) set.other_names.push_back(e.second.shown);
    }
    if (const auto* c = best(codes)) set.code = c->first;
    // The land slots decide, when the set has any: an aquatic helm with another name
    // ("Black Earth Aquabreather" on Heavy Plate) does not take the badge away.
    const uint32_t whole = (mask & kLandMask) ? (mask & kLandMask) : mask;
    for (const auto& e : names)
        if ((e.second.slots & whole) == whole) set.found_by |= FoundName;
    for (const auto& e : codes)
        if ((e.second.slots & whole) == whole) set.found_by |= FoundInternalName;

    auto rank = [&](const Sk* s) {  // lower is better
        return std::make_tuple(!(s->stem_key == shown_key && !shown_key.empty()), s->name.empty(), s->f->token == 0,
                               s->name.size(), s->f->skin_id);
    };
    auto add_slot = [&](uint8_t slot) {
        std::vector<const Sk*> in;
        for (const Sk* s : members)
            if (s->f->slot == slot) in.push_back(s);
        if (in.empty()) return;
        std::sort(in.begin(), in.end(), [&](const Sk* a, const Sk* b) { return rank(a) < rank(b); });
        SetSlot out;
        out.slot = slot;
        out.primary = piece_of(*in.front());
        for (size_t i = 1; i < in.size(); ++i) out.alternates.push_back(piece_of(*in[i]));
        set.slots.push_back(std::move(out));
    };
    for (uint8_t slot : kLandSlots) add_slot(slot);
    add_slot(HelmAquatic);

    // The names with three land pieces or more, when the set has several of them.
    std::vector<std::string> variant_keys;
    for (const auto& e : names)
        if (__builtin_popcount(e.second.slots & kLandMask) >= 3) variant_keys.push_back(e.first);
    if (variant_keys.size() >= 2) {
        std::stable_sort(variant_keys.begin(), variant_keys.end(),
                         [&](const std::string& a, const std::string& b) { return (a == shown_key) > (b == shown_key); });
        for (const std::string& key : variant_keys) {
            Variant v;
            v.name = names[key].shown;
            uint8_t common = 0xFF, any = 0;
            for (const SetSlot& sl : set.slots) {
                const Sk* pick = nullptr;
                for (const Sk* s : members)
                    if (s->f->slot == sl.slot && s->stem_key == key && (!pick || rank(s) < rank(pick))) pick = s;
                v.skins.push_back(pick ? pick->f->skin_id : 0);
                if (pick && pick->f->races) common &= pick->f->races, any = 1;
            }
            v.races = any ? common : 0;
            set.variants.push_back(std::move(v));
        }
        // A slot a name does not reach takes the piece marked for the name's race, when no
        // other name has it.
        for (Variant& v : set.variants) {
            if (!v.races) continue;
            for (size_t si = 0; si < set.slots.size(); ++si) {
                if (v.skins[si]) continue;
                const Sk* pick = nullptr;
                for (const Sk* s : members) {
                    if (s->f->slot != set.slots[si].slot || !(s->f->races & v.races)) continue;
                    bool taken = false;
                    for (const Variant& o : set.variants) taken = taken || o.skins[si] == s->f->skin_id;
                    if (!taken && (!pick || rank(s) < rank(pick))) pick = s;
                }
                if (pick) v.skins[si] = pick->f->skin_id;
            }
        }
    }
    return set;
}

uint32_t land_mask(const ArmorSet& s) {
    uint32_t m = 0;
    for (const SetSlot& sl : s.slots) m |= 1u << sl.slot;
    return m & kLandMask;
}

}  // namespace

const char* slot_name(uint8_t slot) {
    static const char* const k[] = {"Coat", "Leggings", "Gloves", "Helm", "HelmAquatic", "Boots", "Shoulders"};
    return slot < kSlotCount ? k[slot] : "";
}

const char* weight_name(uint8_t weight) {
    static const char* const k[] = {"Clothing", "Light", "Medium", "Heavy"};
    return weight < 4 ? k[weight] : "";
}

uint8_t weight_from_name(std::string_view name) {
    const std::string l = lower(name);
    for (uint8_t w = 0; w < 4; ++w)
        if (l == lower(weight_name(w))) return w;
    return 0xFF;
}

std::string token_code(uint64_t token) {
    token &= 0x0FFFFFFFFFFFFFFFull;
    std::string out;
    while (token != 0) {
        const unsigned g = static_cast<unsigned>(token & 0x1F);
        if (g > 26) return {};
        out.push_back(g == 0 ? ' ' : static_cast<char>('a' + g - 1));
        token >>= 5;
    }
    return out;
}

CodeParts split_code(const std::string& code) {
    CodeParts p;
    if (code.size() < 3 || code[code.size() - 2] != 'i') return p;
    const char letter = code.back();
    if (std::string_view("bcghls").find(letter) == std::string_view::npos) return p;
    p.stem = code.substr(0, code.size() - 2);
    p.slot_letter = letter;
    p.ok = true;
    return p;
}

std::vector<std::string> found_names(uint32_t found_by) {
    std::vector<std::string> out;
    if (found_by & FoundName) out.push_back("Name");
    if (found_by & FoundInternalName) out.push_back("Internal");
    if (found_by & FoundBox) out.push_back("Box");
    if (found_by & FoundUnlockList) out.push_back("List");
    if (found_by & FoundAchievement) out.push_back("Achievement");
    return out;
}

Inputs inputs_from_content_map(std::unordered_map<uint32_t, std::string> names) {
    Inputs in;
    in.names = std::move(names);
    cmap::text_names()->each([&](uint32_t type, uint32_t id, const std::string& name) {
        if (type == cmap::CONTENT_TYPE_SKIN) in.names.try_emplace(id, name);
    });
    in.skins = cmap::armor_skins();
    in.lists = cmap::skin_lists();
    in.achievements = cmap::achievement_skins();
    in.outfit_skins = cmap::outfit_skins();
    // Boxes: the items that grant an armor skin through an item inside them.
    std::set<uint32_t> items;
    for (const cmap::ArmorSkinFacts& s : in.skins)
        for (const cmap::ContentRef& r : cmap::granted_by(cmap::CONTENT_TYPE_SKIN, s.skin_id)) items.insert(r.id);
    for (uint32_t item : items) {
        Box box{item, {}};
        for (const cmap::ContentLink& l : cmap::item_links(item))
            if (l.via_item && l.type == cmap::CONTENT_TYPE_SKIN && cmap::armor_skin(l.id) &&
                std::find(box.skins.begin(), box.skins.end(), l.id) == box.skins.end())
                box.skins.push_back(l.id);
        if (!box.skins.empty()) in.boxes.push_back(std::move(box));
    }
    return in;
}

std::unordered_map<uint32_t, std::string> read_skin_names(const std::filesystem::path& tsv) {
    std::unordered_map<uint32_t, std::string> out;
    std::ifstream f(tsv, std::ios::binary);
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t a = line.find('\t');
        if (a == std::string::npos) continue;
        const size_t b = line.find('\t', a + 1);
        if (b == std::string::npos || b + 1 >= line.size()) continue;
        char* end = nullptr;
        if (std::strtoul(line.c_str(), &end, 10) != cmap::CONTENT_TYPE_SKIN || end != line.c_str() + a) continue;
        const unsigned long id = std::strtoul(line.c_str() + a + 1, &end, 10);
        if (end != line.c_str() + b || id == 0) continue;
        out[static_cast<uint32_t>(id)] = line.substr(b + 1);
    }
    return out;
}

std::string name_stem(std::string_view name, const std::vector<std::string>& slot_words) {
    std::vector<std::string> w = words(without_note(name));
    auto is_slot_word = [&](const std::string& word) {
        return std::find(slot_words.begin(), slot_words.end(), lower(word)) != slot_words.end();
    };
    if (w.size() >= 3 && lower(w[1]) == "of" && is_slot_word(w[0])) {  // "Mantle of [the] Koda"
        w.erase(w.begin(), w.begin() + 2);
        if (w.size() >= 2 && lower(w[0]) == "the") w.erase(w.begin());
    } else if (w.size() >= 2 && is_slot_word(w.back())) {
        w.pop_back();
    }
    std::string out;
    for (const std::string& word : w) {
        if (is_weight_word(word) && w.size() > 1) continue;
        if (!out.empty()) out += ' ';
        out += word;
    }
    return out;
}

std::array<std::vector<std::string>, kSlotCount> learn_slot_words(const Inputs& in) {
    // "X of Y" names carry the slot word first: they teach X and never Y ("Body of Koda",
    // "Head of Koda" must not make "koda" a slot word and leave "Body of").
    auto x_of_y = [](const std::vector<std::string>& w) { return w.size() >= 3 && lower(w[1]) == "of"; };
    // A name that ends in a usual slot word ("Order of Whispers Hood") is not one of them.
    std::array<std::map<std::string, int>, kSlotCount> seen;
    std::array<std::vector<std::pair<std::string, std::string>>, kSlotCount> of_names;  // {X, last word}
    for (const cmap::ArmorSkinFacts& s : in.skins) {
        if (s.slot >= kSlotCount) continue;
        auto n = in.names.find(s.skin_id);
        if (n == in.names.end()) continue;
        const std::vector<std::string> w = words(without_note(n->second));
        if (x_of_y(w)) of_names[s.slot].push_back({lower(w.front()), lower(w.back())});
        else if (w.size() >= 2) ++seen[s.slot][lower(w.back())];
    }
    std::array<std::vector<std::string>, kSlotCount> out;
    for (size_t slot = 0; slot < kSlotCount; ++slot) {
        for (const auto& [word, count] : seen[slot])
            if (count >= 2) out[slot].push_back(word);
        const size_t usual = out[slot].size();
        for (const auto& [first, last] : of_names[slot]) {
            const auto begin = out[slot].begin();
            if (std::find(begin, begin + usual, last) != begin + usual) continue;
            if (std::find(out[slot].begin(), out[slot].end(), first) == out[slot].end()) out[slot].push_back(first);
        }
    }
    return out;
}

const SetSlot* ArmorSet::slot(uint8_t slot) const {
    for (const SetSlot& s : slots)
        if (s.slot == slot) return &s;
    return nullptr;
}

const Variant* ArmorSet::variant(std::string_view name) const {
    const std::string want = lower(name);
    for (const Variant& v : variants)
        if (lower(v.name) == want) return &v;
    return nullptr;
}

const Variant* ArmorSet::variant_for_race(std::string_view race) const {
    const uint8_t bit = race_bit(race);
    if (!bit) return nullptr;
    for (const Variant& v : variants)
        if (v.races & bit) return &v;
    return nullptr;
}

uint8_t race_bit(std::string_view race) {
    const std::string l = lower(race);
    if (l.starts_with("asura")) return cmap::kRaceAsura;
    if (l.starts_with("charr")) return cmap::kRaceCharr;
    if (l.starts_with("human")) return cmap::kRaceHuman;
    if (l.starts_with("norn")) return cmap::kRaceNorn;
    if (l.starts_with("sylvari")) return cmap::kRaceSylvari;
    return 0;
}

std::vector<std::string> race_bit_names(uint8_t bits) {
    std::vector<std::string> out;
    if (bits & cmap::kRaceAsura) out.push_back("Asura");
    if (bits & cmap::kRaceCharr) out.push_back("Charr");
    if (bits & cmap::kRaceHuman) out.push_back("Human");
    if (bits & cmap::kRaceNorn) out.push_back("Norn");
    if (bits & cmap::kRaceSylvari) out.push_back("Sylvari");
    return out;
}

int ArmorSet::land_pieces() const {
    int n = 0;
    for (const SetSlot& s : slots) n += s.slot != HelmAquatic;
    return n;
}

const std::string& ArmorSet::label() const { return !display_name.empty() ? display_name : !code.empty() ? code : key; }

const ArmorSet* Catalogue::find(std::string_view key) const {
    for (const ArmorSet& s : sets)
        if (s.key == key) return &s;
    return nullptr;
}

const ArmorSet* Catalogue::find_named(std::string_view name, uint8_t weight) const {
    const std::string want = lower(name);
    const ArmorSet* best = nullptr;
    auto better = [&](const ArmorSet& s, bool exact) {  // exact display name first, then fuller, then heavier
        if (!best) return true;
        const bool best_exact = lower(best->display_name) == want || best->code == want;
        if (exact != best_exact) return exact;
        if (s.land_pieces() != best->land_pieces()) return s.land_pieces() > best->land_pieces();
        return s.weight > best->weight;
    };
    for (const ArmorSet& s : sets) {
        if (weight != 0xFF && s.weight != weight) continue;
        const bool exact = lower(s.display_name) == want || s.code == want;
        bool match = exact;
        for (const std::string& o : s.other_names) match = match || lower(o) == want;
        if (match && better(s, exact)) best = &s;
    }
    return best;
}

Catalogue group(const Inputs& in) {
    Catalogue cat;
    cat.skins = in.skins.size();
    const auto slot_words = learn_slot_words(in);
    std::vector<uint32_t> outfits = in.outfit_skins;
    std::sort(outfits.begin(), outfits.end());

    std::vector<Sk> sk;
    sk.reserve(in.skins.size());
    for (const cmap::ArmorSkinFacts& f : in.skins) {
        if (std::binary_search(outfits.begin(), outfits.end(), f.skin_id)) {
            ++cat.outfit_skins;  // an outfit's own piece, not wardrobe armor
            continue;
        }
        if (f.slot >= kSlotCount || f.weight > Heavy) {
            ++cat.ungrouped;
            continue;
        }
        Sk s;
        s.f = &f;
        if (auto n = in.names.find(f.skin_id); n != in.names.end()) {
            s.name = n->second;
            s.stem = name_stem(s.name, slot_words[f.slot]);
            s.stem_key = lower(s.stem);
        }
        if (f.token) {
            s.code = token_code(f.token);
            const CodeParts parts = split_code(s.code);
            // A code that does not end in i + slot letter still groups its own reskins.
            s.cstem = parts.ok ? parts.stem : s.code.empty() ? std::string() : s.code + "#";
        }
        sk.push_back(std::move(s));
    }

    // Clusters: one per internal code and weight, then joined by name. Union-find, with the
    // slots each cluster holds.
    std::vector<int> parent;
    std::vector<uint32_t> slots;
    auto root = [&](int c) {
        while (parent[c] != c) c = parent[c] = parent[parent[c]];
        return c;
    };
    auto new_cluster = [&] {
        parent.push_back(static_cast<int>(parent.size()));
        slots.push_back(0);
        return static_cast<int>(parent.size() - 1);
    };
    std::map<std::pair<std::string, uint8_t>, int> by_code;
    for (Sk& s : sk) {
        if (s.cstem.empty()) continue;
        auto [it, fresh] = by_code.try_emplace({s.cstem, s.f->weight}, 0);
        if (fresh) it->second = new_cluster();
        s.cluster = it->second;
        slots[s.cluster] |= 1u << s.f->slot;
    }
    // Rare slot words ("Illustrious Grips") are not learned, so those names keep all their
    // words. Inside one internal code the set's names are known: a piece named "<a name>
    // <one or two words>" ("Seaside Scholar's Tank Top", "Magus Shroud") or "<one word> of
    // [the] <a name>" takes that name too. Every name on three slots or more counts (a shared
    // cultural code has one per race), and the name on the most slots when it has two; the
    // longest name is tried first ("Glorious Hero's" before "Glorious").
    {
        std::map<int, std::vector<Sk*>> by_cluster;
        for (Sk& s : sk)
            if (s.cluster >= 0 && !s.stem_key.empty()) by_cluster[s.cluster].push_back(&s);
        for (auto& [c, members] : by_cluster) {
            std::map<std::string, std::pair<uint32_t, const Sk*>> stems;  // stem -> {slots, a skin with it}
            for (const Sk* s : members) {
                auto& e = stems[s->stem_key];
                e.first |= 1u << s->f->slot;
                e.second = s;
            }
            const Sk* top = nullptr;
            int top_slots = 1;  // a name on two slots or more
            for (const auto& [stem, e] : stems)
                if (__builtin_popcount(e.first) > top_slots) top_slots = __builtin_popcount(e.first), top = e.second;
            if (!top) continue;
            struct Known {
                const Sk* skin;
                std::vector<std::string> want;
            };
            std::vector<Known> known;
            for (const auto& [stem, e] : stems)
                if (e.second == top || __builtin_popcount(e.first) >= 3) known.push_back({e.second, words(stem)});
            std::stable_sort(known.begin(), known.end(),
                             [](const Known& a, const Known& b) { return a.want.size() > b.want.size(); });
            auto is_known = [&](const std::string& stem) {
                for (const Known& k : known)
                    if (k.skin->stem_key == stem) return true;
                return false;
            };
            for (Sk* s : members) {
                if (is_known(s->stem_key)) continue;
                const std::vector<std::string> w = words(lower(without_note(s->name)));
                for (const Known& k : known) {
                    const std::vector<std::string>& want = k.want;
                    bool same = false;
                    if (w.size() == want.size() + 1 || w.size() == want.size() + 2)
                        same = std::equal(want.begin(), want.end(), w.begin());
                    for (size_t skip : {size_t{2}, size_t{3}})  // "<word> of <name>", "<word> of the <name>"
                        if (!same && w.size() == want.size() + skip && w[1] == "of" && (skip == 2 || w[2] == "the"))
                            same = std::equal(want.begin(), want.end(), w.begin() + skip);
                    if (!same) continue;
                    s->stem = k.skin->stem;
                    s->stem_key = k.skin->stem_key;
                    break;
                }
            }
        }
    }
    // A name stem that spans several internal codes joins them: the pieces of a slot both
    // fill become alternates. Two full sets with one name stay two sets ("Scale" is both
    // scale.h and scalemed.h).
    std::map<std::pair<std::string, uint8_t>, std::vector<Sk*>> by_name;
    for (Sk& s : sk)
        if (!s.stem_key.empty()) by_name[{s.stem_key, s.f->weight}].push_back(&s);
    for (auto& [name, members] : by_name) {
        std::map<int, int> count;  // cluster root -> this name's skins in it
        for (const Sk* s : members)
            if (s->cluster >= 0) ++count[root(s->cluster)];
        std::vector<std::pair<int, int>> order(count.begin(), count.end());
        std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        int base = order.empty() ? -1 : order.front().first;
        for (size_t i = 1; i < order.size(); ++i) {
            const int other = root(order[i].first);
            base = root(base);
            const bool both_full = (slots[base] & kLandMask) == kLandMask && (slots[other] & kLandMask) == kLandMask;
            if (other == base || both_full) continue;
            parent[other] = base;
            slots[base] |= slots[other];
        }
        // Named skins with no token go with their name: into its cluster, or one of their own.
        for (Sk* s : members) {
            if (s->cluster >= 0) continue;
            if (base < 0) base = new_cluster();
            s->cluster = root(base);
            slots[s->cluster] |= 1u << s->f->slot;
        }
    }
    for (Sk& s : sk)
        if (s.cluster < 0) s.cluster = new_cluster();  // no token, no name: a piece on its own

    std::map<int, std::vector<const Sk*>> members_of;
    for (const Sk& s : sk) members_of[root(s.cluster)].push_back(&s);

    std::unordered_map<uint32_t, const Sk*> sk_by_id;
    for (const Sk& s : sk) sk_by_id[s.f->skin_id] = &s;
    std::unordered_map<uint32_t, size_t> set_of;  // skin id -> its set
    std::set<std::string> keys;
    auto unique_key = [&](std::string key, uint32_t first_skin) {
        if (!keys.insert(key).second) {
            key += "~" + std::to_string(first_skin);
            keys.insert(key);
        }
        return key;
    };
    for (auto& [c, members] : members_of) {
        const uint8_t weight = members.front()->f->weight;
        ArmorSet set = make_set(members, weight);
        const std::string code = set.code;  // the code that covers the most slots names it
        uint32_t first = members.front()->f->skin_id;
        for (const Sk* s : members) first = std::min(first, s->f->skin_id);
        std::string key;
        if (!code.empty()) key = code + "." + weight_letter(weight);
        else if (!set.display_name.empty()) key = "n." + slug(set.display_name) + "." + weight_letter(weight);
        else key = "skin" + std::to_string(first);
        set.key = unique_key(std::move(key), first);
        for (const Sk* s : members) set_of[s->f->skin_id] = cat.sets.size();
        cat.sets.push_back(std::move(set));
    }
    const size_t base_sets = cat.sets.size();

    // The game's own groupings. One that covers a set gives it a badge; one that mixes
    // pieces of several sets is a set of its own.
    struct Extra {
        std::vector<uint32_t> skins;  // sorted
        uint8_t weight;
        uint32_t found = 0;
        std::vector<uint32_t> boxes, achievements;
        std::vector<std::string> lists;
        std::string key;
    };
    std::vector<Extra> extras;
    // A box or list that holds exactly one set per weight: those sets, for "Same box".
    std::vector<std::vector<size_t>> one_per_weight;
    auto note = [](auto& list, const auto& value) {
        if (std::find(list.begin(), list.end(), value) == list.end()) list.push_back(value);
    };
    auto evidence = [&](const std::vector<uint32_t>& skins, Found how, uint32_t id, const std::string& guid) {
        std::array<std::vector<uint32_t>, 4> by_weight;
        for (uint32_t id_ : skins)
            if (auto it = sk_by_id.find(id_); it != sk_by_id.end()) by_weight[it->second->f->weight].push_back(id_);
        std::vector<size_t> whole;  // the one set each weight's part is
        bool one_each = how != FoundAchievement;
        for (uint8_t w = 0; w < 4; ++w) {
            std::vector<uint32_t>& part = by_weight[w];
            std::sort(part.begin(), part.end());
            part.erase(std::unique(part.begin(), part.end()), part.end());
            if (part.empty()) continue;
            uint32_t mask = 0;
            std::map<size_t, uint32_t> in_set;  // set -> the land slots of the part's skins in it
            for (uint32_t s : part) {
                const uint32_t bit = (1u << sk_by_id[s]->f->slot) & kLandMask;
                mask |= bit;
                in_set[set_of[s]] |= bit;
            }
            if (__builtin_popcount(mask) < 3) {
                one_each = false;
                continue;
            }
            auto apply = [&](uint32_t& found, std::vector<uint32_t>& boxes, std::vector<std::string>& lists,
                             std::vector<uint32_t>& achievements) {
                found |= how;
                if (how == FoundBox) note(boxes, id);
                else if (how == FoundUnlockList) note(lists, guid);
                else note(achievements, id);
            };
            // Covers a set: it holds a piece for every land slot the set has (three or more).
            bool covered = false;
            for (const auto& [set, set_mask] : in_set) {
                ArmorSet& s = cat.sets[set];
                const uint32_t want = land_mask(s);
                if ((want & ~set_mask) || __builtin_popcount(want) < 3) continue;
                apply(s.found_by, s.boxes, s.lists, s.achievements);
                covered = true;
                if (in_set.size() == 1) whole.push_back(set);
            }
            if (!covered || in_set.size() != 1) one_each = false;
            if (covered || in_set.size() < 2) continue;  // some of one set's pieces: says nothing new
            // A mix of several sets' pieces is a set of its own only when it is a whole
            // outfit: six skins, one for each land slot. (Item 82450 holds four slots with
            // up to four skins each: a choice of pieces, not a set.)
            size_t land = 0;
            for (uint32_t s : part) land += ((1u << sk_by_id[s]->f->slot) & kLandMask) != 0;
            if (mask != kLandMask || land != 6) continue;
            auto ex = std::find_if(extras.begin(), extras.end(),
                                   [&](const Extra& e) { return e.weight == w && e.skins == part; });
            if (ex == extras.end()) {
                Extra e;
                e.skins = part;
                e.weight = w;
                e.key = (how == FoundBox ? "box" + std::to_string(id)
                         : how == FoundUnlockList ? "list" + guid.substr(0, 8)
                                                  : "ach" + std::to_string(id)) +
                        "." + weight_letter(w);
                extras.push_back(std::move(e));
                ex = extras.end() - 1;
            }
            apply(ex->found, ex->boxes, ex->lists, ex->achievements);
        }
        if (one_each && whole.size() >= 2) one_per_weight.push_back(std::move(whole));
    };
    for (const Box& b : in.boxes) evidence(b.skins, FoundBox, b.item, {});
    for (const cmap::SkinList& l : in.lists) evidence(l.skins, FoundUnlockList, 0, guid_hex(l.guid));
    for (const cmap::AchievementSkins& a : in.achievements) evidence(a.skins, FoundAchievement, a.achievement, {});
    for (Extra& e : extras) {
        std::vector<const Sk*> members;
        for (uint32_t s : e.skins) members.push_back(sk_by_id[s]);
        ArmorSet set = make_set(members, e.weight);
        set.found_by |= e.found;
        set.boxes = std::move(e.boxes);
        set.lists = std::move(e.lists);
        set.achievements = std::move(e.achievements);
        set.key = unique_key(std::move(e.key), e.skins.front());
        cat.sets.push_back(std::move(set));
    }
    for (ArmorSet& s : cat.sets) {
        std::sort(s.boxes.begin(), s.boxes.end());
        std::sort(s.lists.begin(), s.lists.end());
        std::sort(s.achievements.begin(), s.achievements.end());
    }

    // "Also in": the same set in another weight. Per weight, the set that shares the most
    // sibling records (half the slots or more); older sets have no sibling records, and
    // there the fullest set with the same name. A link counts only when it runs both ways.
    std::unordered_map<uint32_t, std::vector<size_t>> by_sibling;
    for (size_t i = 0; i < base_sets; ++i)
        for (const SetSlot& sl : cat.sets[i].slots)
            if (sl.primary.sibling) by_sibling[sl.primary.sibling].push_back(i);
    constexpr size_t kNone = SIZE_MAX;
    std::vector<std::array<size_t, 4>> twin(base_sets, {kNone, kNone, kNone, kNone});
    for (size_t i = 0; i < base_sets; ++i) {
        const ArmorSet& s = cat.sets[i];
        std::map<size_t, int> shared;
        for (const SetSlot& sl : s.slots)
            if (sl.primary.sibling)
                for (size_t other : by_sibling[sl.primary.sibling])
                    if (other != i && cat.sets[other].weight != s.weight) ++shared[other];
        std::array<std::pair<int, size_t>, 4> best{};  // per weight: {count, set}
        for (const auto& [other, count] : shared) {
            auto& b = best[cat.sets[other].weight];
            if (count > b.first) b = {count, other};
        }
        const int need = std::max(1, static_cast<int>(s.slots.size()) / 2);
        for (uint8_t w = 0; w < 4; ++w) {
            if (w == s.weight) continue;
            if (best[w].first >= need) {
                twin[i][w] = best[w].second;
                continue;
            }
            if (s.display_name.empty() || s.land_pieces() < 3) continue;
            const std::string name = lower(s.display_name);
            for (size_t o = 0; o < base_sets; ++o) {
                const ArmorSet& t = cat.sets[o];
                if (t.weight != w || t.land_pieces() < 3 || lower(t.display_name) != name) continue;
                if (twin[i][w] == kNone || t.land_pieces() > cat.sets[twin[i][w]].land_pieces()) twin[i][w] = o;
            }
        }
    }
    for (size_t i = 0; i < base_sets; ++i)
        for (uint8_t w = 0; w < 4; ++w) {
            const size_t o = twin[i][w];
            if (o != kNone && twin[o][cat.sets[i].weight] == i) cat.sets[i].also_in.push_back({w, cat.sets[o].key});
        }
    // "Same box": the other sets of a box or list that holds one set per weight.
    for (const std::vector<size_t>& group : one_per_weight)
        for (size_t a : group)
            for (size_t b : group) {
                if (a == b) continue;
                ArmorSet& s = cat.sets[a];
                const AlsoIn link{cat.sets[b].weight, cat.sets[b].key};
                auto same = [&](const AlsoIn& l) { return l.weight == link.weight && l.key == link.key; };
                if (std::none_of(s.also_in.begin(), s.also_in.end(), same) &&
                    std::none_of(s.same_box.begin(), s.same_box.end(), same))
                    s.same_box.push_back(link);
            }
    for (ArmorSet& s : cat.sets)
        std::sort(s.same_box.begin(), s.same_box.end(), [](const AlsoIn& a, const AlsoIn& b) {
            return std::tie(a.weight, a.key) < std::tie(b.weight, b.key);
        });

    std::sort(cat.sets.begin(), cat.sets.end(), [](const ArmorSet& a, const ArmorSet& b) {
        const std::string la = lower(a.label()), lb = lower(b.label());
        return std::tie(la, a.weight, a.key) < std::tie(lb, b.weight, b.key);
    });
    return cat;
}

namespace {

const composite::CompositeRace* find_race(const composite::Composite& comp, const std::string& name) {
    const std::string want = lower(name);
    if (want.empty()) return nullptr;
    for (const composite::CompositeRace& r : comp.races)
        if (lower(r.name) == want) return &r;
    for (const composite::CompositeRace& r : comp.races)  // tokens are cut at 12 letters ("sylvarifemal")
        if (lower(r.name).starts_with(want)) return &r;
    return nullptr;
}

bool has_piece(const composite::Composite& comp, const composite::CompositeRace& race, uint64_t token) {
    if (race.file_data.count(token)) return true;
    if (!race.variant_ref_race) return false;
    const composite::CompositeRace* ref = find_race(comp, token_code(race.variant_ref_race));
    return ref && ref != &race && ref->file_data.count(token);
}

}  // namespace

bool race_has_piece(const composite::Composite& comp, const std::string& race, uint64_t token) {
    const composite::CompositeRace* r = find_race(comp, race);
    return r && token && has_piece(comp, *r, token);
}

void mark_races(Catalogue& cat, const composite::Composite& comp) {
    std::vector<const composite::CompositeRace*> races;
    for (const char* race : {"Asura", "Charr", "Human", "Norn", "Sylvari"})
        for (const char* gender : {"Female", "Male"})
            if (const composite::CompositeRace* r = find_race(comp, std::string(race) + gender)) races.push_back(r);
    for (ArmorSet& s : cat.sets) {
        s.races.clear();
        bool any_token = false;
        for (const SetSlot& sl : s.slots) any_token = any_token || sl.primary.token;
        for (const composite::CompositeRace* r : races) {
            bool all = any_token;
            for (const SetSlot& sl : s.slots)
                if (sl.primary.token && !has_piece(comp, *r, sl.primary.token)) all = false;
            if (all) s.races.push_back(r->name);
        }
        s.race_limited = any_token && s.races.size() < races.size();
    }
}

std::vector<const ArmorSet*> filter(const Catalogue& cat, const Filter& f) {
    const std::string text = lower(f.text);
    auto has = [&](const std::string& s) { return lower(s).find(text) != std::string::npos; };
    std::vector<const ArmorSet*> out;
    for (const ArmorSet& s : cat.sets) {
        if (s.weight > Heavy || !(f.weights & (1u << s.weight))) continue;
        if (f.complete_only && !s.complete()) continue;
        if (s.land_pieces() < f.min_pieces) continue;
        if (f.found_by && !(s.found_by & f.found_by)) continue;
        if (!text.empty()) {
            bool match = has(s.display_name) || has(s.code) || has(s.key);
            for (const std::string& o : s.other_names) match = match || has(o);
            for (const SetSlot& sl : s.slots) {
                match = match || has(sl.primary.name);
                for (const Piece& p : sl.alternates) match = match || has(p.name);
            }
            if (!match) continue;
        }
        out.push_back(&s);
    }
    return out;
}

}  // namespace castlemist::armor
