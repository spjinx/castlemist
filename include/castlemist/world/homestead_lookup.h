/// @file
/// @brief Which map and which models a homestead layout means, read from the game's own content
///        objects: the one lookup the command line, the Map Window and the map exports share.
///
/// The content map (castlemist/format/content_map.h) lists the files of a decoration (type 30: its
/// model and its icon, now and then an animation) and of a map (type 45). Which of those files is the
/// model, or the map, is read off the files themselves. That a map id goes to its file the same way,
/// and that a model with a body goes before one without, follows Ridwan Hidayatullah's homestead
/// preview in the original castlemist (MIT, commits 9fa1bb3 and a58cce7).
/// @ingroup world
#pragma once

#include "castlemist/world/homestead.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <unordered_map>
#include <vector>

struct Gw2Dat;

namespace castlemist::world {

inline constexpr uint32_t kContentTypeDecoration = 30;
inline constexpr uint32_t kContentTypeMap = 45;

enum class HomesteadFile {
    Other,
    Map,         ///< a `mapc` pack file
    BareModel,   ///< a `MODL` without a `GEOM` chunk: particles or sounds only
    Model        ///< a `MODL` with one
};
HomesteadFile homestead_file_kind(const std::vector<uint8_t>& bytes);

/// The model among a decoration's files: the first with a body, else the first MODL; 0 without one.
uint32_t pick_homestead_model(const std::vector<uint32_t>& files, const std::function<HomesteadFile(uint32_t)>& kind_of);

/// A layout with its map and models found.
struct HomesteadPlan {
    std::string name;                                ///< the file's name, without folder and extension
    std::string source;                              ///< the file's name
    HomesteadLayout layout;
    std::vector<std::string> warnings;               ///< the reader's
    uint32_t mapFileId = 0;                          ///< the map file the layout's map id means; 0 when not found
    std::unordered_map<uint32_t, uint32_t> models;   ///< decoration -> model fileId, 0 without one
    uint32_t model_of(uint32_t decoration) const {
        const auto it = models.find(decoration);
        return it == models.end() ? 0 : it->second;
    }
};

/// Reads the layout at @p path into @p plan (its names, layout and warnings). False, with a plain
/// sentence in @p err, as read_homestead_file.
bool read_homestead_plan(const std::filesystem::path& path, HomesteadPlan& plan, std::string& err);

/// Finds the map and every decoration's model. Needs a content map in memory (cmap::built()), which
/// must stay there meanwhile. A file that does not read counts as no model.
void resolve_homestead(Gw2Dat& dat, HomesteadPlan& plan);

/// Places the plan's decorations in @p scene and puts what was left out among its warnings.
HomesteadReport place_homestead(const HomesteadPlan& plan, WorldScene& scene);

/// homestead.json of a map export: each placed decoration by its index in the scene's props, from
/// @p firstProp on (the scene's prop count before place_homestead). @p name "": the plan's own.
nlohmann::json homestead_json(const HomesteadPlan& plan, uint32_t mapFileId, size_t firstProp, bool layerOnly,
                              const std::string& name = {});
/// Writes it into the export folder @p dir (UTF-8).
bool write_homestead_json(const std::string& dir, const nlohmann::json& j);

} // namespace castlemist::world
