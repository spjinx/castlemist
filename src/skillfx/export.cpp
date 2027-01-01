#include <cstdio>
#include "castlemist/skillfx/export.h"

#include "castlemist/core/write_atomic.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <exception>
#include <set>
#include <stdexcept>

namespace castlemist::skillfx {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

std::string hex(const Guid& g) { return guid_hex(g); }

/// A float as a short number: 0.8, not 0.800000011920929.
double tidy(float v) { return std::round(static_cast<double>(v) * 1e4) / 1e4; }

// R10: the export's own JSON goes through the shared atomic writer too (write_json_atomic), so a
// retry that fails (a full disk) leaves the previous skill.json / skill_set.json / profession.json
// whole instead of truncated, and a failure is an error, not a silently short file. LF line endings.
void write_json(const fs::path& p, const json& j) { write_json_atomic(p, j); }

}  // namespace

std::string slug(const std::string& label) {
    std::string out;
    bool dash = false;
    for (char c : label) {
        const char l = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        if ((l >= 'a' && l <= 'z') || (l >= '0' && l <= '9')) {
            if (dash && !out.empty()) out += '-';
            out += l;
            dash = false;
        } else {
            dash = true;
        }
    }
    return out.empty() ? "skill" : out;
}

void apply_pairings(SkillSet& set, const std::vector<Pairing>& pairs,
                    const std::map<Guid, std::pair<size_t, const cntc::Object*>>& index, const cntc::PackSet& s,
                    const ContainerOf& container, const std::map<uint32_t, std::string>& api_names,
                    const std::map<Guid, std::string>& ei, const std::string& origin) {
    std::map<uint32_t, std::string> log_names;
    std::set<Guid> paired;
    for (const Pairing& p : pairs) {
        if (!p.skill_name.empty()) log_names.emplace(p.skill_id, p.skill_name);
        auto entry = std::find_if(set.skills.begin(), set.skills.end(), [&](const SkillEntry& e) { return e.id == p.skill_id; });
        if (entry == set.skills.end()) continue;
        auto at = index.find(p.effect);
        if (at == index.end()) continue;
        paired.insert(p.effect);
        auto& fx = entry->links.effects;
        // A logged id may be a compound: its leaves are what plays.
        for (Effect& f : expand_effect(s, at->second.first, *at->second.second, container)) {
            auto have = std::find_if(fx.begin(), fx.end(), [&](const Effect& g) { return g.guid == f.guid; });
            auto ground = [&](Effect& g) {
                // mostly ground uses, the best-seen (64-bit: no 2 * uses overflow)
                if (uint64_t{p.ground} * 2 <= p.count || p.ground <= g.ground) return;
                g.ground = p.ground;
                g.scale = p.scale;
                g.duration_ms = p.duration_ms;
                g.offset[0] = p.offset_right, g.offset[1] = p.offset_forward, g.offset[2] = p.offset_up;
            };
            if (have != fx.end()) {  // linked in content and seen in the logs
                have->count = std::max(have->count, p.count);
                if (std::find(have->provenance.begin(), have->provenance.end(), origin) == have->provenance.end())
                    have->provenance.push_back(origin);
                ground(*have);
                continue;
            }
            f.source = "arcdps";
            f.provenance = {origin};
            f.count = p.count;
            f.on_target = uint64_t{p.on_other} * 2 > p.count;
            ground(f);
            fx.push_back(std::move(f));
        }
    }
    std::erase_if(set.unlinked, [&](const Effect& f) {
        return paired.count(f.guid) > 0 || (!f.group.empty() && paired.count(f.group_guid) > 0);
    });

    auto name_effects = [&](std::vector<Effect>& v) {
        for (Effect& f : v)
            if (auto n = ei.find(f.guid); n != ei.end()) f.ei_name = n->second;
    };
    for (SkillEntry& e : set.skills) {
        name_effects(e.links.effects);
        if (auto n = api_names.find(e.id); n != api_names.end() && !n->second.empty()) e.label = n->second;
        else if (auto m = log_names.find(e.id); m != log_names.end()) e.label = m->second;
        else if (e.bundle_slot >= 0) e.label = std::to_string(e.bundle_item) + " slot " + std::to_string(e.bundle_slot + 1);
        else e.label = e.codename;
    }
    name_effects(set.unlinked);
}

