/// @file
/// @brief World > Find a prop: every map a model stands on, how often and where; and the short list of it in
///        the model viewer.
/// @ingroup ui
///
/// Which models stand on which maps comes from the index (db/index_db.h, placed_models() and
/// maps_placing()), the places from the picked map's own file (world/prop_places.h), on a worker. The
/// window (src/shell/prop_finder_window.cpp) reads the state after each on_change and calls the actions.
/// Its lists can hold more than a hundred thousand rows: it asks for those on show only.
/// No Slint here. UI thread only.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "castlemist/db/index_db.h"
#include "castlemist/format/map_names.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_manifests.h"
#include "castlemist/ui/shell_map_props.h"
#include "castlemist/ui/shell_world_map.h"
#include "castlemist/ui/sliced.h"
#include "castlemist/ui/wiki_thing.h"
#include "castlemist/world/prop_places.h"

struct Gw2Dat;

namespace castlemist::ui::shell {

// ---- pure: tested in tests/test_ui_shell_prop_finder.cpp

/// A map file as a list shows it.
struct PropMapTitle {
    std::string name;        ///< "Queensdale"; "Map file 12345" when nothing is known
    std::string also;        ///< the other maps on the same ground: "Also Fort Salma and The Dead End"; ""
    std::string ids;         ///< "15, 1177"
    bool codename = false;   ///< the name is the developers' word, not the game's
};
PropMapTitle prop_map_title(const format::MapNames& names, uint32_t file);
/// The one of a map file's ids the game's maps name; most files have two. The first when none is named.
uint32_t named_map_file(const format::MapNames& names, const std::vector<uint32_t>& ids);
/// "1,204 places on 12 maps"
std::string prop_count_text(size_t places, size_t maps);
/// "135°, size 1.2, only at Halloween, plays \"open\"": what a place's row says after its position.
std::string prop_place_text(const world::PropPlace& p);
/// "12,034, -880, -1,250"
std::string prop_position_text(const std::array<float, 3>& pos);
/// "castlemist-places-of-1234567.csv"
std::string prop_table_name(uint32_t file);

// ---- the model viewer's "On these maps"

struct ModelMaps {
    enum class State { Ready, NoIndex, OldIndex };
    uint32_t base = 0;
    State state = State::Ready;
    std::vector<db::MapPlacement> maps;   ///< most places first
};
/// Looks one model up at a time, off the window's thread. Destroying it never waits.
class ModelMapsSearch {
public:
    ~ModelMapsSearch();
    void ask(uint32_t base);              ///< only the last one asked for is answered; 0: none
    std::optional<ModelMaps> take();      ///< once, when it is there

private:
    struct State;
    std::shared_ptr<State> s_;
};
/// The one line of a model without a map.
std::string on_no_map_text();
/// What of the game shows model @p base: "Item: Oaken Chair"; at most @p most lines. @p waiting: ask again soon.
std::vector<std::string> model_uses(uint32_t base, bool& waiting, size_t most = 6);

// ---- the window's model

class PropFinderTool {
public:
    enum Changed : unsigned { Models = 1, Maps = 2, Places = 4, Status = 8 };
    enum class State {
        NoArchive,   ///< open Gw2.dat first
        NoIndex,     ///< and an index of it
        OldIndex,    ///< one that does not know the maps' props
        Reading,
        Ready,
    };

    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;                ///< "" when none is open
        std::function<uint64_t()> archive;                    ///< moves when another one is opened
        std::function<uint64_t()> index;                      ///< moves with the index; 0: none that may answer
        std::function<std::optional<std::vector<db::PlacedModel>>()> placed;   ///< on a worker
        std::function<std::vector<db::MapPlacement>(uint32_t base)> maps_of;   ///< on a worker
        /// The places of the model @p files on map file @p map, on several workers at once; none: it was
        /// stopped. Throws when the map cannot be read. @p dat: null when the archive could not be opened.
        std::function<std::optional<world::PropPlaces>(Gw2Dat* dat, uint32_t map, const std::vector<uint32_t>& files, const std::atomic<bool>* stop)> places;
        std::function<std::vector<uint32_t>(uint32_t base)> file_ids;
        std::function<uint32_t(uint32_t file)> base_of_file;  ///< 0: no such file
        std::function<bool(uint32_t base)> is_model;
        std::function<RowName(uint32_t base, bool fetch)> name;
        std::function<Sliced(std::string text, std::vector<uint32_t>& names, std::vector<uint32_t>& guesses)> search;
        std::function<uint64_t()> names_epoch;
        std::function<const format::MapNames&()> map_names;
        std::function<uint64_t()> map_names_serial;
        std::function<void()> want_map_names;
        std::function<std::vector<std::string>(uint32_t base, bool& waiting)> uses;
        std::function<std::unique_ptr<MapPropPictures>(int size)> pictures;
        std::function<void(uint32_t map_file, const world::PropPlace& place)> fly;   ///< the Map Window goes there
        std::function<uint32_t()> open_map;                   ///< the Map Window's map file, 0: none
        std::function<void(WorldMapTool::Spots spots)> world_map;   ///< dots on the World map
        std::function<bool(uint32_t map_file, size_t spot)> world_spot;   ///< marks another one; false: they are not on show
        std::function<void(uint32_t base)> open;              ///< in the main window's viewer
    };
    static Host app_host();   ///< without world_map and world_spot, which are the shell's

