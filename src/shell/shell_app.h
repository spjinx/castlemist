/// @file
/// @brief The browser shell's application object: the Slint window, its models,
///        its two workers and its state (shell_app.cpp), shared with the
///        screenshot tour (shell_tour.cpp).
///
/// Threads:
///   - the UI thread runs Slint's event loop, which is also the message loop of
///     the embedded classic window and of every tool window; it owns every Slint
///     object and everything behind castlemist/ui/shell_bridge.h;
///   - the catalogue worker reads the open index into a Catalog (latest request wins);
///   - the list worker sorts and filters (latest request wins).
/// Workers hand results back with slint::invoke_from_event_loop.

#pragma once

#include <windows.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint
#include "export_strip.h"
#include "shell_tree.h"

#include "castlemist/ui/entry_history.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_fact_filter.h"
#include "castlemist/ui/shell_commands.h"
#include "castlemist/ui/shell_controls.h"
#include "castlemist/ui/shell_viewers.h"
#include "castlemist/ui/quiet_wait.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;
using NameMap = std::unordered_map<uint32_t, cm::Name>;

/// Theme.row-h (ui/theme.slint), in logical pixels: the list's visible range is
/// worked out from it when names arrive.
inline constexpr float kRowHeight = 26.0f;

/// The list's model: the current view (row numbers into the catalogue) presented
/// as FileRow structs. Slint's ListView asks only for the rows it shows, and each
/// asks the classic list's name providers for its Name cell, exactly as a painted
/// row of the classic list does.
class RowsModel : public slint::Model<FileRow> {
public:
    std::shared_ptr<const cm::Catalog> cat;
    std::shared_ptr<const std::vector<uint32_t>> view = std::make_shared<std::vector<uint32_t>>();
    /// Names the rows shown so far were given (row -> name): the search reads them.
    mutable NameMap known;
    mutable std::vector<uint32_t> known_changed;  ///< rows whose name App::names does not have yet

    size_t row_count() const override { return view->size(); }
    std::optional<FileRow> row_data(size_t i) const override;
    /// The list is sorted by what the files are (shell_fact_filter.h): the last column says it.
    std::shared_ptr<const cm::db::FactTable> facts;
    std::optional<cm::db::Fact> fact;
    void set_view(std::shared_ptr<const std::vector<uint32_t>> v) {
        view = std::move(v);
        notify_reset();
    }
    void row_changed(size_t pos) { notify_row_changed(pos); }
};

struct ListJob {
    uint64_t gen = 0;
    std::shared_ptr<const cm::Catalog> cat;
    cm::SortColumn col = cm::SortColumn::BaseId;
    bool ascending = true;
    int node = 0;
    std::string query;
    uint32_t file_id_base = 0;
    std::shared_ptr<const NameMap> names;
    uint64_t sort_version = 0;  ///< changes when a Name sort must be redone
    std::shared_ptr<const std::vector<uint32_t>> allowed;    ///< the classic filters' result
    std::shared_ptr<const std::vector<uint32_t>> name_hits;  ///< the classic name search's result
    std::shared_ptr<const std::vector<uint32_t>> guess_hits; ///< the rows it finds by a guess
    std::shared_ptr<const std::vector<uint32_t>> only;       ///< the entries the branch lists itself (Favorites); null: the node's rows
    cm::FactQuery facts;                      ///< the Filters panel's (shell_fact_filter.h)
    std::shared_ptr<cm::FactSource> fact_source;  ///< null: nothing asks for a fact
};

struct ListResult {
    uint64_t gen = 0;
    std::shared_ptr<const cm::Catalog> cat;
    std::shared_ptr<const std::vector<uint32_t>> view;
    double sort_ms = -1;  ///< -1: the cached order was reused
    double filter_ms = 0;
    cm::FactOutcome facts;
};