void apply_pairings(ProfessionSet& prof, const std::vector<Pairing>& pairs,
                    const std::map<Guid, std::pair<size_t, const cntc::Object*>>& index, const cntc::PackSet& s,
                    const ContainerOf& container, const std::map<uint32_t, std::string>& api_names,
                    const std::map<Guid, std::string>& ei, const std::string& origin) {
    SkillSet bin;  // the profession's unlinked bin rides along on a set with no skills
    bin.unlinked = std::move(prof.unlinked);
    for (SkillSet& set : prof.sets) {
        apply_pairings(set, pairs, index, s, container, api_names, ei, origin);
        // Effects a pairing gave one of this set's skills leave the bin.
        std::set<Guid> taken;
        for (const SkillEntry& e : set.skills)
            for (const Effect& f : e.links.effects)
                if (f.source == "arcdps") {
                    taken.insert(f.guid);
                    if (!f.group.empty()) taken.insert(f.group_guid);
                }
        std::erase_if(bin.unlinked, [&](const Effect& f) {
            return taken.count(f.guid) > 0 || (!f.group.empty() && taken.count(f.group_guid) > 0);
        });
    }
    apply_pairings(bin, {}, index, s, container, api_names, ei);  // EI names on the bin
    prof.unlinked = std::move(bin.unlinked);
}

namespace {

// Writes models and sound scripts once each, and the JSON of effects, assets and skills.
struct Writer {
    fs::path out;
    const ModelExporter& models;
    const SoundExporter& sounds;
    ExportReport& rep;
    std::map<uint32_t, std::pair<std::string, std::string>> done_models, done_sounds;  // id -> {folder, error}

    std::pair<std::string, std::string> once(std::map<uint32_t, std::pair<std::string, std::string>>& done, uint32_t id,
                                             bool model, const std::function<std::string(const fs::path&)>& run) {
        if (auto it = done.find(id); it != done.end()) return it->second;
        const std::string rel = std::string(model ? "models/" : "sounds/") + std::to_string(id);
        std::string err = run(out / fs::path(rel));
        if (err.empty()) {
            if (model) ++rep.models;
            else ++rep.sounds;
        } else {
            ++rep.failed;
            rep.notes.push_back(std::string(model ? "model " : "sound ") + std::to_string(id) + ": " + err);
        }
        return done[id] = {err.empty() ? rel : std::string(), err};
    }
    void add_files(json& j, uint32_t model, uint32_t sound) {
        j["folder"] = "";
        j["glb"] = "";
        if (model) {
            auto [folder, err] = once(done_models, model, true, [&](const fs::path& f) { return models(model, f); });
            j["folder"] = folder;
            if (!folder.empty()) j["glb"] = folder + "/" + std::to_string(model) + ".glb";
            if (!err.empty()) j["error"] = err;
        }
        if (sound && sounds) {
            auto [folder, err] = once(done_sounds, sound, false, [&](const fs::path& f) { return sounds(sound, f); });
            j["sound_folder"] = folder;
            if (!err.empty()) j["sound_error"] = err;
        }
    }
    json effect(const Effect& f) {
        json j{{"field", f.field}, {"kind", f.kind},   {"class", effect_class_name(f.cls)}, {"codename", f.codename},
               {"model", f.model}, {"sound", f.sound}, {"guid", hex(f.guid)},              {"source", f.source},
               {"via", f.via},     {"group", f.group}, {"ei_name", f.ei_name},             {"count", f.count}, {"on_target", f.on_target}};
        json prov = json::array();  // G1-T1: where the link comes from, the dat first
        if (f.source != "arcdps") prov.push_back("native");
        for (const std::string& o : f.provenance)
            if (std::find(prov.begin(), prov.end(), o) == prov.end()) prov.push_back(o);
        if (prov.empty()) prov.push_back(kProvenanceArcdps);  // source "arcdps" with no recorded origin
        j["provenance"] = prov;
        if (f.ground)
            j["ground"] = {{"uses", f.ground}, {"scale", f.scale}, {"duration_ms", f.duration_ms},
                           {"offset", {f.offset[0], f.offset[1], f.offset[2]}}};
        if (f.attach_token || f.clip_token) {
            // token64s as hex strings (JSON readers lose 64-bit integers): the Unity importer matches
            // the clip by re-tokenizing the model's clip names (the digit suffix is in the top nibble)
            char t[2][17];
            std::snprintf(t[0], sizeof t[0], "%016llx", static_cast<unsigned long long>(f.attach_token));
            std::snprintf(t[1], sizeof t[1], "%016llx", static_cast<unsigned long long>(f.clip_token));
            j["attach"] = f.attach;
            j["attach_token"] = t[0];
            j["clip"] = f.clip;
            j["clip_token"] = t[1];
        }
        if (f.decal[0] > 0 && f.decal[1] > 0) j["decal"] = {f.decal[0], f.decal[1], f.decal[2]};
        else if (f.model) {
            const std::array<float, 2> range = f.size.range();
            j["size"] = {{"usual", tidy(f.size.at())}, {"least", tidy(range[0])}, {"most", tidy(range[1])},
                         {"smallest", tidy(f.size.smallest)}, {"largest", tidy(f.size.largest)},
                         {"grows_with_body", f.size.with_body}, {"grows_with_distance", f.size.by_distance}};
            j["speed"] = tidy(f.speed);
        }
        if (f.delay_ms) j["delay_ms"] = f.delay_ms;
        add_files(j, f.model, f.sound);
        return j;
    }
    json asset(const Asset& a) {
        json j{{"field", a.field}, {"type", a.type},   {"data_id", a.data_id},
               {"codename", a.codename}, {"model", a.model}, {"sound", a.sound}};
        if (a.anim_set) j["anim_set"] = a.anim_set;
        add_files(j, a.model, a.sound);
        return j;
    }
    // <base>skills/<id>-<slug>/skill.json (base "" or "<spec>/"); returns the index row.
    json skill(const SkillEntry& e, const std::string& base, const std::map<uint32_t, json>* api) {
        const std::string folder = base + "skills/" + std::to_string(e.id) + "-" + slug(e.label.empty() ? e.codename : e.label);
        json fx = json::array(), as = json::array();
        for (const Effect& f : e.links.effects) fx.push_back(effect(f));
        for (const Asset& a : e.links.assets) as.push_back(asset(a));
        json sj{{"id", e.id},
                {"label", e.label},
                {"codename", e.codename},
                {"bundle_item", e.bundle_item},
                {"bundle_slot", e.bundle_slot},
                {"effects", fx},
                {"assets", as},
                {"related_skills", e.links.related_skills},
                {"applies", e.links.applies}};
        if (api)
            if (auto it = api->find(e.id); it != api->end()) sj["api"] = it->second;
        write_json(out / folder / "skill.json", sj);
        ++rep.skills;
        return {{"id", e.id}, {"label", e.label}, {"folder", folder}};
    }
    void unlinked(const std::vector<Effect>& v) {
        json ul = json::array();
        for (const Effect& f : v) ul.push_back(effect(f));
        write_json(out / "unlinked" / "unlinked.json", json{{"effects", ul}});
    }
};

}  // namespace

