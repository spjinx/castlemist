#include "castlemist/character/closet_store.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string_view>

#include "castlemist/character/dress_store.h"
#include "castlemist/character/manifest_json.h"
#include "castlemist/core/write_atomic.h"
#include "given_text.h"

namespace castlemist::character {
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

constexpr int kVersion = 1;
constexpr size_t kClosetMost = 64u * 1024 * 1024;   // thousands of looks
constexpr int64_t kIdMost = 0x7FFFFFFF;             // of a skin, a file, a dye
constexpr int64_t kTimeMost = 253402300799;         // the year 9999

constexpr const char* kPieceSlots[] = {"Helm", "Shoulders", "Coat", "Gloves", "Leggings", "Boots",
                                       "Backpack", "WeaponA1", "WeaponA2", "Shield"};
constexpr const char* kMaterials[] = {"cloth", "leather", "metal", "fur"};

bool one_of(std::string_view s, const auto& list) {
    return std::any_of(std::begin(list), std::end(list), [&](const char* x) { return s == x; });
}
bool is_slot(std::string_view s) { return one_of(s, kPieceSlots) || s == "Hair" || s == "Face" || s == "Outfit"; }

[[noreturn]] void bad(const std::string& what) { throw std::runtime_error(what); }

// ---- reading: every number in its range, every list and text of a sane length ----

const json* field(const json& j, const char* key) {
    const auto it = j.find(key);
    return it == j.end() || it->is_null() ? nullptr : &*it;
}

int64_t whole(const json& v, int64_t least, int64_t most, const char* what) {
    if (!v.is_number_integer()) bad(std::string(what) + " is not a whole number");
    if (v.is_number_unsigned() && v.get<uint64_t>() > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()))
        bad(std::string(what) + " is out of range");
    const int64_t n = v.get<int64_t>();
    if (n < least || n > most) bad(std::string(what) + " is out of range");
    return n;
}
int64_t whole(const json& j, const char* key, int64_t least, int64_t most, int64_t without) {
    const json* v = field(j, key);
    return v ? whole(*v, least, most, key) : without;
}
uint32_t number(const json& j, const char* key) { return static_cast<uint32_t>(whole(j, key, 0, kIdMost, 0)); }

uint64_t token(const json& v, const char* what) {
    if (!v.is_number_unsigned() && !(v.is_number_integer() && v.get<int64_t>() >= 0)) bad(std::string(what) + " is not a token");
    return v.get<uint64_t>();
}

float real(const json& v, float least, float most, const char* what) {
    if (!v.is_number()) bad(std::string(what) + " is not a number");
    const double d = v.get<double>();
    if (!(d >= least && d <= most)) bad(std::string(what) + " is out of range");
    return static_cast<float>(d);
}

bool yes(const json& j, const char* key, bool without) {
    const json* v = field(j, key);
    if (!v) return without;
    if (!v->is_boolean()) bad(std::string(key) + " is not yes or no");
    return v->get<bool>();
}

std::string text(const json& j, const char* key, size_t most) {
    const json* v = field(j, key);
    if (!v) return {};
    if (!v->is_string()) bad(std::string(key) + " is no text");
    std::string s = v->get<std::string>();
    if (s.size() > most) bad(std::string(key) + " is too long");
    return s;
}

// A bone's name: plain letters.
std::string bone(const json& j, const char* key) {
    std::string s = text(j, key, 128);
    if (std::any_of(s.begin(), s.end(), [](unsigned char c) { return c < 0x20 || c > 0x7E; })) bad(std::string(key) + " is no bone's name");
    return s;
}

const json* list(const json& j, const char* key, size_t most) {
    const json* v = field(j, key);
    if (!v) return nullptr;
    if (!v->is_array()) bad(std::string(key) + " is no list");
    if (v->size() > most) bad(std::string(key) + " is too long");
    return v;
}

