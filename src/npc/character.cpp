#include "character.h"

#include "castlemist/npc/tokens.h"

#include <algorithm>
#include <string_view>

namespace castlemist::npc::detail {

namespace {

bool is_race(const std::string& t) {
    // (human|charr|norn|sylvari|asura)(male|femal[a-z]*) or creature[a-z]{2,3}. Asked of every
    // 8 bytes of every character, so by hand.
    const auto letters = [](std::string_view s) {
        return std::all_of(s.begin(), s.end(), [](char c) { return c >= 'a' && c <= 'z'; });
    };
    std::string_view s = t;
    if (s.starts_with("creature")) {
        s.remove_prefix(8);
        return (s.size() == 2 || s.size() == 3) && letters(s);
    }
    for (std::string_view race : {"human", "charr", "norn", "sylvari", "asura"}) {
        if (!s.starts_with(race)) continue;
        s.remove_prefix(race.size());
        return s == "male" || (s.starts_with("femal") && letters(s.substr(5)));
    }
    return false;
}

}  // namespace

CharacterFields read_character(const PackSet& set, size_t pack_index, const Object& obj) {
    CharacterFields f;
    f.id = obj.data_id;
    const Pack& pack = set.packs[pack_index];

    std::vector<Ref> refs = obj.refs;
    std::stable_sort(refs.begin(), refs.end(), [](const Ref& a, const Ref& b) { return a.field < b.field; });

    for (uint32_t slot : {192u, 200u, 208u}) {
        for (const Ref& r : refs) {
            if (r.field != slot) continue;
            auto [tp, to] = set.resolve(pack_index, r);
            if (tp && to && to->type == 35 && tp->u32(*to, 44) == 24) f.weapons.emplace_back(slot, to->data_id);
            break;
        }
    }
    for (const Ref& r : refs) {
        if (r.field != 120 && r.field != 168) continue;
        auto [tp, to] = set.resolve(pack_index, r);
        if (tp && to && to->type == 64) f.skills.push_back(to->data_id);
    }

    for (uint32_t off = 0; obj.end - obj.begin >= 8 && off <= obj.end - obj.begin - 8; off += 8) {
        std::string t = decode_token(pack.u64(obj, off));
        if (!is_race(t)) continue;
        if (off + 16 <= obj.end - obj.begin) {
            uint64_t look = pack.u64(obj, off + 8);
            if (look != 0) f.looks.emplace_back(t, look);
        }
        if (f.race.empty()) f.race = std::move(t);
    }

    std::string m = decode_token(pack.u64(obj, 88));
    if (m == "undead" || m == "ghost") f.modifier = std::move(m);

    f.codename = obj.code_name;
    return f;
}

}  // namespace castlemist::npc::detail