ExportReport export_skill_set(const SkillSet& set, const fs::path& out, const ModelExporter& exporter,
                              const SoundExporter& sounds, const std::map<uint32_t, json>* api) {
    ExportReport rep;
    Writer w{out, exporter, sounds, rep, {}, {}};
    json index{{"skill_namespace", set.skill_namespace}, {"effect_namespace", set.effect_namespace},
               {"skills", json::array()}};
    for (const SkillEntry& e : set.skills) index["skills"].push_back(w.skill(e, "", api));
    w.unlinked(set.unlinked);
    write_json(out / "skill_set.json", index);
    return rep;
}

ExportReport export_profession(const ProfessionSet& prof, const fs::path& out, const ModelExporter& exporter,
                               const SoundExporter& sounds, const std::map<uint32_t, json>& api) {
    ExportReport rep;
    Writer w{out, exporter, sounds, rep, {}, {}};
    json specs = json::array();
    for (size_t i = 0; i < prof.sets.size() && i < prof.specs.size(); ++i) {
        const SpecSeeds& sp = prof.specs[i];
        const SkillSet& set = prof.sets[i];
        const std::string base = slug(sp.name.empty() ? "spec-" + std::to_string(sp.id) : sp.name) + "/";
        json skills = json::array();
        for (const SkillEntry& e : set.skills) skills.push_back(w.skill(e, base, &api));
        specs.push_back({{"id", sp.id}, {"name", sp.name}, {"elite", sp.elite},
                         {"skill_namespace", set.skill_namespace}, {"skills", skills}});
    }
    w.unlinked(prof.unlinked);
    write_json(out / "profession.json", json{{"name", prof.name}, {"effect_namespaces", prof.effect_namespaces},
                                              {"specs", specs}, {"unlinked", "unlinked/unlinked.json"}});
    return rep;
}

// ---- G1-T1 (2026-12-04): native first, log pairings optional (off / validate / apply) ----

std::string guid_hex(const Guid& g) {
    static const char* d = "0123456789abcdef";
    std::string s;
    for (uint8_t b : g) {
        s += d[b >> 4];
        s += d[b & 15];
    }
    return s;
}

std::optional<Guid> parse_guid_hex(const std::string& s) {
    if (s.size() != 32) return std::nullopt;
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    Guid g{};
    for (size_t i = 0; i < 16; ++i) {
        const int hi = nib(s[2 * i]), lo = nib(s[2 * i + 1]);
        if (hi < 0 || lo < 0) return std::nullopt;
        g[i] = static_cast<uint8_t>(hi * 16 + lo);
    }
    return g;
}