const json* object(const json& j, const char* key, size_t most) {
    const json* v = field(j, key);
    if (!v) return nullptr;
    if (!v->is_object() || v->size() > most) bad(std::string(key) + " is not as it should be");
    return v;
}

ClosetRgb rgb_of(const json& v, const char* what) {
    if (!v.is_array() || v.size() != 3) bad(std::string(what) + " is no colour");
    ClosetRgb out{};
    for (size_t i = 0; i < 3; ++i) out[i] = static_cast<uint8_t>(whole(v[i], 0, 255, what));
    return out;
}
std::optional<ClosetRgb> rgb(const json& j, const char* key) {
    const json* v = field(j, key);
    return v ? std::optional(rgb_of(*v, key)) : std::nullopt;
}

// brightness, contrast, hue, saturation, lightness
DyeShift shift_of(const json& v, const char* what) {
    if (!v.is_array() || v.size() != 5) bad(std::string(what) + " is no colour shift");
    const auto at = [&](size_t i) { return real(v[i], -100000.0f, 100000.0f, what); };
    return {at(0), at(1), at(2), at(3), at(4)};
}
std::optional<DyeShift> shift(const json& j, const char* key) {
    const json* v = field(j, key);
    return v ? std::optional(shift_of(*v, key)) : std::nullopt;
}

ClosetPick pick(const json& j, const char* key, ClosetPick without, int least) {
    const json* v = field(j, key);
    if (!v) return without;
    if (!v->is_object()) bad(std::string(key) + " is not as it should be");
    ClosetPick p;
    p.index = static_cast<int>(whole(*v, "index", least, 4095, without.index));
    if (const json* t = field(*v, "token")) p.token = token(*t, key);
    return p;
}

std::vector<ManifestDye> dyes(const json& j, const char* key) {
    std::vector<ManifestDye> out;
    const json* all = list(j, key, 4);
    if (!all) return out;
    for (const json& v : *all) {
        if (!v.is_object()) bad("a dye is not as it should be");
        ManifestDye d;
        d.slot = static_cast<int>(whole(v, "channel", 0, 3, 0));
        if (std::any_of(out.begin(), out.end(), [&](const ManifestDye& o) { return o.slot == d.slot; })) bad("two dyes on one channel");
        d.color_id = number(v, "color");
        d.material = text(v, "material", 16);
        if (!d.material.empty() && !one_of(d.material, kMaterials)) bad("a dye's material is not one of the four");
        d.known = yes(v, "known", false);
        if (const auto c = rgb(v, "rgb")) d.rgb = *c;
        d.shift = shift(v, "shift");
        out.push_back(std::move(d));
    }
    return out;
}

std::vector<std::array<int64_t, 3>> meshes(const json& j, const char* key) {
    std::vector<std::array<int64_t, 3>> out;
    if (const json* all = list(j, key, 4096))
        for (const json& v : *all) {
            if (!v.is_array() || v.size() != 3) bad("a mesh is not as it should be");
            out.push_back({whole(v[0], 0, 4096, key), whole(v[1], 0, kIdMost, key), whole(v[2], 0, 65535, key)});
        }
    return out;
}

ClosetPiece piece(const json& j) {
    if (!j.is_object()) bad("a piece is not as it should be");
    ClosetPiece p;
    p.slot = text(j, "slot", 32);
    if (!one_of(p.slot, kPieceSlots)) bad("a piece is in a slot there is not");
    p.skin = number(j, "skin");
    p.file = number(j, "file");
    if (!p.skin && !p.file) bad("a piece has no number");
    if (const json* t = field(j, "token")) p.token = token(*t, "token");
    p.dyes = dyes(j, "dyes");
    p.hidden = yes(j, "hidden", false);
    p.wield = static_cast<int>(whole(j, "wield", 0, 1, 0));
    p.socket = bone(j, "socket");
    p.grip = bone(j, "grip");
    p.item_pose = yes(j, "item_pose", true);
    if (const std::string v = text(j, "version", 1); !v.empty()) {
        if (v[0] < 'a' || v[0] > 'z') bad("a weapon's version is no letter");
        p.version = v[0];
    }
    return p;
}