    struct ModelRow {
        uint32_t base = 0;
        std::string name, line;            ///< "1,204 places on 12 maps"
        bool guess = false;
        const MapPropPicture* picture = nullptr;   ///< null: none yet; size 0: it has none
    };
    struct MapRow {
        PropMapTitle title;
        std::string count;
        uint32_t file = 0;
        bool open = false;                 ///< the Map Window shows it
    };
    struct PlaceRow {
        std::string number, position, line;
    };
    static constexpr int kPicture = 96;

    explicit PropFinderTool(Host host);
    ~PropFinderTool();
    PropFinderTool(const PropFinderTool&) = delete;
    PropFinderTool& operator=(const PropFinderTool&) = delete;

    std::function<void(unsigned changed)> on_change;
    std::function<void(size_t row)> on_model_row;   ///< that row has its name or its picture now

    void start();
    /// Shows model @p base, on map file @p map_file when it stands there. Also before the list is read.
    void show(uint32_t base, uint32_t map_file = 0);

    State state() const { return state_; }
    bool busy() const { return state_ == State::Reading || searching_ || reading_places_ || save_left(); }
    std::string status() const;
    /// What the middle of the window says without a list, or for a search that found nothing.
    std::string message() const;

    // The models: by the text typed, a number (file or base id) or a part of a name.
    const std::string& filter() const { return filter_; }
    void set_filter(const std::string& typed);
    size_t model_count() const { return list_.size(); }
    std::string models_line() const;       ///< "116,012 models"
    ModelRow model_row(size_t at);
    int picked_model_row() const;
    void pick_model(int row);
    /// The model picked, which need not be in the list. 0: none.
    uint32_t picked_model() const { return model_; }
    std::string picked_name() const;       ///< "~ Palm tree"; "File 12345"
    std::string picked_line() const;       ///< "file 12345, 1,204 places on 12 maps"
    void open_picked();

    // Its maps.
    size_t map_count() const { return maps_.size(); }
    MapRow map_row(size_t at) const;
    int picked_map_row() const { return map_; }
    void pick_map(int row);
    std::string maps_text() const;         ///< why there are none: it stands on no map, and what else uses it
    WikiThing picked_map_page() const;     ///< the map's page on the wiki

    // Its places on the picked map.
    size_t place_count() const { return places_ ? places_->places.size() : 0; }
    PlaceRow place_row(size_t at) const;
    int picked_place() const { return place_; }
    void pick_place(int row);
    std::string places_text() const;       ///< while they are read, or why they were not
    bool can_go() const { return place_ >= 0; }
    /// The Map Window opens the map in front of the picked place.
    void fly();
    /// The places as dots on the World map, the picked one marked.
    void show_on_world_map();
    /// The next or the last place, round the ends; shown where the last one was shown.
    void step(int by);
    /// The same for the Map Window's keys. False: what it shows did not come from here.
    bool step_flown(int by);

    // Every place on every map, as a table.
    void save_table(const std::filesystem::path& file);
    void stop_saving();
    size_t save_left() const { return save_total_ - save_done_; }   ///< maps still to read; 0: none is being made
    float save_progress() const { return save_total_ ? static_cast<float>(save_done_) / static_cast<float>(save_total_) : -1.0f; }

private:
    struct Impl;
    void emit(unsigned changed);
    void clear();
    void timer(uintptr_t id);
    void list();
    void show_list(std::vector<uint32_t> bases, bool all);
    void set_model(uint32_t base, uint32_t map_file);
    void read_maps(uint32_t map_file);
    void read_places();
    void read_uses();
    void name_map_files();
    bool on_open_map(size_t row) const;
    void take_pictures();
    bool same_source() const;
    std::vector<uint32_t> number_hits(const ManifestSearch& search) const;

    Host host_;
    State state_ = State::NoArchive;
    uint64_t archive_ = 0, index_ = 0, names_epoch_ = 0, map_serial_ = 0;
    unsigned generation_ = 0, model_generation_ = 0, place_generation_ = 0;
    std::vector<db::PlacedModel> placed_;                 ///< most places first
    std::unordered_map<uint32_t, uint32_t> at_;           ///< base id -> placed_
    std::vector<uint32_t> list_;                          ///< in placed_
    std::string filter_, note_;                           ///< note_: what the last action has to say
    bool searching_ = false;
    Sliced work_;
    std::vector<uint32_t> names_, guesses_;
    uint32_t want_base_ = 0, want_map_ = 0;               ///< show() before the list was there

    uint32_t model_ = 0;
    std::vector<uint32_t> model_files_;
    std::vector<db::MapPlacement> maps_;
    std::vector<uint32_t> map_files_;
    bool reading_maps_ = false;
    std::vector<std::string> uses_;
    int uses_tries_ = 0;
    int map_ = -1;
    std::unique_ptr<world::PropPlaces> places_;
    std::string places_error_;
    bool reading_places_ = false;
    int place_ = -1;
    bool fly_when_read_ = false;
    enum class Shown { Nowhere, Flown, World } shown_ = Shown::Nowhere;   ///< what the last button did
    uint32_t flown_map_ = 0;                              ///< its base id

    size_t save_total_ = 0, save_done_ = 0;
    std::unordered_map<uint32_t, int> name_tries_;
    std::vector<size_t> name_rows_, missed_;
    std::unique_ptr<Impl> impl_;                          ///< last: its workers use the rest
};

} // namespace castlemist::ui::shell
