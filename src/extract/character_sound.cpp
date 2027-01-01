/// @file
/// @brief What makes a player character sound (castlemist/extract/character_sound.h).

#include "castlemist/extract/character_sound.h"

#include <algorithm>
#include <cstring>
#include <iterator>

#include "castlemist/extract/audio_view.h"

namespace castlemist::extract {

namespace {

constexpr CharacterBody kBodies[] = {
    {"asura", "female", 28378, 28377, 0xb1d5854104b6fc4dull},
    {"asura", "male", 28187, 27571, 0xb1d5854104b6fc4dull},
    {"charr", "female", 29156, 29155, 0xcb15a517e4ad8182ull},
    {"charr", "male", 28835, 13820, 0xcb15a517e4ad8182ull},
    {"human", "female", 29193, 15067, 0x644883ffefee8c5dull},
    {"human", "male", 29175, 17246, 0xbb3cbac0449eb489ull},
    {"norn", "female", 30126, 29382, 0xc1f74a77e3b319c4ull},
    {"norn", "male", 29213, 18312, 0x421cd5ddd993d2abull},
    {"sylvari", "female", 31210, 31188, 0x7e933db52c57b215ull},
    {"sylvari", "male", 31013, 30304, 0xd7cf5ecb2f3695adull},
};

bool same(std::string_view word, std::string_view any_case) {
    return word.size() == any_case.size() && std::equal(word.begin(), word.end(), any_case.begin(), [](char a, char b) {
               return a == (b >= 'A' && b <= 'Z' ? static_cast<char>(b - 'A' + 'a') : b);
           });
}

// The program's table of words by weapon type (0x1425dc160).
constexpr const char* kWeapons[] = {"sword",  "hammer", "bow",   "bow",     "axe",    "dagger", "grtsword", "mace",    "pistol",
                                    "polearm", "rifle", "scepter", "staff", "focus",  "torch",  "warhorn",  "shield",  "bndlsm",
                                    "bndllg", "harpoon", "speargun", "trident", "toy", "toy"};

constexpr float kRun = 294.0f, kRunInCombat = 210.0f;   // inches a second (docs/research/gw2-movement-numbers.md)

constexpr std::pair<const char*, const char*> kCharacterGrounds[] = {
    {"crm", "Ceramic"}, {"cla", "Clay"},   {"con", "Coins"},   {"drt", "Dirt"}, {"grs", "Grass"},         {"mth", "Hollow metal"}, {"wdh", "Hollow wood"},
    {"ice", "Ice"},     {"jad", "Jade"},   {"lav", "Lava"},    {"mud", "Mud"},  {"pud", "Puddle"},        {"snd", "Sand"},         {"wad", "Shallow water"},
    {"snw", "Snow"},    {"mts", "Solid metal"}, {"wds", "Solid wood"}, {"stn", "Stone"}, {"wtr", "Water"},
};

/// A little-endian read inside the file; 0 past its end.
template <class T>
T at(std::span<const uint8_t> d, size_t o) {
    T v{};
    if (o <= d.size() && d.size() - o >= sizeof v) std::memcpy(&v, d.data() + o, sizeof v);
    return v;
}

std::string word_in(const std::vector<ModelWord>& words, const char* name) {
    const auto it = std::find_if(words.begin(), words.end(), [&](const ModelWord& w) { return w.first == name; });
    return it == words.end() ? std::string() : it->second;
}

} // namespace

std::span<const CharacterBody> character_bodies() { return kBodies; }

const CharacterBody* character_body(uint32_t file) {
    const auto* it = std::find_if(std::begin(kBodies), std::end(kBodies), [&](const CharacterBody& b) { return b.model == file; });
    return it == std::end(kBodies) ? nullptr : it;
}

const CharacterBody* character_body(std::string_view race, std::string_view sex) {
    const auto* it = std::find_if(std::begin(kBodies), std::end(kBodies),
                                  [&](const CharacterBody& b) { return same(b.race, race) && same(b.sex, sex); });
    return it == std::end(kBodies) ? nullptr : it;
}

uint64_t bones_mark(std::vector<std::string> names) {
    std::sort(names.begin(), names.end());
    uint64_t h = 0xcbf29ce484222325ull;   // FNV-1a
    for (const std::string& n : names)
        for (size_t i = 0; i <= n.size(); ++i) h = (h ^ static_cast<uint8_t>(i < n.size() ? n[i] : '\n')) * 0x100000001b3ull;
    return h;
}

const CharacterBody* character_body_of_bones(const std::vector<std::string>& names) {
    const uint64_t mark = bones_mark(names);
    const CharacterBody* found = nullptr;
    for (const CharacterBody& b : kBodies) {
        if (b.bones != mark) continue;
        if (found) return nullptr;
        found = &b;
    }
    return found;
}

// PRPS holds ModelFileProperties: two arrays, fixedOffsetData and properties. A property (packed) is
// id token64, type u32, mergeIndex u32, time f32, val u64, strVal pointer; type 2 is a word in `val`.
std::vector<ModelWord> read_model_words(std::span<const uint8_t> model) {
    std::vector<ModelWord> out;
    if (model.size() < 12 || std::memcmp(model.data(), "PF", 2) != 0 || std::memcmp(model.data() + 8, "MODL", 4) != 0) return out;
    const size_t pointer = at<uint16_t>(model, 2) & 4 ? 8 : 4;
    const auto target = [&](size_t o) -> size_t {   // relative to its own place; 0 = none
        const int64_t rel = pointer == 8 ? at<int64_t>(model, o) : at<int32_t>(model, o);
        if (rel == 0) return 0;
        const int64_t to = static_cast<int64_t>(o) + rel;
        return rel < static_cast<int64_t>(model.size()) && to > 0 && to < static_cast<int64_t>(model.size()) ? static_cast<size_t>(to) : 0;
    };
    for (size_t o = at<uint16_t>(model, 6); o >= 12 && o + 16 <= model.size();) {
        const size_t next = o + 8 + at<uint32_t>(model, o + 4);
        if (std::memcmp(model.data() + o, "PRPS", 4) == 0) {
            const size_t list = o + at<uint16_t>(model, o + 10) + 4 + pointer;   // past the chunk's header and the first array
            const size_t stride = 28 + pointer, first = target(list + 4);
            const uint32_t count = first ? at<uint32_t>(model, list) : 0;
            for (uint32_t i = 0; i < count && first + (i + size_t{1}) * stride <= model.size(); ++i) {
                const size_t p = first + i * stride;
                if (at<uint32_t>(model, p + 8) == 2)
                    out.emplace_back(script_token_label(at<uint64_t>(model, p)), script_token_label(at<uint64_t>(model, p + 20)));
            }
            break;
        }
        if (next <= o) break;
        o = next;
    }
    return out;
}

CharacterFeet character_feet(std::string_view race, const std::vector<ModelWord>& chest, const std::vector<ModelWord>& legs,
                             const std::vector<ModelWord>& boots) {
    CharacterFeet out;
    const std::string over = word_in(chest, "armortype"), under = word_in(legs, "armortype");
    if (!over.empty()) out.armor = over;
    else if (!under.empty()) out.armor = under;
    if (!over.empty() && !under.empty() && under != over) out.legs = under;
    for (const auto* words : {&chest, &legs})
        if (const std::string bling = word_in(*words, "blingtype"); !bling.empty()) {
            out.bling = bling;
            break;
        }
    const std::string wear = word_in(boots, "footweartype");
    if (same("charr", race)) out.foot = "pw";   // whatever the boots say
    else if (wear == "boot") out.foot = "hd";
    else if (wear == "pd") out.foot = "sf";
    return out;
}

std::string character_feet_note(const CharacterFeet& feet) {
    static constexpr std::pair<const char*, const char*> kNames[] = {{"pmaillt", "light plate"}, {"pmailhv", "heavy plate"}};
    const auto plain = [](const std::string& word) {
        for (const auto& [w, name] : kNames)
            if (word == w) return std::string(name);
        return word;
    };
    std::string out = foot_name(feet.foot);
    out += feet.armor == "flesh" ? ", no armor" : ", " + plain(feet.armor) + " armor";
    if (!feet.legs.empty())
        out += ". The legs are " + plain(feet.legs) + ": we chose the chest";   // which one the game takes is not known
    return out;
}

const char* weapon_sound_word(int type) { return type >= 0 && type < static_cast<int>(std::size(kWeapons)) ? kWeapons[type] : ""; }

std::vector<SoundRunSetting> character_sound_settings(const CharacterBody& body, const CharacterFeet& feet, const std::string& main,
                                                      const std::string& off) {
    std::vector<SoundRunSetting> out = {{"chartype", "localplayer"}, {"race", body.race},        {"sex", body.sex},
                                        {"armortype", feet.armor},   {"blingtype", feet.bling}, {"foottype", feet.foot}};
    // Nothing in the hand is the number 0, as a value nobody set.
    out.push_back({"weaponpri", main});
    out.push_back({"weaponoff", off});
    return out;
}

float sound_speed(float inches_a_second, bool in_combat) {
    const float share = inches_a_second / (in_combat ? kRunInCombat : kRun);
    return share > 0.99f ? 1.0f : share > 0.0f ? share : 0.0f;   // from 0.99 on it is 1, as in the program
}

std::span<const std::pair<const char*, const char*>> character_grounds() { return kCharacterGrounds; }

std::string ground_name(const std::string& word) {
    for (const auto& [w, name] : kCharacterGrounds)
        if (word == w) return name;
    return script_ground(word).name;
}

const char* foot_name(std::string_view word) {
    return word == "br" ? "Bare feet" : word == "hd" ? "Hard shoes" : word == "sf" ? "Soft shoes" : word == "pw" ? "Paws" : "";
}

} // namespace castlemist::extract