ClosetLook look(const json& j) {
    if (!j.is_object()) bad("it is no look");
    ClosetLook l;
    l.name = closet_name(text(j, "name", 4096));
    l.race = text(j, "race", 16);
    l.gender = text(j, "gender", 16);
    static constexpr const char* kRaces[] = {"Human", "Norn", "Charr", "Asura", "Sylvari"};
    static constexpr const char* kGenders[] = {"Female", "Male"};
    if (!one_of(l.race, kRaces) || !one_of(l.gender, kGenders)) bad("its race is not one of the game's");
    l.saved = whole(j, "saved", 0, kTimeMost, 0);
    if (const json* all = list(j, "pieces", std::size(kPieceSlots)))
        for (const json& v : *all) {
            ClosetPiece p = piece(v);
            if (std::any_of(l.pieces.begin(), l.pieces.end(), [&](const ClosetPiece& o) { return o.slot == p.slot; })) bad("two pieces in one slot");
            l.pieces.push_back(std::move(p));
        }
    l.weapon_set = static_cast<int>(whole(j, "weapon_set", 0, kClosetWeaponSets - 1, 0));
    if (const json* sets = object(j, "other_weapons", kClosetWeaponSets))
        for (const auto& [set, all] : sets->items()) {
            if (set.size() != 1 || set[0] < '0' || set[0] >= '0' + kClosetWeaponSets || set[0] == '0' + l.weapon_set) bad("a weapon set is one there is not");
            if (!all.is_array() || all.size() > 3) bad("a weapon set is not as it should be");
            std::vector<ClosetPiece>& into = l.other_sets[set[0] - '0'];
            for (const json& v : all) {
                ClosetPiece p = piece(v);
                if (p.slot != "WeaponA1" && p.slot != "WeaponA2" && p.slot != "Shield") bad("a weapon is in a slot there is not");
                if (std::any_of(into.begin(), into.end(), [&](const ClosetPiece& o) { return o.slot == p.slot; })) bad("two pieces in one slot");
                into.push_back(std::move(p));
            }
        }
    if (const json* o = object(j, "outfit", 64)) {
        l.outfit = number(*o, "id");
        if (!l.outfit) bad("its outfit has no number");
        l.outfit_helm = yes(*o, "helm", true);
        l.outfit_hidden = yes(*o, "hidden", false);
        if (const json* by = object(*o, "dyes", std::size(kPieceSlots)))
            for (const auto& [slot, v] : by->items()) {
                if (!one_of(slot, kPieceSlots)) bad("an outfit's dyes are in a slot there is not");
                l.outfit_dyes[slot] = dyes(*by, slot.c_str());
            }
    }
    l.infusion = number(j, "infusion");
    if (j.contains("guild_emblem")) l.emblem = emblem_from_json(j["guild_emblem"]);
    l.face = pick(j, "face", l.face, 0);
    l.hair = pick(j, "hair", l.hair, 0);
    l.ears = pick(j, "ears", l.ears, 0);
    l.beard = pick(j, "beard", l.beard, -1);
    l.face_variant = static_cast<int>(whole(j, "face_variant", 0, 15, 0));
    l.skin_style = static_cast<int>(whole(j, "skin_style", -1, 4095, -1));
    l.physique = static_cast<int>(whole(j, "physique", -1, 4095, -1));
    l.npc_build = static_cast<int>(whole(j, "npc_build", -1, 4095, -1));
    l.pattern = static_cast<int>(whole(j, "pattern", -1, 4095, -1));
    l.skin_tint = shift(j, "skin_tint");
    l.hair_tint = shift(j, "hair_tint");
    l.hair_tint2 = shift(j, "hair_tint2");
    l.eye_tint = shift(j, "eye_tint");
    l.pattern_tint = shift(j, "pattern_tint");
    l.beard_tints = {shift(j, "beard_tint"), shift(j, "beard_tint2")};
    l.glow = rgb(j, "glow");
    l.glow_swatch = rgb(j, "glow_swatch");
    if (const json* v = field(j, "glow_intensity")) l.glow_intensity = real(*v, 0.0f, 2.0f, "glow_intensity");
    if (const json* all = object(j, "sliders", 256))
        for (const auto& [name, v] : all->items()) {
            if (name.empty() || name.size() > 80) bad("a face setting has no fit name");
            l.sliders[name] = real(v, 0.0f, 1.0f, "a face setting");
        }
    l.face_as_made = yes(j, "face_as_made", false);
    l.painted_skin = yes(j, "painted_skin", false);
    if (const json* all = list(j, "back_parts", 256))
        for (const json& v : *all) l.back_parts.push_back(token(v, "back_parts"));
    if (const json* all = object(j, "colors", 32))
        for (const auto& [slot, v] : all->items()) {
            if (!is_slot(slot)) bad("a colour is in a slot there is not");
            l.colors[slot] = rgb_of(v, "a colour");
        }
    l.skin_tone = rgb(j, "skin_tone");
    if (const json* all = object(j, "other_head", 2))
        for (const auto& [slot, v] : all->items()) {
            if (slot != "Hair" && slot != "Face") bad("the head is not as it should be");
            l.other_head[slot] = static_cast<uint32_t>(whole(v, 1, kIdMost, "the head"));
        }
    if (const json* all = list(j, "gone", 32))
        for (const json& v : *all) {
            if (!v.is_string() || !is_slot(v.get<std::string>())) bad("an empty slot is one there is not");
            l.gone.push_back(v.get<std::string>());
        }
    l.hidden_meshes = meshes(j, "hidden_meshes");
    l.shown_meshes = meshes(j, "shown_meshes");
    return l;
}

