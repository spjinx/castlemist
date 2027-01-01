/// @file
/// @brief The Map window's prop list: which models are placed on the open map, as a
///        folder tree of their archive paths, with small pictures, a filter, and a
///        chosen prop that is painted green in the view.
/// @ingroup ui
///
/// The tree (MapPropTree), the order of a prop's placements (map_prop_order), the
/// bounded picture store (MapPropCache) and the picture queue (MapPropPictures) know
/// no window, so tests/test_ui_shell_map_props.cpp drives them without one. The
/// functions at the end talk to the open Map window; the shell's panel
/// (src/shell/shell_map_props.cpp) puts the two together.
///
/// Paths come from the open index (the collision manifest's asset paths): only models
/// the manifest names have one. The others are listed by file id in a group of their
/// own. Foliage is not listed: its thousands of plants are not placed props.
///
/// Everything here is view state: neither the map's data nor an export changes.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "castlemist/world/prop_swaps.h"

struct Gw2Dat;         // castlemist/native/gw2dat.h
struct ModelPreview;   // castlemist/extract/model_types.h

namespace castlemist::armor { struct StandLook; }   // castlemist/armor/stand_figure.h
namespace castlemist::world {
struct WorldScene;
}

namespace castlemist::ui::shell {

// ------------------------------------------------------------------ tree --

/// One model placed on the map.
struct MapPropModel {
    uint32_t model = 0;             ///< index into WorldScene::models
    uint32_t file_id = 0;
    std::string path;               ///< "Prop\Setdressing\...\Crate.amdl2" (UTF-8), "" when not known
    std::vector<uint32_t> props;    ///< its placements: indices into WorldScene::props
};

/// The models of @p scene with at least one placement, in scene order. @p path_of
/// gives a file id's archive path, or "".
std::vector<MapPropModel> map_prop_models(const castlemist::world::WorldScene& scene,
                                          const std::function<std::string(uint32_t file_id)>& path_of);

/// One row of the list.
struct MapPropRow {
    bool folder = false;
    int depth = 0;
    std::string name;        ///< the folder's or the file's name; "File 12345" without a path
    bool open = false;       ///< folders: its rows show below it
    size_t models = 0;       ///< folders: models inside, at any depth (under a filter: those that match)
    size_t placed = 0;       ///< placements of the model, or of all the folder's models
    int item = -1;           ///< models: index into MapPropTree::models()
};

/// The name of the group of models without a path.
inline constexpr const char* kMapPropNoPath = "No name known (by file ID)";

/// The folder tree and its filter.
class MapPropTree {
public:
    MapPropTree();
    ~MapPropTree();
    /// Replaces the models. The filter and the opened folders stay, so that names
    /// which arrive late do not close what the user opened; reset() drops both.
    void set(std::vector<MapPropModel> models);
    void reset();
    const std::vector<MapPropModel>& models() const { return models_; }
    /// Words, all of which must be in a model's path or file id (any case). Empty: all.
    /// While it is set every folder with a match shows open.
    void set_filter(const std::string& text);
    const std::string& filter() const { return filter_; }
    const std::vector<MapPropRow>& rows() const { return rows_; }
    /// Opens or closes the folder on @p row. False when it is no folder.
    bool toggle(size_t row);
    /// Opens the folders above model @p item and returns its row, or -1 when the
    /// filter hides it.
    int reveal(int item);
    /// The row of model @p item, or -1 while it is not on show.
    int row_of(int item) const;
    /// The item of scene model @p model, or -1.
    int item_of_model(uint32_t model) const;
    size_t matches() const { return matches_; }   ///< models the filter leaves

private:
    struct Node;
    void rebuild_rows();
    void walk(size_t node, int depth);
    bool is_open(const Node& n) const;
    size_t child(size_t parent, const std::string& name, const std::string& key);

