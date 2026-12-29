/// @file
/// @brief A homestead layout's map and models (world/homestead_lookup.h).

#include "castlemist/world/homestead_lookup.h"

#include "castlemist/format/content_map.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/world/dat_read.h"

#include <cstring>
#include <fstream>

namespace castlemist::world {
namespace {

std::string utf8(const std::filesystem::path& p) {
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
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
    for (const HomesteadProp& p : plan.layout.props)
        if (const auto [it, fresh] = plan.models.try_emplace(p.decoration, 0); fresh)
            it->second = pick_homestead_model(cmap::resolve_all(kContentTypeDecoration, p.decoration), kind_of);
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
        if (!h.payload.empty()) p["payload"] = h.payload;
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

bool write_homestead_json(const std::string& dir, const nlohmann::json& j) {
    std::ofstream f(std::filesystem::path(std::u8string(dir.begin(), dir.end())) / "homestead.json", std::ios::binary);
    // A name with a broken letter must not cost the export.
    if (f) f << j.dump(1, ' ', false, nlohmann::json::error_handler_t::replace) << "\n";
    return static_cast<bool>(f);
}

} // namespace castlemist::world