PairingsMode parse_pairings_mode(const std::string& s) {
    if (s == "off") return PairingsMode::Off;
    if (s == "validate") return PairingsMode::Validate;
    if (s == "apply") return PairingsMode::Apply;
    throw std::invalid_argument("--pairings must be off, validate or apply (got '" + s + "')");
}

json pairing_to_json(const Pairing& p) {
    json j{{"skill", p.skill_id}, {"name", p.skill_name}, {"count", p.count},
           {"guid", guid_hex(p.effect)}, {"on_other", p.on_other}};
    if (p.ground)
        j["ground"] = {{"uses", p.ground}, {"scale", p.scale}, {"duration_ms", p.duration_ms},
                       {"offset", {p.offset_right, p.offset_forward, p.offset_up}}};
    return j;
}

namespace {

std::string path_u8(const fs::path& p) {
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

[[noreturn]] void table_error(const std::string& where, const std::string& what) {
    throw std::runtime_error("pairings file: " + where + ": " + what);
}

// R1: an integer in 0..2^32-1, checked before it is converted (4294967297 must not become 1, -1 not 2^32-1).
uint32_t table_u32(const json& v, const std::string& where, const std::string& field) {
    if (!v.is_number_integer()) table_error(where, "\"" + field + "\" must be an integer, got " + v.dump());
    if (v.is_number_unsigned()) {
        if (v.get<uint64_t>() > std::numeric_limits<uint32_t>::max())
            table_error(where, "\"" + field + "\" is out of range (0..4294967295): " + v.dump());
        return static_cast<uint32_t>(v.get<uint64_t>());
    }
    const int64_t x = v.get<int64_t>();
    if (x < 0) table_error(where, "\"" + field + "\" must not be negative: " + v.dump());
    if (x > static_cast<int64_t>(std::numeric_limits<uint32_t>::max()))
        table_error(where, "\"" + field + "\" is out of range (0..4294967295): " + v.dump());
    return static_cast<uint32_t>(x);
}

// A number that is finite and stays finite as a float.
float table_float(const json& v, const std::string& where, const std::string& field) {
    if (!v.is_number()) table_error(where, "\"" + field + "\" must be a number, got " + v.dump());
    const double d = v.get<double>();
    if (!std::isfinite(d) || std::fabs(d) > static_cast<double>(std::numeric_limits<float>::max()))
        table_error(where, "\"" + field + "\" must be a finite number (as a float), got " + v.dump());
    return static_cast<float>(d);
}

// A log_names key: a complete decimal skill id.
uint32_t table_id_key(const std::string& k) {
    if (k.empty() || k.size() > 10 || k.find_first_not_of("0123456789") != std::string::npos)
        table_error("log_names", "key \"" + k + "\" is not a decimal skill id");
    const uint64_t x = std::stoull(k);
    if (x > std::numeric_limits<uint32_t>::max()) table_error("log_names", "key \"" + k + "\" is out of range");
    return static_cast<uint32_t>(x);
}

const json* member(const json& o, const char* key) {
    auto it = o.find(key);
    return it == o.end() ? nullptr : &*it;
}

}  // namespace

PairingsInput pairings_from_json(const json& j) {
    PairingsInput in;
    in.origin = kProvenancePairingsFile;
    in.log_effects_complete = false;  // until the table carries its observed set
    const json* rows = &j;
    if (j.is_object()) {
        rows = member(j, "pairs");
        if (!rows || !rows->is_array()) throw std::runtime_error("pairings file: no \"pairs\" array");
        if (const json* ln = member(j, "log_names")) {
            if (!ln->is_object()) table_error("log_names", "must be an object {\"<skill id>\": name}");
            for (const auto& [id, name] : ln->items()) {
                const uint32_t sk = table_id_key(id);
                if (!name.is_string()) table_error("log_names", "the name of skill " + id + " must be a string");
                in.log_names[sk] = name.get<std::string>();
            }
        }
        if (const json* ob = member(j, "observed_effects")) {  // R1: the logs' whole GUID set, paired or not
            if (!ob->is_array()) table_error("observed_effects", "must be an array of 32-hex GUIDs");
            for (const json& g : *ob) {
                const std::optional<Guid> x = g.is_string() ? parse_guid_hex(g.get<std::string>()) : std::nullopt;
                if (!x) table_error("observed_effects", "bad guid " + g.dump());
                in.log_effects.insert(*x);
            }
            in.log_effects_complete = true;
        }
    } else if (!j.is_array()) {
        throw std::runtime_error("pairings file: expected evtc-pairs output or an array of pairs");
    }
    for (size_t i = 0; i < rows->size(); ++i) {
        const json& r = (*rows)[i];
        const std::string row = "pair " + std::to_string(i);
        if (!r.is_object()) table_error(row, "must be an object");
        const json* sk = member(r, "skill");
        if (!sk) table_error(row, "has no \"skill\" id");
        Pairing p;
        p.skill_id = table_u32(*sk, row, "skill");
        const std::string at = row + " (skill " + std::to_string(p.skill_id) + ")";
        const json* gd = member(r, "guid");
        if (!gd) table_error(at, "has no \"guid\" (a table from before 2026-12-04: rerun evtc-pairs to regenerate it)");
        const std::optional<Guid> g = gd->is_string() ? parse_guid_hex(gd->get<std::string>()) : std::nullopt;
        if (!g) table_error(at, "bad guid " + gd->dump());
        p.effect = *g;
        if (const json* nm = member(r, "name")) {
            if (!nm->is_string()) table_error(at, "\"name\" must be a string");
            p.skill_name = nm->get<std::string>();
        }
        const json* ct = member(r, "count");
        if (!ct) table_error(at, "has no \"count\"");
        p.count = table_u32(*ct, at, "count");
        if (p.count == 0) table_error(at, "\"count\" must be at least 1");
        if (const json* oo = member(r, "on_other")) {
            p.on_other = table_u32(*oo, at, "on_other");
            if (p.on_other > p.count)
                table_error(at, "\"on_other\" (" + std::to_string(p.on_other) + ") exceeds \"count\" (" + std::to_string(p.count) + ")");
        }
        if (const json* gr = member(r, "ground")) {
            const std::string gw = at + " ground";
            if (!gr->is_object()) table_error(gw, "must be an object {uses, scale, duration_ms, offset}");
            for (const char* k : {"uses", "scale", "duration_ms", "offset"})
                if (!member(*gr, k)) table_error(gw, std::string("has no \"") + k + "\"");
            p.ground = table_u32((*gr)["uses"], gw, "uses");
            if (p.ground == 0 || p.ground > p.count)
                table_error(gw, "\"uses\" (" + std::to_string(p.ground) + ") must be 1..count (" + std::to_string(p.count) + ")");
            p.scale = table_float((*gr)["scale"], gw, "scale");
            p.duration_ms = table_u32((*gr)["duration_ms"], gw, "duration_ms");
            const json& of = (*gr)["offset"];
            if (!of.is_array() || of.size() != 3) table_error(gw, "\"offset\" must be [right, forward, up], got " + of.dump());
            p.offset_right = table_float(of[0], gw, "offset[0]");
            p.offset_forward = table_float(of[1], gw, "offset[1]");
            p.offset_up = table_float(of[2], gw, "offset[2]");
        }
        // R3: one use is an agent effect (on_other) or a ground effect, never both (pair_effects counts
        // statechange 62 and 60 apart), so together they fit in count. 64-bit: the sum must not wrap.
        if (uint64_t{p.on_other} + p.ground > p.count)
            table_error(at, "\"on_other\" (" + std::to_string(p.on_other) + ") + ground \"uses\" (" +
                                std::to_string(p.ground) + ") exceed \"count\" (" + std::to_string(p.count) +
                                "): a use is on another agent or on the ground, not both");
        in.pairs.push_back(std::move(p));
    }
    // R3: a complete observed set holds every GUID the logs saw, the paired ones too (evtc-pairs fills both
    // from the same IDTOGUID events). A table without the set keeps the legacy, pairs-only path.
    if (in.log_effects_complete)
        for (size_t i = 0; i < in.pairs.size(); ++i)
            if (!in.log_effects.count(in.pairs[i].effect))
                table_error("pair " + std::to_string(i) + " (skill " + std::to_string(in.pairs[i].skill_id) + ")",
                            "guid " + guid_hex(in.pairs[i].effect) + " is not in \"observed_effects\"");
    return in;
}

json pairings_table(const PairingsInput& in, const std::vector<const SkillSet*>& sets,
                    const std::map<Guid, std::pair<size_t, const cntc::Object*>>& index, const cntc::PackSet& s,
                    const ContainerOf& container, const std::map<Guid, std::string>& ei) {
    json rows = json::array();
    for (const Pairing& p : in.pairs) {
        json j = pairing_to_json(p);  // skill, name, count, guid, on_other, ground: what pairings_from_json reads
        if (auto it = index.find(p.effect); it != index.end()) {
            const Effect f = read_effect(s, it->second.first, *it->second.second, container);
            j["codename"] = f.codename;
            j["model"] = f.model;
        }
        if (auto n = ei.find(p.effect); n != ei.end()) j["ei_name"] = n->second;
        rows.push_back(std::move(j));
    }
    // The logs' names for the sets' skills (labels where the API has none), so a stored table labels
    // skills as the logs do.
    json names = json::object();
    for (const SkillSet* set : sets)
        for (const SkillEntry& e : set->skills)
            if (auto n = in.log_names.find(e.id); n != in.log_names.end()) names[std::to_string(e.id)] = n->second;
    json observed = json::array();  // R1: validate from the table sees the unpaired GUIDs too
    for (const Guid& g : in.log_effects) observed.push_back(guid_hex(g));
    return json{{"ok", true}, {"pairs", rows}, {"log_names", names}, {"observed_effects", observed}};
}

PairingsInput read_pairings_file(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) throw std::runtime_error("cannot read " + path_u8(p));
    const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (text.size() >= 2 && (static_cast<uint8_t>(text[0]) == 0xFF || static_cast<uint8_t>(text[0]) == 0xFE))
        throw std::runtime_error(path_u8(p) + " is UTF-16 (PowerShell's > redirect); write it with evtc-pairs --out FILE");
    json j;
    try {
        j = json::parse(text);
    } catch (const json::parse_error& ex) {
        throw std::runtime_error(path_u8(p) + " is not JSON: " + ex.what());
    }
    return pairings_from_json(j);
}