/// Sorts and filters off the UI thread. A newer job replaces one not yet started.
class ListWorker {
public:
    std::function<void(ListResult)> done;  ///< called on the worker thread
    void start();
    void post(ListJob j);
    void stop();

private:
    void run();
    std::thread th_;
    std::mutex m_;
    std::condition_variable cv_;
    std::optional<ListJob> pending_;
    bool quit_ = false;
    // The order last sorted, reused while the catalogue, column and direction stay.
    std::shared_ptr<const cm::Catalog> cat_;
    std::shared_ptr<std::vector<uint32_t>> order_;
    cm::SortColumn col_ = cm::SortColumn::BaseId;
    bool asc_ = true;
    uint64_t sort_version_ = 0;
};

/// Reads the open index into a catalogue off the UI thread (castlemist::db is
/// thread-safe). A newer request replaces one not yet started; a result that a
/// newer request overtook is dropped by its generation.
/// One catalogue to build: from the archive's base ids alone (plain, when given), then
/// from the index (when index).
struct CatalogJob {
    uint64_t gen = 0;
    uint64_t archive = 0;         ///< cm::archive_generation() when it was posted
    bool index = false;
    bool plain_wanted = false;    ///< build the plain catalogue first (even of no rows)
    std::vector<uint32_t> plain;  ///< the archive's base ids for it, any order
};

class CatalogWorker {
public:
    /// Worker thread. @p interim: the plain catalogue of a job that goes on to read the index.
    std::function<void(uint64_t gen, std::shared_ptr<const cm::Catalog>, cm::CatalogSource source, std::string error,
                       bool interim)>
        done;
    std::function<void(uint64_t gen, std::string step, float fraction)> step;  ///< worker thread
    void start();
    void post(CatalogJob job);
    void stop();

private:
    void run();
    void report(uint64_t gen, std::shared_ptr<const cm::Catalog> c, const cm::CatalogSource& source, std::string error,
                bool interim) noexcept;
    bool overtaken();  ///< a newer job waits
    std::thread th_;
    std::mutex m_;
    std::condition_variable cv_;
    std::optional<CatalogJob> pending_;
    std::atomic<bool> quit_{false};
};

class Tour;
class Dialogs;
class AnimViewer;
class SearchLink;
class ModelFactsPanel;
class SimilarPanel;
class ModelMapsPanel;
class Stars;
class ModelPartsPanel;
class ModelShapesPanel;
class ModelRiderPanel;
class ModelPlayPanel;
class GadgetStatesPanel;
class VariantsPanel;
class NewVersionPanel;
class FactFilterPanel;
std::shared_ptr<void> start_index_tour(App& app);
class FirstTourPanel;
class WindowsPanel;
class PaneViewers;
class AudioViewer;
class AnimDocsViewer;
class PortalViewer;
class ContentViewer;
class ContentTreeViewer;
class MainTooltip;
template <class Global> class WikiHook;
class CinematicViewer;
class CompositeViewer;
class ModelCollisionViewer;
class WebViewer;
class FontViewer;
class MaterialViewer;
class MaterialBrowser;
class TablesViewer;
class Popups;
class CliController;
class CliTour;

class App {
public:
    explicit App(HINSTANCE instance);
    ~App();
    int run(int show_command);

    slint::ComponentHandle<Shell> ui = Shell::create();
    std::shared_ptr<RowsModel> rows = std::make_shared<RowsModel>();
    std::shared_ptr<slint::VectorModel<TreeNode>> tree = std::make_shared<slint::VectorModel<TreeNode>>();
    std::shared_ptr<slint::VectorModel<FilterChip>> chips = std::make_shared<slint::VectorModel<FilterChip>>();
    std::shared_ptr<slint::VectorModel<Action>> actions = std::make_shared<slint::VectorModel<Action>>();
    std::shared_ptr<slint::VectorModel<PaletteItem>> palette = std::make_shared<slint::VectorModel<PaletteItem>>();
    std::shared_ptr<slint::VectorModel<PaletteItem>> shortcut_items = std::make_shared<slint::VectorModel<PaletteItem>>();
    /// The viewer chrome (ui/viewer.slint): one item per cm::Control, in its order.
    std::shared_ptr<slint::VectorModel<ControlItem>> controls = std::make_shared<slint::VectorModel<ControlItem>>();
    std::shared_ptr<slint::VectorModel<InfoSection>> info_sections = std::make_shared<slint::VectorModel<InfoSection>>();
    std::shared_ptr<slint::VectorModel<StatTile>> map_tiles = std::make_shared<slint::VectorModel<StatTile>>();
    /// The colour-by legend (render::color_by_legend), and the generation it was built at.
    std::shared_ptr<slint::VectorModel<LegendRow>> color_legend = std::make_shared<slint::VectorModel<LegendRow>>();
    uint64_t color_legend_gen = ~uint64_t(0);