// ---- writing ----

json to(const DyeShift& s) { return json::array({s.brightness, s.contrast, s.hue, s.saturation, s.lightness}); }
json to(const ClosetRgb& c) { return json::array({c[0], c[1], c[2]}); }
json to(const ClosetPick& p) {
    json j = {{"index", p.index}};
    if (p.token) j["token"] = p.token;
    return j;
}
json to(const std::vector<ManifestDye>& dyes) {
    json out = json::array();
    for (const ManifestDye& d : dyes) {
        json j = {{"channel", d.slot}, {"color", d.color_id}, {"rgb", to(d.rgb)}};
        if (!d.material.empty()) j["material"] = d.material;
        if (d.known) j["known"] = true;
        if (d.shift) j["shift"] = to(*d.shift);
        out.push_back(std::move(j));
    }
    return out;
}
void put(json& j, const char* key, const auto& maybe) {
    if (maybe) j[key] = to(*maybe);
}

bool good_id(const std::string& id) {
    return !id.empty() && id.size() <= 32 &&
           std::all_of(id.begin(), id.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z'); });
}

std::string new_id() {
    static constexpr char kLetters[] = "0123456789abcdefghijklmnopqrstuvwxyz";
    static std::mt19937_64 dice{std::random_device{}() ^ (static_cast<uint64_t>(std::random_device{}()) << 32)};
    std::string id;
    for (int i = 0; i < 16; ++i) id += kLetters[dice() % 36];
    return id;
}

// For a look whose id cannot be used: the same each time the file is read.
std::string id_of(const json& entry) {
    uint64_t h = 1469598103934665603ull;
    for (const unsigned char c : entry.dump(-1, ' ', false, json::error_handler_t::replace)) h = (h ^ c) * 1099511628211ull;
    char out[20];
    std::snprintf(out, sizeof out, "x%016llx", static_cast<unsigned long long>(h));
    return out;
}

json to(const std::vector<ClosetPiece>& all) {
    json pieces = json::array();
    for (const ClosetPiece& p : all) {
        json o = {{"slot", p.slot}, {"dyes", to(p.dyes)}};
        if (p.skin) o["skin"] = p.skin;
        if (p.file) o["file"] = p.file;
        if (p.token) o["token"] = p.token;
        if (p.hidden) o["hidden"] = true;
        if (p.wield) o["wield"] = p.wield;
        if (!p.socket.empty()) o["socket"] = p.socket;
        if (!p.grip.empty()) o["grip"] = p.grip;
        if (!p.item_pose) o["item_pose"] = false;
        if (p.version) o["version"] = std::string(1, p.version);
        pieces.push_back(std::move(o));
    }
    return pieces;
}

}  // namespace

