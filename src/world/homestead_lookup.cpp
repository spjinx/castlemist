/// @file
/// @brief A homestead layout's map and models (world/homestead_lookup.h).

#include "castlemist/world/homestead_lookup.h"

#include "castlemist/format/content_map.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/world/dat_read.h"

#include <cstring>
#include <fstream>
#include <map>
#include <string_view>
#include <tuple>

namespace castlemist::world {
namespace {

std::string utf8(const std::filesystem::path& p) {
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

/// What a stand holds, by the game's ids. Null for a sign.
nlohmann::json held_json(const look::StandPayload& s) {
    using nlohmann::json;
    if (s.kind == look::StandKind::Weapon) return {{"kind", "weapon"}, {"skin", s.weapon}};
    if (s.kind != look::StandKind::Armor) return nullptr;
    json skins = json::object(), dyes = json::object();
    for (size_t i = 0; i < look::kStandSlots.size(); ++i)
        if (s.skins[i]) {
            skins[look::kStandSlots[i]] = s.skins[i];
            dyes[look::kStandSlots[i]] = s.dyes[i];
        }
    const look::StandPose pose = look::stand_pose(s.pose);
    return {{"kind", "figure"}, {"race", s.look.race()}, {"gender", s.look.gender()}, {"height", s.look.height()},
            {"look", s.look.bytes}, {"pose", pose.name}, {"clip", pose.clip}, {"skins", skins}, {"dyes", dyes}};
}

} // namespace

HomesteadFile homestead_file_kind(const std::vector<uint8_t>& b) {
    if (b.size() < 12 || b[0] != 'P' || b[1] != 'F') return HomesteadFile::Other;
    if (std::memcmp(b.data() + 8, "mapc", 4) == 0) return HomesteadFile::Map;
    if (std::memcmp(b.data() + 8, "MODL", 4) != 0) return HomesteadFile::Other;
    // The chunks: a name, then how many bytes follow that size field.
    size_t at = static_cast<size_t>(b[6]) | static_cast<size_t>(b[7]) << 8;
    while (at + 8 <= b.size()) {
        if (std::memcmp(b.data() + at, "GEOM", 4) == 0) return HomesteadFile::Model;
        uint32_t size = 0;
        std::memcpy(&size, b.data() + at + 4, 4);
        at += 8 + static_cast<size_t>(size);
    }
    return HomesteadFile::BareModel;
}

uint32_t pick_homestead_model(const std::vector<uint32_t>& files, const std::function<HomesteadFile(uint32_t)>& kind_of) {
    uint32_t bare = 0;
    for (uint32_t f : files) {
        const HomesteadFile k = kind_of(f);
        if (k == HomesteadFile::Model) return f;
        if (k == HomesteadFile::BareModel && bare == 0) bare = f;
    }
    return bare;
}

bool read_homestead_plan(const std::filesystem::path& path, HomesteadPlan& plan, std::string& err) {
    plan = {};
    plan.name = utf8(path.stem());
    plan.source = utf8(path.filename());
    return read_homestead_file(path, plan.layout, err, &plan.warnings);
}

cschema::DecorationTable read_decoration_table(Gw2Dat& dat) {
    try {
        return cschema::read_decorations([&](uint32_t file) { return read_file_bytes(dat, file).value_or(std::vector<uint8_t>()); });
    } catch (const DatIoError&) {
        throw;
    } catch (const std::exception& e) {
        cschema::DecorationTable none;
        none.error = e.what();
        return none;
    }
}

bool is_guild_hall_layout(const HomesteadLayout& layout, const cschema::DecorationTable& table) {
    if (layout.type != kLayoutAny) return layout.type == kLayoutGuildHall;
    size_t home = 0, guild = 0;
    for (const HomesteadProp& p : layout.props) {
        home += table.find(false, p.decoration) != nullptr;
        guild += table.find(true, p.decoration) != nullptr;
    }
    return guild > home;
}

void resolve_homestead(Gw2Dat& dat, HomesteadPlan& plan) {
    const auto kind_of = [&](uint32_t file) {
        try {
            const auto bytes = read_file_bytes(dat, file);
            return bytes ? homestead_file_kind(*bytes) : HomesteadFile::Other;
        } catch (const DatIoError&) {
            throw;
        } catch (const std::exception&) {
            return HomesteadFile::Other;   // this one does not decompress
        }
    };
    plan.mapFileId = 0;
    if (plan.layout.mapId)
        for (uint32_t f : cmap::resolve_all(kContentTypeMap, plan.layout.mapId))
            if (kind_of(f) == HomesteadFile::Map) {
                plan.mapFileId = f;
                break;
            }
    const cschema::DecorationTable table = read_decoration_table(dat);
    plan.guildHall = is_guild_hall_layout(plan.layout, table);
    for (const HomesteadProp& p : plan.layout.props) {
        const auto [it, fresh] = plan.models.try_emplace(p.decoration, 0);
        if (!fresh) continue;
        if (const cschema::Decoration* d = table.find(plan.guildHall, p.decoration)) {
            it->second = d->model;
            plan.pieces.emplace(p.decoration, *d);
        } else if (table.empty() && !plan.guildHall) {
            it->second = pick_homestead_model(cmap::resolve_all(kContentTypeDecoration, p.decoration), kind_of);
        }
    }
    find_stands(plan);
}

size_t play_pieces(const HomesteadPlan& plan, size_t firstProp, WorldScene& scene) {
    size_t at = firstProp, playing = 0;
    for (const HomesteadProp& p : plan.layout.props) {   // as append_homestead: the same order, those without a model skipped
        if (plan.model_of(p.decoration) == 0) continue;
        const size_t prop = at++;
        const auto piece = plan.pieces.find(p.decoration);
        if (prop >= scene.props.size() || piece == plan.pieces.end()) continue;
        scene.props[prop].sound = piece->second.sound;
        if (piece->second.clip == 0) continue;
        scene.props[prop].animSequence = piece->second.clip;
        ++playing;
    }
    return playing;
}

void find_stands(HomesteadPlan& plan) {
    plan.stands.clear();
    plan.standOf.assign(plan.layout.props.size(), -1);
    std::map<std::tuple<uint32_t, int, std::string_view>, int32_t> seen;   // -1: nothing to show
    size_t more = 0;
    for (size_t i = 0; i < plan.layout.props.size(); ++i) {
        const HomesteadProp& p = plan.layout.props[i];
        const uint32_t model = plan.model_of(p.decoration);
        if (p.payloadType < 2 || model == 0) continue;
        const auto [it, fresh] = seen.try_emplace({model, p.payloadType, p.payload}, -1);
        if (fresh) {
            HomesteadStand s{look::read_stand_payload(p.payloadType, p.payloadVersion, p.payload), model, p.payload};
            if (s.payload.shows() && plan.stands.size() >= kMostStands) ++more;
            else if (s.payload.shows()) {
                it->second = static_cast<int32_t>(plan.stands.size());
                plan.stands.push_back(std::move(s));
            }
        }
        plan.standOf[i] = it->second;
    }
    if (more)
        plan.warnings.push_back("homestead: more than " + std::to_string(kMostStands) + " different figures and weapons; " +
                                std::to_string(more) + " are not shown");
}

size_t place_stands(const HomesteadPlan& plan, size_t firstProp, WorldScene& scene) {
    const uint32_t firstModel = static_cast<uint32_t>(scene.models.size());
    for (size_t s = 0; s < plan.stands.size(); ++s) scene.models.push_back(PropModel{0, 0, static_cast<int32_t>(s)});
    size_t at = firstProp, added = 0;
    for (size_t i = 0; i < plan.layout.props.size(); ++i) {   // as append_homestead: the same order, those without a model skipped
        if (plan.model_of(plan.layout.props[i].decoration) == 0) continue;
        const size_t stand = at++;
        if (i >= plan.standOf.size() || plan.standOf[i] < 0 || stand >= scene.props.size()) continue;
        PropInstance held = scene.props[stand];
        held.model = firstModel + static_cast<uint32_t>(plan.standOf[i]);
        held.on = static_cast<uint32_t>(stand);
        scene.props.push_back(std::move(held));
        ++added;
    }
    return added;
}

HomesteadReport place_homestead(const HomesteadPlan& plan, WorldScene& scene) {
    const auto model_of = [&](uint32_t d) { return plan.model_of(d); };
    for (const std::string& w : plan.warnings) scene.warnings.push_back(w);
    append_homestead(plan.layout, model_of, scene, kHomesteadGroup, &scene.warnings);
    return homestead_report(plan.layout, model_of);
}

nlohmann::json homestead_json(const HomesteadPlan& plan, uint32_t mapFileId, size_t firstProp, bool layerOnly,
                              const std::string& name) {
    using nlohmann::json;
    json props = json::array();
    size_t k = firstProp;
    for (const HomesteadProp& h : plan.layout.props) {   // append_homestead keeps the order and skips those without a model
        const uint32_t model = plan.model_of(h.decoration);
        if (model == 0) continue;
        json p{{"prop", k++}, {"decoration", h.decoration}, {"model", model}, {"name", h.name}};
        if (!h.payload.empty()) {
            p["payload"] = h.payload;
            p["payloadType"] = h.payloadType;
            if (const json held = held_json(look::read_stand_payload(h.payloadType, h.payloadVersion, h.payload)); !held.is_null())
                p["holds"] = held;
        }
        props.push_back(std::move(p));
    }
    std::vector<std::string> warnings = plan.warnings;
    for (const HomesteadReport::Missing& m : homestead_report(plan.layout, [&](uint32_t d) { return plan.model_of(d); }).missing)
        warnings.push_back("homestead: decoration " + std::to_string(m.decoration) + " (" + m.name + ") has no model; " +
                           std::to_string(m.count) + " not placed");
    return {{"format", "castlemist-homestead"}, {"version", 1}, {"source", plan.source},
            {"name", name.empty() ? plan.name : name}, {"mapFileId", mapFileId}, {"apiMapId", plan.layout.mapId},
            {"mapName", plan.layout.mapName}, {"layerOnly", layerOnly}, {"props", std::move(props)}, {"warnings", warnings}};
}

void cut_homestead_json(nlohmann::json& j, const std::vector<uint32_t>& propNow) {
    if (!j.is_object()) return;
    nlohmann::json props = nlohmann::json::array();
    for (nlohmann::json& p : j["props"]) {
        const size_t was = p["prop"].get<size_t>();
        if (was >= propNow.size() || propNow[was] == UINT32_MAX) continue;
        p["prop"] = propNow[was];
        props.push_back(std::move(p));
    }
    j["props"] = std::move(props);
}

bool write_homestead_json(const std::string& dir, const nlohmann::json& j) {
    std::ofstream f(std::filesystem::path(std::u8string(dir.begin(), dir.end())) / "homestead.json", std::ios::binary);
    // A name with a broken letter must not cost the export.
    if (f) f << j.dump(1, ' ', false, nlohmann::json::error_handler_t::replace) << "\n";
    return static_cast<bool>(f);
}

} // namespace castlemist::world