    HINSTANCE instance = nullptr;
    HWND top = nullptr;       ///< the Slint window
    bool core_started = false; ///< the classic window exists; its views may still be missing
    bool core_ready = false;  ///< the classic window is embedded
    bool quitting = false;

    // Renderer (see run() in shell_app.cpp): a GPU renderer has a rendering
    // notifier; the software renderer has none.
    bool gpu = false;
    bool opaque = false;                 ///< DWM blur-behind is off (make_window_opaque)
    uint64_t frames = 0;                 ///< frames the GPU renderer finished
    std::chrono::steady_clock::time_point shown_at;
    bool fake_gpu_stall = false;         ///< CASTLEMIST_SHELL_TEST_GPU_STALL: count no frames
    /// Bench hooks (shell_tour.cpp): called before and after every GPU frame.
    std::function<void()> on_before_frame, on_after_frame;
    /// Bench hook: how long each WM_PAINT of the Slint window took, in ms. Both
    /// renderers draw and present inside it (winit's RedrawRequested), so it is the
    /// one frame time that means the same for the GPU and the software renderer.
    std::function<void(double)> on_paint;

    // Catalogue and list
    std::shared_ptr<const cm::Catalog> cat;
    uint64_t catalog_gen = 0;
    uint64_t catalog_index = 0;   // the index (cm::readable_index) the last catalogue job reads, 0: none
    bool catalog_loading = false;
    std::vector<bool> expanded;
    ExportStripFeed<ExportJobRow> exports;   ///< the line of every running export
    TreeRows tree_rows{tree};  ///< the rows of the open part of the tree (shell_tree.h)
    ListWorker lister;
    CatalogWorker cataloguer;
    cm::SortColumn sort_col = cm::SortColumn::BaseId;
    bool sort_asc = true;
    int node = 0;
    std::string query;
    std::string asked_query;     ///< the search of the newest list job
    std::string shown_query;     ///< the search the rows on show answer
    bool other_node = false;     ///< a category was picked since the rows on show were listed
    uint64_t list_gen = 0;
    bool list_busy = false;
    uint64_t sort_version = 0;
    /// What the worker searches (and sorts by Name). Written only while no job holds it.
    std::shared_ptr<NameMap> names;
    /// What a new list still waits for: a search by name, or every name for a Name sort. It reads
    /// what only this thread may, so it is done here, a slice per tick of work_timer. The list
    /// on show stays meanwhile, and list_busy is set.
    struct NameWork {
        bool sort = false;
        std::string text;                       ///< the search
        std::vector<uint32_t> bases, guesses;   ///< what it found; sort: the entries that may have a name
        uint64_t epoch = 0;                     ///< cm::names_epoch() at its start
        castlemist::ui::Sliced work;            ///< writes into the above
    };
    std::unique_ptr<NameWork> name_work;
    slint::Timer work_timer;
    /// Names came that the list on show was made without: it is made again after a rest.
    castlemist::ui::QuietWait names_wait;
    slint::Timer names_wait_timer;
    uint64_t name_arrivals = 0;
    std::shared_ptr<const std::vector<uint32_t>> allowed = std::make_shared<std::vector<uint32_t>>();
    slint::Timer rest_timer, search_timer, names_timer, pulse_timer, start_timer, host_timer;
    uint32_t pending_base = 0;   ///< the entry a key press selected, opened once the keys rest
    std::function<void()> debounce_open;  ///< what rest_timer runs (run_debounce), guarded as a click is
    /// The archive generation (cm::archive_generation()) of the last ArchiveInstalled
    /// handled: the rows, the selection and the history on show belong to it.
    uint64_t archive_seen = 0;
    int stale_reloads = 0;       ///< reads of the index again because it moved after a read
    slint::Timer scroll_timer;
    slint::Timer crash_timer;     ///< takes the word about a crash off the status bar again
    float scroll_target = 0;     ///< the list's scroll offset an update set (list_scroll_y units)
    float scroll_old_bottom = 0; ///< the bottom offset of the rows before (a stale clamp lands there)
    int scroll_ticks = 0;
    int scroll_reapplied = 0;    ///< how often a stale clamp was undone (the tour reports it)