const std::vector<std::string>& closet_piece_slots() {
    static const std::vector<std::string> all(std::begin(kPieceSlots), std::end(kPieceSlots));
    return all;
}

std::string closet_name(const std::string& name) { return one_line(name, 80); }

json closet_look_to_json(const ClosetLook& l) {
    json j = {{"id", l.id}, {"name", l.name}, {"race", l.race}, {"gender", l.gender}, {"saved", l.saved},
              {"face", to(l.face)}, {"hair", to(l.hair)}, {"ears", to(l.ears)}, {"beard", to(l.beard)},
              {"skin_style", l.skin_style}, {"physique", l.physique}, {"pattern", l.pattern}};
    j["pieces"] = to(l.pieces);
    if (l.weapon_set) j["weapon_set"] = l.weapon_set;
    for (const auto& [set, pieces] : l.other_sets)
        if (!pieces.empty()) j["other_weapons"][std::to_string(set)] = to(pieces);
    if (l.outfit) {
        json dyes = json::object();
        for (const auto& [slot, d] : l.outfit_dyes) dyes[slot] = to(d);
        j["outfit"] = {{"id", l.outfit}, {"helm", l.outfit_helm}, {"hidden", l.outfit_hidden}, {"dyes", std::move(dyes)}};
    }
    if (l.infusion) j["infusion"] = l.infusion;
    if (l.emblem.any()) j["guild_emblem"] = emblem_to_json(l.emblem);
    if (l.face_variant) j["face_variant"] = l.face_variant;
    if (l.npc_build >= 0) j["npc_build"] = l.npc_build;
    put(j, "skin_tint", l.skin_tint);
    put(j, "hair_tint", l.hair_tint);
    put(j, "hair_tint2", l.hair_tint2);
    put(j, "eye_tint", l.eye_tint);
    put(j, "pattern_tint", l.pattern_tint);
    put(j, "beard_tint", l.beard_tints[0]);
    put(j, "beard_tint2", l.beard_tints[1]);
    put(j, "glow", l.glow);
    put(j, "glow_swatch", l.glow_swatch);
    if (l.glow_intensity != 1) j["glow_intensity"] = l.glow_intensity;
    if (!l.sliders.empty()) j["sliders"] = l.sliders;
    if (l.face_as_made) j["face_as_made"] = true;
    if (l.painted_skin) j["painted_skin"] = true;
    if (!l.back_parts.empty()) j["back_parts"] = l.back_parts;
    for (const auto& [slot, c] : l.colors) j["colors"][slot] = to(c);
    put(j, "skin_tone", l.skin_tone);
    if (!l.other_head.empty()) j["other_head"] = l.other_head;
    if (!l.gone.empty()) j["gone"] = l.gone;
    if (!l.hidden_meshes.empty()) j["hidden_meshes"] = l.hidden_meshes;
    if (!l.shown_meshes.empty()) j["shown_meshes"] = l.shown_meshes;
    return j;
}