PairingsPlan plan_pairings(const std::optional<std::string>& pairings, bool logs, bool file) {
    if (logs && file) throw std::invalid_argument("give --logs or --pairings-file, not both");
    PairingsPlan plan;
    plan.mode = pairings ? parse_pairings_mode(*pairings) : (logs || file) ? PairingsMode::Apply : PairingsMode::Off;
    if (plan.mode == PairingsMode::Off) {
        plan.ignored = logs || file;
        return plan;
    }
    if (!logs && !file) throw std::invalid_argument("--pairings validate|apply needs --logs DIR or --pairings-file FILE");
    plan.read_logs = logs;
    plan.read_file = file;
    return plan;
}

void detail::write_json_atomic(const fs::path& p, const json& j, const AtomicWriteOptions& o) {
    write_bytes_atomic(p, j.dump(2), o);
}

// C2 item 3: published through the shared writer (core/write_atomic.h), which holds the temp file
// exclusively from creation to rename and keeps this writer's waits (replace_budget) and its fast
// refusal of a read-only, directory or ACL-denied destination.
void detail::write_bytes_atomic(const fs::path& p, std::string_view data, const AtomicWriteOptions& o) {
    if (p.has_parent_path()) fs::create_directories(p.parent_path());
    core::WriteAtomicOptions w;
    w.replace_budget = o.replace_budget;
    w.before_replace = o.staged;
    std::string error;
    if (!core::write_atomic(p, data, error, w)) throw std::runtime_error(error);
}

