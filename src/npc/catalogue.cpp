#include "castlemist/npc/catalogue.h"

#include "castlemist/core/write_atomic.h"
#include "character.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <map>
#include <set>
#include <span>
#include <type_traits>
#include <unordered_map>

namespace castlemist::npc {

namespace {

namespace cmap = castlemist::cmap;

constexpr uint32_t kCharacterType = 67;
constexpr uint32_t kMinipetType = 48;
// 4: lists of version 3 can hold weapons without their model.
constexpr int kVersion = 4;
constexpr int kOldestWithNames = 3;

uint32_t first_in_container(const std::vector<uint32_t>& ids, const ContainerOf& container_of, const char* want) {
    for (uint32_t fid : ids)
        if (container_of(fid) == want) return fid;
    return 0;
}

// The model of a weapon skin. 71 skins (3272, 3308...) have only an icon: a texture, not a model.
// A file nobody could look up may be the model, so it counts.
uint32_t weapon_model(const std::vector<uint32_t>& ids, const ContainerOf& container_of) {
    if (const uint32_t known = first_in_container(ids, container_of, "MODL")) return known;
    for (uint32_t fid : ids)
        if (!container_of(fid)) return fid;
    return 0;
}

// Reads one pack into the set and drops what the catalogue never asks of it: only characters and
// minipets are followed, so no other object needs its refs, and none its files or strings. The
// packs hold about a million objects; with everything kept they take a gigabyte.
void add_pack(detail::PackSet& set, Catalogue& cat, const std::vector<uint8_t>& bytes, uint32_t base_id, uint32_t file_id) {
    std::optional<detail::Pack> parsed;
    if (!bytes.empty()) parsed = detail::parse_pack(bytes, base_id, file_id);
    if (!parsed) {
        cat.warnings.push_back("pack " + std::to_string(base_id) + ": unreadable");
        // Keep the slot: cross-pack refs count packs in file_id order, so dropping one would
        // shift every later target.
        if (file_id == 0) return;
        parsed.emplace();
        parsed->base_id = base_id;
        parsed->file_id = file_id;
    }
    const auto drop = [](auto& held) { std::decay_t<decltype(held)>().swap(held); };  // = {} keeps the memory
    for (detail::Object& o : parsed->objects) {
        drop(o.files);
        drop(o.strings);
        if (o.type != kCharacterType && o.type != kMinipetType) drop(o.refs);
        if (o.type != kCharacterType) drop(o.code_name);
    }
    set.packs.push_back(std::move(*parsed));
}

Catalogue finish_catalogue(detail::PackSet set, Catalogue cat, const ContainerOf& container_of) {
    set.finish();

    for (size_t pi = 0; pi < set.packs.size(); ++pi) {
        for (const detail::Object& obj : set.packs[pi].objects) {
            if (obj.type != kCharacterType) continue;
            detail::CharacterFields f = detail::read_character(set, pi, obj);
            NpcRecord r;
            r.id = f.id;
            r.codename = std::move(f.codename);
            r.race = std::move(f.race);
            r.modifier = std::move(f.modifier);
            r.skills = std::move(f.skills);
            for (auto& [race, token] : f.looks) r.looks.push_back({std::move(race), token});
            const std::vector<uint32_t>& files = cmap::resolve_all(kCharacterType, f.id);
            r.model = first_in_container(files, container_of, "MODL");
            r.sound_script = first_in_container(files, container_of, "AMSP");
            for (const auto& [slot, item] : f.weapons) {
                Weapon w;
                w.slot = slot;
                w.item = item;
                for (const cmap::ContentLink& l : cmap::item_links(item)) {
                    if (l.type != cmap::CONTENT_TYPE_SKIN) continue;
                    w.skin = l.id;
                    w.model = weapon_model(cmap::resolve_all(cmap::CONTENT_TYPE_SKIN, l.id), container_of);
                    break;
                }
                r.weapons.push_back(w);
            }
            cat.npcs.push_back(std::move(r));
        }
    }

    // Minipets: each type-48 object refs its character; keep the lowest minipet dataId per character.
    std::map<uint32_t, uint32_t> minipet_of;
    for (size_t pi = 0; pi < set.packs.size(); ++pi) {
        for (const detail::Object& obj : set.packs[pi].objects) {
            if (obj.type != kMinipetType || obj.data_id == 0) continue;
            for (const detail::Ref& r : obj.refs) {
                auto [tp, to] = set.resolve(pi, r);
                if (!tp || !to || to->type != kCharacterType) continue;
                auto [it, fresh] = minipet_of.emplace(to->data_id, obj.data_id);
                if (!fresh && obj.data_id < it->second) it->second = obj.data_id;
            }
        }
    }
    for (NpcRecord& n : cat.npcs) {
        auto it = minipet_of.find(n.id);
        if (it != minipet_of.end()) n.minipet = it->second;
    }

    std::stable_sort(cat.npcs.begin(), cat.npcs.end(),
                     [](const NpcRecord& a, const NpcRecord& b) { return a.id < b.id; });
    std::vector<NpcRecord> unique;
    unique.reserve(cat.npcs.size());
    for (NpcRecord& n : cat.npcs) {
        if (!unique.empty() && unique.back().id == n.id) {
            cat.warnings.push_back("duplicate npc id " + std::to_string(n.id));
            continue;
        }
        unique.push_back(std::move(n));
    }
    cat.npcs = std::move(unique);
    cat.revision = cmap::revision();
    return cat;
}
}  // namespace

Coverage Catalogue::coverage() const {
    Coverage c;
    c.npcs = npcs.size();
    for (const NpcRecord& n : npcs) {
        if (n.model != 0) ++c.with_model;
        if (!n.race.empty()) ++c.with_race;
        if (!n.weapons.empty()) ++c.with_weapons;
        if (!n.skills.empty()) ++c.with_skills;
    }
    return c;
}

const NpcRecord* Catalogue::find(uint32_t id) const {
    auto it = std::lower_bound(npcs.begin(), npcs.end(), id,
                               [](const NpcRecord& n, uint32_t v) { return n.id < v; });
    return it != npcs.end() && it->id == id ? &*it : nullptr;
}

std::vector<const NpcRecord*> Catalogue::by_model(uint32_t model) const {
    std::vector<const NpcRecord*> out;
    for (const NpcRecord& n : npcs)
        if (n.model == model) out.push_back(&n);
    return out;
}

ContainerOf catalogue_containers(const ContainerOf& container_of) {
    std::unordered_map<uint32_t, std::optional<std::string>> held;
    for (const cmap::ContentRef& ref : cmap::objects()) {
        if (ref.type != kCharacterType && ref.type != cmap::CONTENT_TYPE_SKIN) continue;
        for (uint32_t fid : cmap::resolve_all(ref.type, ref.id))
            if (!held.contains(fid)) held.emplace(fid, container_of(fid));
    }
    return [held = std::move(held)](uint32_t fid) -> std::optional<std::string> {
        const auto it = held.find(fid);
        return it == held.end() ? std::nullopt : it->second;
    };
}

Catalogue build_catalogue(const std::vector<cmap::PackBytes>& packs, const ContainerOf& container_of) {
    Catalogue cat;
    if (!cmap::built()) {
        cat.warnings.push_back("content map not loaded");
        return cat;
    }
    detail::PackSet set;
    for (const cmap::PackBytes& p : packs) add_pack(set, cat, p.bytes, p.base_id, p.file_id);
    return finish_catalogue(std::move(set), std::move(cat), container_of);
}

Catalogue build_catalogue(const std::string& dat_path, const std::vector<MftData>& entries,
                          const std::vector<uint32_t>& file_ids, const ContainerOf& container_of,
                          const std::function<void(size_t, size_t)>& progress) {
    if (!cmap::built()) return build_catalogue({}, container_of);
    Catalogue cat;
    detail::PackSet set;
    const size_t total = entries.size();
    for (size_t i = 0; i < total; ++i) {
        const std::vector<uint8_t> raw = read_entry_bytes(dat_path, entries[i]);  // open failures propagate
        add_pack(set, cat, detail::decompress_cntc(raw, entries[i].compression_flag != 0),
                 static_cast<uint32_t>(entries[i].original_index) + 1, i < file_ids.size() ? file_ids[i] : 0);
        if (progress) progress(i + 1, total);
    }
    return finish_catalogue(std::move(set), std::move(cat), container_of);
}

std::string title_of(const NpcRecord& n) {
    return !n.name.empty() ? n.name : !n.codename.empty() ? n.codename : "NPC " + std::to_string(n.id);
}

std::string made_note(const NpcRecord& n) {
    return "NPC " + std::to_string(n.id) + ", " + n.race + " body, look 1 of " + std::to_string(n.looks.size());
}

std::vector<uint32_t> minipet_ids(const Catalogue& c) {
    std::set<uint32_t> ids;
    for (const NpcRecord& n : c.npcs)
        if (n.minipet != 0) ids.insert(n.minipet);
    return {ids.begin(), ids.end()};
}

size_t apply_names(Catalogue& c, const std::map<uint32_t, std::string>& minipet_names) {
    size_t set = 0;
    for (NpcRecord& n : c.npcs) {
        auto it = minipet_names.find(n.minipet);
        if (n.minipet == 0 || it == minipet_names.end()) continue;
        n.name = it->second;
        ++set;
    }
    return set;
}

namespace {
std::optional<Catalogue> load_from(const std::filesystem::path& path, const std::string& expected_revision, int oldest);
}

size_t keep_names(Catalogue& c, const std::filesystem::path& old_file) {
    const std::optional<Catalogue> old = load_from(old_file, {}, kOldestWithNames);
    if (!old) return 0;
    std::map<uint32_t, std::string> names;
    for (const NpcRecord& n : old->npcs)
        if (n.minipet != 0 && !n.name.empty()) names[n.minipet] = n.name;
    for (const NpcRecord& n : c.npcs)
        if (!n.name.empty()) names.erase(n.minipet);
    return apply_names(c, names);
}

bool save(const Catalogue& c, const std::filesystem::path& path) {
    using nlohmann::json;
    json npcs = json::array();
    for (const NpcRecord& n : c.npcs) {
        json weapons = json::array();
        for (const Weapon& w : n.weapons)
            weapons.push_back({{"slot", w.slot}, {"item", w.item}, {"skin", w.skin}, {"model", w.model}});
        json looks = json::array();
        for (const NpcLook& l : n.looks)
            looks.push_back({{"race", l.race}, {"look_token", std::to_string(l.look_token)}});
        npcs.push_back({{"id", n.id},
                        {"codename", n.codename},
                        {"model", n.model},
                        {"sound_script", n.sound_script},
                        {"race", n.race},
                        {"modifier", n.modifier},
                        {"weapons", weapons},
                        {"skills", n.skills},
                        {"looks", looks},
                        {"minipet", n.minipet},
                        {"name", n.name}});
    }
    json doc = {{"version", kVersion}, {"revision", c.revision}, {"warnings", c.warnings}, {"npcs", npcs}};
    try {
        std::string error;
        return core::write_atomic(path, doc.dump(), error);
    } catch (...) {
        return false;
    }
}

std::optional<Catalogue> load(const std::filesystem::path& path, const std::string& expected_revision) {
    return load_from(path, expected_revision, kVersion);
}

namespace {
std::optional<Catalogue> load_from(const std::filesystem::path& path, const std::string& expected_revision, int oldest) {
    using nlohmann::json;
    try {
        std::ifstream in(path, std::ios::binary);
        if (!in) return std::nullopt;
        json doc = json::parse(in, nullptr, false);
        if (doc.is_discarded() || !doc.is_object()) return std::nullopt;
        const int version = doc.contains("version") && doc["version"].is_number_integer() ? doc["version"].get<int>() : 0;
        if (version < oldest || version > kVersion) return std::nullopt;
        Catalogue c;
        if (doc.contains("revision")) c.revision = doc["revision"].get<std::string>();
        if (!expected_revision.empty() && c.revision != expected_revision) return std::nullopt;
        if (doc.contains("warnings")) c.warnings = doc["warnings"].get<std::vector<std::string>>();
        if (!doc.contains("npcs") || !doc["npcs"].is_array()) return std::nullopt;
        {
            for (const json& j : doc["npcs"]) {
                NpcRecord n;
                n.id = j.at("id").get<uint32_t>();
                n.codename = j.at("codename").get<std::string>();
                n.model = j.at("model").get<uint32_t>();
                n.sound_script = j.at("sound_script").get<uint32_t>();
                n.race = j.at("race").get<std::string>();
                n.modifier = j.at("modifier").get<std::string>();
                for (const json& w : j.at("weapons"))
                    n.weapons.push_back({w.at("slot").get<uint32_t>(), w.at("item").get<uint32_t>(),
                                         w.at("skin").get<uint32_t>(), w.at("model").get<uint32_t>()});
                n.skills = j.at("skills").get<std::vector<uint32_t>>();
                for (const json& l : j.at("looks"))
                    n.looks.push_back({l.at("race").get<std::string>(), std::stoull(l.at("look_token").get<std::string>())});
                n.minipet = j.at("minipet").get<uint32_t>();
                n.name = j.at("name").get<std::string>();
                c.npcs.push_back(std::move(n));
            }
        }
        return c;
    } catch (...) {
        return std::nullopt;
    }
}
}  // namespace

NpcRecord character_looks(std::span<const uint8_t> object) {
    NpcRecord r;
    std::vector<std::pair<std::string, uint64_t>> looks;
    detail::read_looks(object, r.race, looks);
    for (auto& [race, token] : looks) r.looks.push_back({std::move(race), token});
    return r;
}

}  // namespace castlemist::npc