    // Selection and history
    uint32_t selected_base = 0;  ///< the entry the preview shows (or is loading)
    uint32_t applied_base = 0;   ///< the entry whose preview finished last
    uint32_t applied_serial = 0; ///< counts applies (a loose file's base is 0 every time)
    cm::EntryHistory history;
    bool from_history = false;
    std::string viewer_id;
    std::string kind_note;  ///< cm::kind_note() of the entry in the header, said in the summary

    // Viewer chrome (ui/viewer.slint, castlemist/ui/shell_controls.h)
    bool ctl_ids_ok = false;   ///< viewer.slint's Ctl numbers the controls as cm::Control does
    int view_kind = 0;         ///< 0 other, 1 model, 2 image, 3 audio, 4 video, 5 map, 20 image, 21 text
    std::wstring info_seen, preview_seen;
    std::vector<cm::InfoSection> info_parsed;
    std::set<std::wstring> closed_sections;  ///< inspector sections the user folded, by title
    slint::Timer viewer_timer;

    // Status
    bool classic_busy = false;
    cm::IndexBuildState index_build;   ///< as the last IndexBuild event left it
    float classic_progress = -1.0f;

    // Events from the classic window, handled on the next turn of the loop
    std::vector<cm::Event> events;
    bool events_scheduled = false;