bool read_closet_look(const json& j, ClosetLook& out, std::string& error) {
    try {
        ClosetLook l = look(j);
        const json* id = field(j, "id");
        if (id && id->is_string() && good_id(id->get<std::string>())) l.id = id->get<std::string>();
        out = std::move(l);
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}

// ---- the store ----

fs::path ClosetStore::picture(const std::string& id) const {
    return good_id(id) ? file_.parent_path() / "closet_pictures" / (id + ".png") : fs::path();
}

const ClosetLook* ClosetStore::find(const std::string& id) const {
    const auto it = std::find_if(looks_.begin(), looks_.end(), [&](const ClosetLook& l) { return l.id == id; });
    return it == looks_.end() ? nullptr : &*it;
}

// looks_ from root_. A look without an id of its own gets one, in root_ too.
void ClosetStore::index() {
    looks_.clear();
    places_.clear();
    unreadable_ = 0;
    json& all = root_["looks"];
    for (size_t i = 0; i < all.size(); ++i) {
        json& entry = all[i];
        ClosetLook l;
        std::string why;
        if (!read_closet_look(entry, l, why)) {
            ++unreadable_;
            continue;
        }
        if (l.id.empty() || places_.count(l.id)) {
            entry.erase("id");
            for (l.id = id_of(entry); places_.count(l.id);) l.id = id_of(l.id);
            entry["id"] = l.id;
        }
        places_[l.id] = i;
        looks_.push_back(std::move(l));
    }
    std::reverse(looks_.begin(), looks_.end());   // of the same second: the last one first
    std::stable_sort(looks_.begin(), looks_.end(), [](const ClosetLook& a, const ClosetLook& b) { return a.saved > b.saved; });
}

bool ClosetStore::load(std::string& error) {
    looks_.clear();
    places_.clear();
    unreadable_ = 0;
    root_ = {{"version", kVersion}, {"looks", json::array()}};
    state_ = State::Fine;
    std::error_code ec;
    const fs::file_status there = fs::status(file_, ec);
    if (there.type() == fs::file_type::not_found) return true;
    const auto locked = [&] {
        state_ = State::Locked;
        error = "The closet's file cannot be read right now: " + file_.string();
        return false;
    };
    if (!fs::is_regular_file(there)) return locked();
    const uintmax_t size = fs::file_size(file_, ec);
    if (ec) return locked();
    json j;
    if (size <= kClosetMost) {
        std::ifstream f(file_, std::ios::binary);
        std::string all(static_cast<size_t>(size), '\0');
        if (!f || !f.read(all.data(), static_cast<std::streamsize>(all.size()))) return locked();
        if (!too_deep(all)) j = json::parse(all, nullptr, false);
    }
    const json* version = j.is_object() ? field(j, "version") : nullptr;
    const json* looks = j.is_object() ? field(j, "looks") : nullptr;
    if (!version || !version->is_number_integer() || version->get<int64_t>() < 1 || !looks || !looks->is_array()) {
        state_ = State::Broken;
        error = "The closet's file is damaged. It stays as it is until you save a look; then it is kept beside the new one.";
        return false;
    }
    const bool newer = version->get<int64_t>() > kVersion;
    root_ = std::move(j);
    index();
    if (!newer) return true;
    state_ = State::Newer;
    error = "This closet is from a newer Castlemist. You can wear its looks, but not change it.";
    return false;
}

bool ClosetStore::ready_to_write(std::string& error) {
    std::string why;
    load(why);
    if (state_ == State::Fine || state_ == State::Broken) return true;
    error = why;
    return false;
}

bool ClosetStore::write(std::string& error) {
    std::error_code ec;
    fs::create_directories(file_.parent_path(), ec);
    fs::path aside;
    if (state_ == State::Broken) {
        for (int n = 1; aside.empty() || fs::exists(aside, ec); ++n) aside = file_.parent_path() / ("closet.broken-" + std::to_string(n) + ".json");
        fs::rename(file_, aside, ec);
        if (ec) {
            error = "The damaged closet could not be moved aside: " + ec.message();
            return false;
        }
    }
    root_["version"] = kVersion;
    core::WriteAtomicOptions options;
    options.replace_budget = std::chrono::milliseconds(500);
    std::string why;
    if (core::write_atomic(file_, root_.dump(1, ' ', false, json::error_handler_t::replace) + "\n", why, options)) {
        state_ = State::Fine;
        return true;
    }
    if (!aside.empty()) fs::rename(aside, file_, ec);
    error = "The closet could not be saved: " + why;
    load(why);
    return false;
}

bool ClosetStore::put(json entry, std::string& error) {
    root_["looks"].push_back(std::move(entry));
    index();
    return write(error);
}

bool ClosetStore::add(ClosetLook& look, std::string& error) {
    if (!ready_to_write(error)) return false;
    look.name = closet_name(look.name);
    if (look.name.empty()) look.name = "Look";
    if (!look.saved) look.saved = static_cast<int64_t>(std::time(nullptr));
    do look.id = new_id();
    while (find(look.id));
    json entry = closet_look_to_json(look);
    ClosetLook checked;
    if (!read_closet_look(entry, checked, error)) {   // it would not come back
        error = "This look cannot be saved: " + error + ".";
        return false;
    }
    return put(std::move(entry), error);
}

bool ClosetStore::rename(const std::string& id, const std::string& name, std::string& error) {
    const std::string fit = closet_name(name);
    if (fit.empty()) return error = "Type a name.", false;
    if (!ready_to_write(error)) return false;
    const auto at = places_.find(id);
    if (at == places_.end()) return error = "That look is not in the closet any more.", false;
    root_["looks"][at->second]["name"] = fit;
    index();
    return write(error);
}

bool ClosetStore::remove(const std::string& id, std::string& error) {
    if (!ready_to_write(error)) return false;
    const auto at = places_.find(id);
    if (at == places_.end()) return error = "That look is not in the closet any more.", false;
    root_["looks"].erase(at->second);
    index();
    if (!write(error)) return false;
    std::error_code ec;
    if (const fs::path p = picture(id); !p.empty()) fs::remove(p, ec);
    return true;
}

std::string ClosetStore::file_text(const std::string& id) const {
    const auto at = places_.find(id);
    if (at == places_.end()) return {};
    json one = root_["looks"][at->second];
    one.erase("id");
    one.erase("saved");
    return json{{"castlemist_look", kVersion}, {"look", std::move(one)}}.dump(1, ' ', false, json::error_handler_t::replace) + "\n";
}

bool ClosetStore::add_file_text(const std::string& text, std::string& id, std::string& error) {
    if (text.size() > kClosetLookFileMost) return error = "This file is too big for a look.", false;
    const json j = too_deep(text) ? json() : json::parse(text, nullptr, false);
    const json* version = j.is_object() ? field(j, "castlemist_look") : nullptr;
    if (!version || !version->is_number_integer()) return error = "This is no look from Castlemist.", false;
    if (*version != kVersion) return error = "This look is from a newer Castlemist.", false;
    ClosetLook l;
    const json* one = field(j, "look");
    if (!one || !read_closet_look(*one, l, error)) {
        error = "This look cannot be used" + (one ? ": " + error : std::string()) + ".";
        return false;
    }
    if (!ready_to_write(error)) return false;
    json entry = *one;   // with what only a newer version knows
    do id = new_id();
    while (find(id));
    entry["id"] = id;
    entry["name"] = l.name.empty() ? "Look" : l.name;
    entry["saved"] = static_cast<int64_t>(std::time(nullptr));
    return put(std::move(entry), error);
}

std::string ClosetStore::read_look_file(const fs::path& file, std::string& error) {
    std::error_code ec;
    const uintmax_t size = fs::is_regular_file(file, ec) ? fs::file_size(file, ec) : 0;
    if (ec || !size) return error = "This file cannot be read.", std::string();
    if (size > kClosetLookFileMost) return error = "This file is too big for a look.", std::string();
    std::ifstream f(file, std::ios::binary);
    std::string text(static_cast<size_t>(size), '\0');
    if (!f.read(text.data(), static_cast<std::streamsize>(text.size()))) return error = "This file cannot be read.", std::string();
    return text;
}

fs::path default_closet_file() { return default_dress_file().parent_path() / "closet.json"; }

} // namespace castlemist::character
