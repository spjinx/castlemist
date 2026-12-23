/// @file
/// @brief The shell's table viewers (ui/tables.slint): the map list (mMet, view kind 63)
///        and the model collision manifest (cmaC, view kind 64).
///
/// One TablesViewer per App. It reads the entry the classic pane holds
/// (castlemist/ui/shell_tables.h), keeps every row in a MapTable or a CollisionTable,
/// and shows them through list models of its own that make a row only when the list
/// draws it: a search or a sort moves row numbers, never the 9,252 rows.
///
/// UI thread throughout. Both files read in a few milliseconds, so no worker.

#pragma once

#include <memory>
#include <string>

#include "shell.h"  // generated from ui/shell.slint (TablesView and its structs)

#include "castlemist/ui/shell_tables.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;
class App;
class MapRowModel;
class CollisionRowModel;

class TablesViewer {
public:
    explicit TablesViewer(App& app);
    ~TablesViewer();

    /// Another entry started loading: let go of the rows on show.
    void entry_opened();
    /// The classic pane applied an entry and the shell picked view kind @p kind.
    void entry_applied(uint32_t base, int kind);
    /// The catalogue came or changed: the model types again, the view where it is.
    void catalog_changed();
    /// Map names came (castlemist/ui/shell_map_names.h): the map list shows them.
    void names_changed();
    void shutdown();

    // ---- what the TablesView callbacks do ----
    void set_map_filter(const std::string& text);
    void select_map_type(int row);
    void sort_maps(int column);
    void set_collision_filter(const std::string& text);
    void sort_collisions(int column);
    /// Opens the map file of row @p row of the map list (its file link, a double click or Enter).
    void open_map_file(int row);
    /// Opens the model (@p collision false) or the collision file of row @p row.
    void open_file(int row, bool collision);

    // ---- state, for tests ----
    const cm::MapTable& maps() const { return maps_; }
    const cm::CollisionTable& collisions() const { return collisions_; }

private:
    void clear();
    void show_maps(bool top);
    void show_collisions(bool top);
    /// What a model file is, from the catalogue ("static", "animated", ...).
    std::string type_of(uint32_t base) const;

    App& app_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::shared_ptr<MapRowModel> map_model_;
    std::shared_ptr<CollisionRowModel> collision_model_;
    std::shared_ptr<slint::VectorModel<MapTypeItem>> type_items_ = std::make_shared<slint::VectorModel<MapTypeItem>>();

    int kind_ = 0;                      ///< 63, 64 or 0: what is on show
    uint32_t base_ = 0;                 ///< its base id
    struct Left {
        uint32_t base = 0;
        float scroll = 0;
        int current = -1;               ///< the row picked
    } left_;                            ///< the table last closed (its search and sort stay below)
    cm::MapTable maps_;
    std::string map_filter_;
    int map_type_ = 0;                  ///< row of maps_.types()
    cm::MapColumn map_column_ = cm::MapColumn::Id;
    bool map_descending_ = false;

    cm::CollisionTable collisions_;
    std::string collision_filter_;
    cm::CollisionColumn collision_column_ = cm::CollisionColumn::Path;
    bool collision_descending_ = false;
    const void* cat_seen_ = nullptr;    ///< the catalogue the model types were read from
};

} // namespace castlemist::shell