void write_json_atomic(const fs::path& p, const json& j) { detail::write_json_atomic(p, j, {}); }
void write_bytes_atomic(const fs::path& p, std::string_view data) { detail::write_bytes_atomic(p, data, {}); }

json detail::write_cntc_dump(const fs::path& dir, const std::function<bool(CntcDumpPack&)>& next,
                             const AtomicWriteOptions& o) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) throw std::runtime_error("cannot create " + path_u8(dir) + ": " + ec.message());
    // The old generation's manifest goes first: from here until the new one is published the folder has
    // none, so a failed dump cannot leave an old manifest describing a mix of old and new packs.
    const fs::path mpath = dir / "cntc_manifest.json";
    const fs::file_status st = fs::symlink_status(mpath, ec);
    if (!ec && st.type() != fs::file_type::not_found) {
        if (st.type() != fs::file_type::regular)
            throw std::runtime_error("cannot replace " + path_u8(mpath) + ": not a regular file");
        if (!fs::remove(mpath, ec) || ec)
            throw std::runtime_error("cannot remove the previous " + path_u8(mpath) +
                                     (ec ? ": " + ec.message() : std::string()));
    }
    json packs = json::array();
    CntcDumpPack pk;
    while (next(pk)) {
        const fs::path out = dir / ("cntc_" + std::to_string(pk.base_id) + ".bin");
        write_bytes_atomic(out, std::string_view(reinterpret_cast<const char*>(pk.bytes.data()), pk.bytes.size()), o);
        packs.push_back({{"baseId", pk.base_id}, {"fileId", pk.file_id}, {"bytes", pk.bytes.size()}});
        pk = CntcDumpPack{};
    }
    json manifest{{"ok", true}, {"packs", std::move(packs)}};
    write_bytes_atomic(mpath, manifest.dump(1) + "\n", o);
    return manifest;
}

