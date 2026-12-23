/// @file
/// @brief The shell's Game Content Portal viewer (view kind 60, ui/portal.slint) and the
///        content database's XML view (view kind 61).
///
/// One PortalViewer per App. It owns the portal session (castlemist/ui/shell_portal.h:
/// one worker thread that reads the prlt and, when a position is first clicked, the
/// content database's map list), turns its state into the PortalView global, and
/// feeds the XML view a slot of the pane's TextHub. The model list is a model of its
/// own that names a file only when the list draws its row.
///
/// UI thread throughout, but for Save XML, which builds and writes its file on a thread
/// of its own.

#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint (PortalView and its structs)

#include "castlemist/ui/shell_portal.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;
class App;
class PortalModelModel;

class PortalViewer {
public:
    explicit PortalViewer(App& app);
    ~PortalViewer();

    void entry_opened();
    /// The classic pane applied an entry and the shell picked view kind @p kind.
    void entry_applied(uint32_t base, int kind);
    void shutdown();
    /// Map names came (castlemist/ui/shell_map_names.h): the maps show them.
    void names_changed();

    // ---- what the PortalView callbacks do (also driven by the tour) ----
    void set_filter(const std::string& text);
    void click_map(int row);
    void click_start(int row);
    void click_position(int row);
    void click_redirect(int row);
    void select_kind(int tab);
    void set_model_filter(const std::string& text);
    void open_model(int row);
    void open_map_file();
    /// Header buttons of the cntc viewers.
    void show_content_xml(bool on);
    void save_content_xml();

    // ---- state, for the tour and tests ----
    const cm::PortalState* state() const;
    bool settled() const;
    /// A Save XML is building or writing its file.
    bool saving() const { return save_busy_ && *save_busy_; }
    const std::vector<cm::PortalMapRow>& map_rows() const { return maps_; }
    const std::vector<cm::PortalModelRow>& model_rows() const { return models_; }
    int current_map() const { return map_; }
    int xml_slot() const { return xml_slot_; }
    /// What a model file is, from the catalogue (cm::PortalKindOf).
    std::string kind_of(uint32_t file_id) const;

private:
    void ensure_session(const std::string& dat_path);
    /// Destroys the retired sessions whose worker has ended (no wait).
    void reap();
    void join_save();
    /// Opens the Map window on the map @p guid names, looking at @p pos; says why not
    /// when the map is not known, the position is not finite, or the map is a placeholder.
    void go_to(const castlemist::format::ContentGuid& guid, const float pos[3], float radius);
    void sync();
    void rebuild_maps();
    void show_map();
    void rebuild_models();
    void push_map_file();
    const castlemist::format::PortalMap* map() const;
    const castlemist::format::PortalStart* start() const;

    App& app_;
    std::unique_ptr<cm::PortalSession> session_;
    /// Sessions of an earlier archive, canceled, kept until their worker ends (at most
    /// the pack it was reading) so the UI thread never waits for one.
    std::vector<std::unique_ptr<cm::PortalSession>> retired_;
    std::string dat_path_;
    uint64_t session_archive_ = 0;     ///< cm::archive_generation() the session was made for
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::shared_ptr<PortalModelModel> model_model_;
    std::shared_ptr<slint::VectorModel<PortalMapItem>> map_items_ = std::make_shared<slint::VectorModel<PortalMapItem>>();
    std::shared_ptr<slint::VectorModel<PortalStartItem>> start_items_ = std::make_shared<slint::VectorModel<PortalStartItem>>();
    std::shared_ptr<slint::VectorModel<PortalRedirectItem>> redirect_items_ = std::make_shared<slint::VectorModel<PortalRedirectItem>>();
    std::shared_ptr<slint::VectorModel<PortalKindItem>> kind_items_ = std::make_shared<slint::VectorModel<PortalKindItem>>();

    const void* manifest_seen_ = nullptr;
    const void* maps_seen_ = nullptr;
    bool loading_seen_ = false;
    std::string filter_, model_filter_;
    std::vector<cm::PortalMapRow> maps_;
    std::vector<std::string> kind_values_;   ///< the kind word each tab stands for; "" every model
    std::vector<cm::PortalModelRow> models_;
    int map_ = -1;                     ///< index into the manifest's maps
    int start_ = -1;
    int kind_ = 0;
    /// A position clicked before the map list was read: what it named at the click, so
    /// a map picked meanwhile does not change it. Dropped when the archive or the entry
    /// changed before the list came.
    struct PendingPosition {
        bool on = false;
        uint64_t archive = 0;
        const void* manifest = nullptr;
        castlemist::format::ContentGuid guid{};
        float position[3] = {0, 0, 0};
        float radius = 0;
    };
    PendingPosition pending_;
    bool open_ = false;                ///< a prlt is on show

    /// Clears the content XML's text slot and lets go of the entry it was written from.
    void drop_xml();
    int xml_slot_ = -1;
    bool xml_on_ = false;
    std::shared_ptr<const std::vector<uint8_t>> xml_bytes_;
    std::shared_ptr<const std::vector<::ContentObject>> xml_objects_;
    uint32_t xml_file_ = 0;

    std::thread save_thread_;
    std::shared_ptr<std::atomic<bool>> save_busy_ = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::atomic<bool>> save_stop_ = std::make_shared<std::atomic<bool>>(false);
};

/// CASTLEMIST_SHELL_TOUR_PORTAL=<dir>: opens a Game Content Portal file, picks a map and
/// a start point, then a content pack as XML, writes a PNG of each into <dir> with
/// tour.txt, and closes the application (shell_portal_tour.cpp).
std::shared_ptr<void> make_portal_tour(App& app, const std::string& dir);

} // namespace castlemist::shell