    std::shared_ptr<Tour> tour;
    std::shared_ptr<void> frames_bench;
    std::shared_ptr<Dialogs> dialogs;    ///< Set up castlemist, Data status, Decode Chat Link (shell_dialogs.h)
    std::shared_ptr<void> dialog_tour;   ///< CASTLEMIST_SHELL_TOUR_SET (shell_tour_dialogs.cpp)
    /// The animation viewers (ui/anim.slint, shell_anim.h) and their own tour.
    std::shared_ptr<AnimViewer> anim;
    std::shared_ptr<void> anim_tour;
    /// The Inspect panel's counts, skeleton and shared-skeleton list (shell_model_facts.h).
    std::shared_ptr<ModelFactsPanel> model_facts;
    /// The star: of the entry on show, of the rows and in their menu (shell_stars.h).
    std::unique_ptr<Stars> stars;
    /// The Inspect panel's similar models (shell_similar.h).
    std::shared_ptr<SimilarPanel> similar;
    /// The Inspect panel's maps of the model (shell_model_maps.h).
    std::shared_ptr<ModelMapsPanel> model_maps;
    /// The Inspect panel's Parts list (shell_model_parts.h).
    std::shared_ptr<ModelPartsPanel> model_parts;
    /// The Inspect panel's Blend shapes list (shell_model_shapes.h).
    std::shared_ptr<ModelShapesPanel> model_shapes;
    std::shared_ptr<ModelRiderPanel> model_rider;
    /// The animation strip's speed and sounds (shell_model_play.h).
    std::shared_ptr<ModelPlayPanel> model_play;
    /// The Clips tab's States of a gadget (shell_gadget_states.h).
    std::shared_ptr<GadgetStatesPanel> gadget_states;
    /// The Inspect panel's Variants (shell_variants.h).
    std::shared_ptr<VariantsPanel> variants;
    /// The pane's own image and text viewers (shell_pane_viewers.h) and their tour.
    std::shared_ptr<PaneViewers> pane_viewers;
    std::shared_ptr<void> views_tour;
    /// The audio viewers (ui/audio.slint, shell_audio.h) and their own tour.
    std::shared_ptr<AudioViewer> audio;
    std::shared_ptr<void> audio_tour;
    /// The animation document cards (ui/anim_docs.slint, shell_anim_docs.h) and their tour.
    std::shared_ptr<AnimDocsViewer> anim_docs;
    std::shared_ptr<void> anim_docs_tour;
    /// The Game Content Portal viewer and content XML (ui/portal.slint, shell_portal.h) and its tour.
    std::shared_ptr<PortalViewer> portal;
    /// The Game Content viewer (ui/content.slint, shell_content.h).
    std::shared_ptr<ContentViewer> content;
    std::shared_ptr<void> portal_tour;
    /// The object tree (ui/content_tree.slint, shell_content_tree.h); portal_tour shows it too.
    std::shared_ptr<ContentTreeViewer> content_tree;
    /// The "Tooltip" card both have (ui/tooltip_card.slint, tooltip_card.h).
    std::shared_ptr<MainTooltip> tooltip;
    /// The Wiki button both have (ui/wiki.slint, wiki_hook.h), and the header of a map.
    std::shared_ptr<WikiHook<Wiki>> wiki;
    void show_map_wiki();
    /// A chat link in the search field (search_link.h).
    std::shared_ptr<SearchLink> search_link;
    /// The cinematic timeline (ui/cinematic.slint, shell_cinematic.h) and its own tour.
    std::shared_ptr<CinematicViewer> cinematic;
    std::shared_ptr<void> cinematic_tour;
    /// The composite data viewer (ui/composite.slint, shell_composite.h) and its tour.
    std::shared_ptr<CompositeViewer> composite;
    std::shared_ptr<void> composite_tour;
    /// The bar over a model's collision file (ui/model_collision.slint, shell_model_collision.h).
    std::shared_ptr<ModelCollisionViewer> model_collision;
    /// The web browser viewers (ui/web.slint, shell_web.h) and their own tour.
    std::shared_ptr<WebViewer> web;
    std::shared_ptr<void> web_tour;
    /// The map list and collision manifest tables (ui/tables.slint, shell_tables.h).
    std::shared_ptr<TablesViewer> tables;
    /// The font viewers (ui/font.slint, shell_font.h).
    std::shared_ptr<FontViewer> fonts;
    uint64_t map_pictures_seen = 0;   ///< map_pictures_serial(), likewise
    uint64_t map_names_seen = 0;   ///< map_names_serial() when the views last took the map names
    /// The materials on models: the tree's "Materials" branch and a material's page
    /// (ui/materials_browser.slint, shell_material_list.h).
    std::shared_ptr<MaterialBrowser> material_list;
    /// The shader viewer (ui/amat_view.slint, shell_material.h) and its own tour.
    std::shared_ptr<MaterialViewer> material;
    std::shared_ptr<void> material_tour;
    /// The new-version line and the Settings card (ui/new_version.slint, shell_new_version.h).
    std::shared_ptr<NewVersionPanel> new_version;
    /// The Filters panel over the list (ui/fact_filter.slint, shell_fact_filter.h).
    std::shared_ptr<FactFilterPanel> fact_filter;
    std::shared_ptr<void> index_tour;  ///< CASTLEMIST_SHELL_INDEX_TOUR (shell_index_tour.cpp)
    /// The short tour for new users and its offer (ui/first_tour.slint, shell_first_tour.h).
    std::shared_ptr<FirstTourPanel> first_tour;
    /// The hotbar and the start page (ui/windows.slint, windows_panel.h).
    std::shared_ptr<WindowsPanel> windows;
    std::shared_ptr<void> menus_tour;  ///< CASTLEMIST_SHELL_MENUS_TOUR, _ARCHIVE_TOUR or _LONG_TOUR (windows_panel.h)
    std::shared_ptr<Popups> popups;     ///< Texture Gallery, Materials, Dyes, ... (shell_popups.h)
    std::shared_ptr<void> catalogue_tour;  ///< CASTLEMIST_SHELL_TOUR_SET=catalogue (shell_tour_catalogue.cpp)
    std::shared_ptr<void> popup_tour;   ///< CASTLEMIST_SHELL_TOUR_SET=popups (shell_tour_popups.cpp)
    /// The command line: reference page, command bar, argument form, Output panel (shell_cli.h).
    std::unique_ptr<CliController> cli;
    std::shared_ptr<CliTour> cli_tour;