json write_cntc_dump(const fs::path& dir, const std::function<bool(CntcDumpPack&)>& next) {
    return detail::write_cntc_dump(dir, next, {});
}

json validate_pairings(const std::vector<const SkillSet*>& sets, const PairingsInput& in,
                       const std::map<Guid, std::pair<size_t, const cntc::Object*>>& index, const cntc::PackSet& s,
                       const ContainerOf& container, const std::map<Guid, std::string>& ei, const NativeOwners* dat_owners) {
    // The export's native state: each skill's effect rows (the coverage denominator), and which skills reach
    // each GUID (SkillLinks::reached: roots, nested compounds and leaves, the walk native_owners uses too).
    std::map<uint32_t, std::vector<const Effect*>> native;
    NativeOwners scoped;
    std::set<std::pair<uint32_t, Guid>> links;
    std::set<uint32_t> in_set;
    for (const SkillSet* set : sets)
        for (const SkillEntry& e : set->skills) {
            in_set.insert(e.id);
            for (const Guid& g : e.links.reached) scoped[g].insert(e.id);
            for (const Effect& f : e.links.effects) {
                if (f.source == "arcdps") continue;  // only the dat's own links
                native[e.id].push_back(&f);
                links.insert({e.id, f.guid});
            }
        }
    // Skills linking `g` natively: the export's, plus the whole dat's when known.
    auto owners_of = [&](const Guid& g) {
        std::set<uint32_t> o;
        if (auto it = scoped.find(g); it != scoped.end()) o = it->second;
        if (dat_owners)
            if (auto it = dat_owners->find(g); it != dat_owners->end()) o.insert(it->second.begin(), it->second.end());
        return o;
    };

    size_t agrees = 0, conflicts = 0, out_of_scope = 0, log_only = 0;
    std::set<std::pair<uint32_t, Guid>> confirmed;
    std::set<uint32_t> logged_skills;
    std::set<Guid> paired;
    std::map<Guid, std::set<uint32_t>> missing;  // GUID the dat lacks -> skills pairings give it
    json rows = json::array();
    for (const Pairing& p : in.pairs) {
        paired.insert(p.effect);
        json row{{"skill", p.skill_id}, {"name", p.skill_name}, {"guid", guid_hex(p.effect)}, {"count", p.count},
                 {"in_set", in_set.count(p.skill_id) > 0}};
        std::set<Guid> leaves;
        auto at = index.find(p.effect);
        row["in_dat"] = at != index.end();
        if (at != index.end()) {
            const Effect self = read_effect(s, at->second.first, *at->second.second, container);
            row["codename"] = self.codename;
            row["model"] = self.model;
            for (const Effect& leaf : expand_effect(s, at->second.first, *at->second.second, container))
                leaves.insert(leaf.guid);
        } else {
            missing[p.effect].insert(p.skill_id);
        }
        if (auto n = ei.find(p.effect); n != ei.end()) row["ei_name"] = n->second;
        // R3: the skills whose effect graph reaches the logged GUID itself (as a root or a nested compound
        // or leaf). Owning a compound's leaves through other links never makes the compound a skill's: a
        // compound no skill reaches is log-only.
        const std::set<uint32_t> linkers = owners_of(p.effect);
        const bool agree = linkers.count(p.skill_id) > 0;
        std::set<uint32_t> others, outside;
        for (uint32_t sk : linkers)
            if (sk != p.skill_id) (in_set.count(sk) ? others : outside).insert(sk);
        const char* cls = agree             ? "agrees"
                          : !others.empty()  ? "conflicts"
                          : !outside.empty() ? "out-of-scope"
                                             : "log-only";
        (agree ? agrees : !others.empty() ? conflicts : !outside.empty() ? out_of_scope : log_only)++;
        row["class"] = cls;
        std::set<uint32_t> all_others = others;
        all_others.insert(outside.begin(), outside.end());
        row["native_skills"] = all_others;      // the other skills that link it natively
        row["out_of_scope_skills"] = outside;   // of those, the ones outside the export
        if (in_set.count(p.skill_id)) logged_skills.insert(p.skill_id);
        if (agree)  // the export's links this pairing confirms: the effect itself, or a leaf of it
            if (auto nv = native.find(p.skill_id); nv != native.end())
                for (const Effect* f : nv->second)
                    if (f->guid == p.effect || leaves.count(f->guid) || (!f->group.empty() && f->group_guid == p.effect))
                        confirmed.insert({p.skill_id, f->guid});
        rows.push_back(std::move(row));
    }
    json unpaired = json::array();
    for (const Guid& x : in.log_effects) {
        if (!index.count(x)) missing[x];
        if (paired.count(x)) continue;
        json u{{"guid", guid_hex(x)}, {"in_dat", index.count(x) > 0}};
        if (auto n = ei.find(x); n != ei.end()) u["ei_name"] = n->second;
        unpaired.push_back(std::move(u));
    }
    size_t logged_links = 0;
    for (const auto& [sk, gd] : links)
        if (logged_skills.count(sk)) ++logged_links;
    auto share = [](size_t n, size_t d) { return d ? static_cast<double>(n) / static_cast<double>(d) : 0.0; };
    json miss = json::array();
    for (const auto& [x, skills] : missing) {
        json m{{"guid", guid_hex(x)}, {"paired_skills", skills}};
        if (auto n = ei.find(x); n != ei.end()) m["ei_name"] = n->second;
        miss.push_back(std::move(m));
    }
    json warnings = json::array();
    if (!in.log_effects_complete)
        warnings.push_back("incomplete coverage: the pairing table holds pairs only (no \"observed_effects\": evtc-pairs "
                           "before 2026-12-04, or a bare array), so missing_from_dat and unpaired_log_effects lack every "
                           "GUID the logs saw without a pairing; regenerate it with evtc-pairs --out FILE");
    if (!dat_owners)
        warnings.push_back("scope: only the export's skills were checked for native links, so log-only may include "
                           "effects that skills outside the export link");
    json summary{{"pairings", in.pairs.size()},
                 {"agrees", agrees},
                 {"conflicts", conflicts},
                 {"out_of_scope", out_of_scope},
                 {"log_only", log_only},
                 {"scope", {{"export_skills", in_set.size()}, {"owners", dat_owners ? "dat" : "export"}}},
                 {"native_links", links.size()},
                 {"native_links_confirmed", confirmed.size()},
                 {"confirmed_share", share(confirmed.size(), links.size())},
                 {"native_links_of_logged_skills", logged_links},
                 {"confirmed_share_of_logged_skills", share(confirmed.size(), logged_links)},
                 {"log_effects", in.log_effects.size()},
                 {"log_effects_complete", in.log_effects_complete},
                 {"unpaired_log_effects", unpaired.size()},
                 {"missing_from_dat", miss.size()}};
    return json{{"schema", 2},          {"origin", in.origin},          {"summary", summary},
                {"pairings", rows},     {"missing_from_dat", miss},     {"unpaired_log_effects", unpaired},
                {"warnings", warnings}};
}