    std::vector<MapPropModel> models_;
    std::vector<std::string> hay_;     ///< lower-case path + file id, per model
    std::vector<uint8_t> hit_;         ///< the filter lets it through
    std::vector<size_t> node_of_;      ///< the folder of each model
    std::vector<Node> nodes_;          ///< [0] is the root
    std::vector<MapPropRow> rows_;
    std::vector<size_t> row_node_;     ///< per row: its folder's node, or npos
    std::unordered_map<std::string, bool> open_;   ///< by folder key, where the user chose
    std::unordered_set<std::string> shut_;         ///< closed while a filter is set
    std::string filter_;
    size_t matches_ = 0;
};

// ------------------------------------------------------------- placements --

/// @p placements (indices into scene.props) by distance from @p from, nearest first;
/// ties keep their order. A placement with no finite position goes last.
std::vector<uint32_t> map_prop_order(const castlemist::world::WorldScene& scene, std::vector<uint32_t> placements,
                                     const float from[3]);
/// @p at moved by @p by within @p count, round the ends. 0 for an empty list.
size_t map_prop_step(size_t at, size_t count, int by);
/// "3 of 41".
std::string map_prop_position(size_t at, size_t count);

/// "Textures changed: 3 (1003105, 1493728, 740535)": the files a placement puts in place
/// of its model's textures (0 = none), each once. Empty when it changes none.
std::string map_prop_textures_text(const std::vector<uint32_t>& files);

// --------------------------------------------------------------- pictures --

/// The last @p max values used, by scene model: a value looked up or put is the newest,
/// and one too many drops the one used longest ago.
template <class V>
class MapPropCache {
public:
    explicit MapPropCache(size_t max) : max_(max ? max : 1) {}
    /// The value, now the newest; null when not kept. Valid until the next put or clear.
    const V* find(uint32_t id) {
        const auto it = at_.find(id);
        if (it == at_.end()) return nullptr;
        order_.splice(order_.begin(), order_, it->second);
        return &it->second->second;
    }
    bool has(uint32_t id) const { return at_.count(id) != 0; }
    void put(uint32_t id, V value) {
        if (const auto it = at_.find(id); it != at_.end()) {
            it->second->second = std::move(value);
            order_.splice(order_.begin(), order_, it->second);
            return;
        }
        order_.emplace_front(id, std::move(value));
        at_[id] = order_.begin();
        while (order_.size() > max_) {
            at_.erase(order_.back().first);
            order_.pop_back();
        }
    }
    void clear() {
        at_.clear();
        order_.clear();
    }
    size_t size() const { return order_.size(); }

private:
    size_t max_;
    std::list<std::pair<uint32_t, V>> order_;   ///< newest first
    std::unordered_map<uint32_t, typename std::list<std::pair<uint32_t, V>>::iterator> at_;
};

/// One finished picture: RGBA8, rows top-down, clear where the model is not.
struct MapPropPicture {
    uint32_t model = 0;           ///< MapPropWant::model
    int size = 0;                 ///< a side in pixels; 0: there is nothing to show
    std::vector<uint8_t> rgba;
};

/// A picture to make. `preview` (may be null) saves reading the model again.
struct MapPropWant {
    uint32_t model = 0;                      ///< index into WorldScene::models: one file can be there with other materials
    uint32_t file_id = 0;
    std::shared_ptr<const ModelPreview> preview;
    uint64_t permutation = 0;                ///< world::PropModel::permutation
    castlemist::world::PropSwap look{};      ///< textures and colour to show it in (map_prop_look)
};

/// The textures and colour most of the placements @p props have (the first of equals), so the
/// list shows a model as this map does.
castlemist::world::PropSwap map_prop_look(const castlemist::world::WorldScene& scene, const std::vector<uint32_t>& props);

/// True when the model has loaded and has no body, only an effect: nothing can turn green.
bool map_prop_effect_only(uint32_t model);
/// True when the model has loaded and every one of its placements hides all of its parts.
bool map_prop_hidden(uint32_t model);

/// Makes pictures one at a time on a worker thread. Destroying it never waits: the
/// thread keeps what it needs, finishes the picture in hand, throws it away and ends.
class MapPropPictures {
public:
    using Make = std::function<MapPropPicture(const MapPropWant&)>;
    /// @p make runs on the worker and must own all it uses.
    explicit MapPropPictures(Make make);
    ~MapPropPictures();
    MapPropPictures(const MapPropPictures&) = delete;
    MapPropPictures& operator=(const MapPropPictures&) = delete;
    /// What to make now, first one first. It replaces what was still waiting, so rows
    /// scrolled past cost nothing. One in hand or done but not taken is not made twice.
    void want(const std::vector<MapPropWant>& list);
    /// The pictures done since the last call.
    std::vector<MapPropPicture> take();
    /// How many wait or are in hand.
    size_t waiting() const;

private:
    struct State;
    std::shared_ptr<State> s_;
};

/// The picture of a model: the meshes the model view shows first, with their colour
/// textures (reduced), seen from three quarters above, drawn on the CPU. Never throws;
/// `size` is 0 when the model has nothing to draw. Safe on a worker: it only reads @p dat.
MapPropPicture make_map_prop_picture(Gw2Dat& dat, const MapPropWant& want, int size);

// ---------------------------------------------------------- the open window --

/// Changes when the open window shows another map or the archive paths came or went;
/// 0 until a map's world has loaded.
uint64_t map_props_stamp();
/// The first half of the stamp: the window's own number, new for every map opened.
uint64_t map_props_window();
/// The open map's placed models, with the paths the index knows.
std::vector<MapPropModel> map_props_of_window();
/// A picture maker for the open map (@p size pixels a side), or null without one.
std::unique_ptr<MapPropPictures> map_props_pictures(int size);
/// What to ask it for: @p m, with its preview when the view has already loaded it.
MapPropWant map_prop_want(const MapPropModel& m);
/// @p m's placements, nearest first: to placement @p from when it is one, else to the camera.
std::vector<uint32_t> map_prop_placements(const MapPropModel& m, std::optional<uint32_t> from);
/// The texture files placement @p prop puts in place of its model's own; until the model is
/// loaded, all it names.
std::vector<uint32_t> map_prop_textures(uint32_t prop);
/// The scene model of placement @p prop, or none.
std::optional<uint32_t> map_prop_model_of(uint32_t prop);
/// What a homestead decoration says or holds, in lines for a person; "" for any other. @p figure: set
/// when it is a figure on a stand, for Character Creation.
std::string map_prop_holds(uint32_t prop, std::shared_ptr<const castlemist::armor::StandLook>* figure = nullptr);
/// Builds that figure in Character Creation.
void map_prop_open_figure(uint32_t prop);
/// What a layout's decoration can be switched to (a lamp: on and off).
struct MapPropStates {
    std::vector<std::string> labels;   ///< fewer than two: nothing to switch
    int state = -1;                    ///< the one it was given; -1: as it was placed
    std::string words;                 ///< what it shows: "On", "As placed (on)"
    bool operator==(const MapPropStates&) const = default;
};
MapPropStates map_prop_states(uint32_t prop);
/// Puts it in state @p state, -1: as it was placed.
bool map_prop_switch(uint32_t prop, int state);
/// Puts it in the state after the one it shows, as a click on it does.
bool map_prop_switch_next(uint32_t prop);
/// Paints the model green and flies to placement @p prop.
bool map_prop_show(uint32_t model, uint32_t prop);
/// Takes the green off.
void map_prop_clear();
/// Opens the model in the main window, as a click in the view does without the list.
void map_prop_open(uint32_t file_id);

} // namespace castlemist::ui::shell