    void wire();
    void create_core();
    void try_start_core(int show_command);
    void start_tours();   // the CASTLEMIST_SHELL_TOUR* hooks
    bool relaunch_on_software();
    void on_event(const cm::Event& e);
    void drain_events();
    void apply_palette();
    void sync_host();
    void pulse();

    void rebuild_catalog();
    void on_catalog(std::shared_ptr<const cm::Catalog> c);
    void build_tree();
    void show_branch();   ///< the materials, when the tree is on them
    void refresh_tree_row(int id);
    void select_node(int id);
    void request_list();
    void post_list(const std::string& text, std::vector<uint32_t> hits, std::vector<uint32_t> guesses);
    void start_name_work(bool sort);
    void step_name_work();
    castlemist::ui::Sliced collect_known_names(std::vector<uint32_t>& bases);
    void list_again_for_names();
    castlemist::ui::Sliced merge_known_names();
    void apply_list(ListResult r);
    void set_list_scroll(float scroll, size_t old_rows);
    void refresh_visible_names();
    void update_counts();
    void update_busy();
    void show_tree_caption();   ///< over the categories: what they wait for

    void activate(int pos, bool now);
    void run_debounce();  ///< the key press's open, now (rest_timer's callback; the tour forces it)
    uint64_t opens = 0;   ///< entries open_base asked the classic side for (the tour counts them)
    void open_base(uint32_t base);
    void on_entry_opened(uint32_t base, uint64_t gen);
    void clear_entry();
    void close_viewers();
    void on_catalog_result(uint64_t gen, const std::shared_ptr<const cm::Catalog>& c, const cm::CatalogSource& source,
                           const std::string& error, bool interim);
    void on_entry_applied(uint32_t base);
    void refresh_header(uint32_t base);
    /// The header of a preview that is no archive entry (a loose file, an NPC's body). False when it is one.
    bool refresh_header_loose();
    void refresh_viewer();
    void refresh_controls();
    void refresh_color_legend();
    void refresh_info(bool force);
    void open_choice(int id, float x, float y);
    void copy_info(int section);
    void update_history_buttons();
    void go_history(int step);

    void refresh_chips();
    void show_menu(int which, float x, float y);
    void show_filter_menu(int which, float x, float y);
    /// A right click on row @p pos of the file list.
    void show_row_menu(int pos, float x, float y);
    void show_export_menu(float x, float y);
    POINT to_screen(float x, float y) const;
    bool run_command(std::string_view id);
    bool run_shell_command(std::string_view id);
    bool on_chord(const cm::KeyChord& chord);
    void open_palette();
    void fill_palette(const std::string& q);
    void focus_shell();
};

/// The App the keyboard hook and the window subclass act on (one per process).
App* app_instance();

/// CASTLEMIST_SHELL_TOUR=<dir>: opens a model, a texture and a map entry, then the
/// Map Window and the Particle Browser, writes a PNG of each into <dir> with a
/// tour.txt of what happened, and closes the application (shell_tour.cpp).
std::shared_ptr<Tour> make_tour(App& app, const std::string& dir);
/// CASTLEMIST_SHELL_BENCH=frames (shell_frames_bench.cpp): asked for; its windows kept out of the way; the run.
bool frames_bench_asked();
void keep_windows_away();
std::shared_ptr<void> make_frames_bench(App& app, const std::string& dir);

} // namespace castlemist::shell
