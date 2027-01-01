#include "castlemist/character/dress_store.h"

#include <fstream>
#include <iterator>
#include <stdexcept>

#include <nlohmann/json.hpp>
#include <windows.h>

#include "castlemist/character/look_store.h"
#include "castlemist/character/manifest_json.h"
#include "castlemist/core/write_atomic.h"

namespace castlemist::character {
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

uint32_t id_from(const json& j, bool dye) {
    if (!j.is_number_integer()) throw std::runtime_error("an id is not a whole number");
    const int64_t v = j.get<int64_t>();
    if (dye && v == -1) return kDyeOwnColor;
    if (v < 0 || v > 0x7FFFFFFF) throw std::runtime_error("an id is out of range");
    return static_cast<uint32_t>(v);
}

DressLook look_from(const json& j) {
    DressLook look;
    look.outfit_helm = j.value("outfit_helm", true);
    if (j.contains("infusion")) look.infusion = id_from(j["infusion"], false);
    if (j.contains("guild_emblem")) look.emblem = emblem_from_json(j["guild_emblem"]);
    for (const auto& [slot, s] : j.at("slots").items()) {
        DressChange c;
        if (s.contains("skin")) c.skin = id_from(s["skin"], false);
        if (s.contains("dyes")) {
            const json& dyes = s["dyes"];
            if (!dyes.is_array() || dyes.size() > c.dyes.size()) throw std::runtime_error("\"dyes\" is not a list of up to four");
            for (size_t i = 0; i < dyes.size(); ++i) c.dyes[i] = id_from(dyes[i], true);
        }
        look.set(slot, c);
    }
    return look;
}

json look_to(const DressLook& look) {
    json slots = json::object();
    for (const auto& [slot, c] : look.slots) {
        json s = json::object();
        if (c.skin) s["skin"] = *c.skin;
        if (c.dyes != std::array<uint32_t, 4>{}) {
            json dyes = json::array();
            for (uint32_t d : c.dyes) dyes.push_back(d == kDyeOwnColor ? int64_t(-1) : int64_t(d));
            s["dyes"] = std::move(dyes);
        }
        slots[slot] = std::move(s);
    }
    json out = {{"slots", std::move(slots)}};
    if (!look.outfit_helm) out["outfit_helm"] = false;
    if (look.infusion) out["infusion"] = *look.infusion;
    if (look.emblem) out["guild_emblem"] = emblem_to_json(*look.emblem);
    return out;
}

} // namespace

DressChange DressLook::change(const std::string& slot) const {
    const auto it = slots.find(slot);
    return it == slots.end() ? DressChange{} : it->second;
}

void DressLook::set(const std::string& slot, const DressChange& change) {
    if (change.empty()) slots.erase(slot);
    else slots[slot] = change;
}

bool DressStore::load(const fs::path& file, std::string* error) {
    std::error_code ec;
    if (!fs::exists(file, ec)) {
        looks_.clear();
        return true;
    }
    std::ifstream f(file, std::ios::binary);
    if (!f) {
        if (error) *error = "cannot read " + file.string();
        return false;
    }
    const std::string text(std::istreambuf_iterator<char>(f), {});
    std::map<std::string, std::map<std::string, DressLook>> parsed;
    try {
        const json j = json::parse(text);
        if (j.at("version").get<int>() != 1) throw std::runtime_error("it is from another version of castlemist");
        for (const auto& [character, looks] : j.at("looks").items())
            for (const auto& [name, look] : looks.items()) parsed[character][name] = look_from(look);
    } catch (const std::exception& e) {
        if (error) *error = file.string() + " is damaged: " + e.what();
        return false;
    }
    looks_ = std::move(parsed);
    return true;
}

bool DressStore::save(const fs::path& file, std::string* error) const {
    json all = json::object();
    for (const auto& [character, looks] : looks_)
        for (const auto& [name, look] : looks) all[character][name] = look_to(look);
    std::string why;
    if (core::write_atomic(file, json{{"version", 1}, {"looks", std::move(all)}}.dump(2) + "\n", why)) return true;
    if (error) *error = "cannot write " + file.string() + ": " + why;
    return false;
}

std::vector<std::string> DressStore::names(const std::string& character) const {
    std::vector<std::string> out;
    if (const auto it = looks_.find(character); it != looks_.end())
        for (const auto& [name, look] : it->second) out.push_back(name);
    return out;
}

std::optional<DressLook> DressStore::get(const std::string& character, const std::string& name) const {
    const auto it = looks_.find(character);
    if (it == looks_.end()) return std::nullopt;
    const auto look = it->second.find(name);
    return look == it->second.end() ? std::nullopt : std::optional<DressLook>(look->second);
}

void DressStore::set(const std::string& character, const std::string& name, const DressLook& look) {
    looks_[character][name] = look;
}

bool DressStore::remove(const std::string& character, const std::string& name) {
    const auto it = looks_.find(character);
    if (it == looks_.end() || !it->second.erase(name)) return false;
    if (it->second.empty()) looks_.erase(it);
    return true;
}

bool DressStore::rename(const std::string& character, const std::string& from, const std::string& to) {
    const std::optional<DressLook> look = get(character, from);
    if (!look || to.empty()) return false;
    if (from == to) return true;
    if (get(character, to)) return false;
    set(character, to, *look);
    return remove(character, from);
}

fs::path default_dress_file() {
    wchar_t dir[1024];
    const DWORD n = GetEnvironmentVariableW(L"CASTLEMIST_KEY_DIR", dir, 1024);
    return (n && n < 1024 ? fs::path(dir) : default_look_file().parent_path()) / "dress_looks.json";
}

} // namespace castlemist::character