namespace {
std::map<uint32_t, std::string> names_for(PairingsMode mode, const PairingsInput& in,
                                          const std::map<uint32_t, std::string>& api_names) {
    if (mode != PairingsMode::Apply) return api_names;  // off / validate: no log name reaches a label
    std::map<uint32_t, std::string> names = in.log_names;
    for (const auto& [id, n] : api_names)
        if (!n.empty()) names[id] = n;
    return names;
}
}  // namespace

json resolve_pairings(SkillSet& set, PairingsMode mode, const PairingsInput& in,
                      const std::map<Guid, std::pair<size_t, const cntc::Object*>>& index, const cntc::PackSet& s,
                      const ContainerOf& container, const std::map<uint32_t, std::string>& api_names,
                      const std::map<Guid, std::string>& ei, const NativeOwners* dat_owners) {
    json report = nullptr;
    if (mode == PairingsMode::Validate) report = validate_pairings({&set}, in, index, s, container, ei, dat_owners);
    const std::vector<Pairing> none;
    apply_pairings(set, mode == PairingsMode::Apply ? in.pairs : none, index, s, container, names_for(mode, in, api_names),
                   ei, in.origin);
    return report;
}

json resolve_pairings(ProfessionSet& prof, PairingsMode mode, const PairingsInput& in,
                      const std::map<Guid, std::pair<size_t, const cntc::Object*>>& index, const cntc::PackSet& s,
                      const ContainerOf& container, const std::map<uint32_t, std::string>& api_names,
                      const std::map<Guid, std::string>& ei, const NativeOwners* dat_owners) {
    json report = nullptr;
    if (mode == PairingsMode::Validate) {
        std::vector<const SkillSet*> sets;
        for (const SkillSet& set : prof.sets) sets.push_back(&set);
        report = validate_pairings(sets, in, index, s, container, ei, dat_owners);
    }
    const std::vector<Pairing> none;
    apply_pairings(prof, mode == PairingsMode::Apply ? in.pairs : none, index, s, container, names_for(mode, in, api_names),
                   ei, in.origin);
    return report;
}

}  // namespace castlemist::skillfx
