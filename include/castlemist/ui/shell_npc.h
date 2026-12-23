/// @file
/// @brief The NPC catalogue behind the shell's window: the catalogue, its filter,
///        the two lists, the preview of the selected NPC and the actions.
/// @ingroup ui
///
/// The classic dialog (npc_dialog.cpp) and this are two faces of the same code:
/// the catalogue (castlemist::npc), its cache beside the content map's, the
/// minipet names from the public API, and npc::npc_model / npc::export_npc. What
/// this adds is the preview: the selected NPC composed on a worker by
/// npc::npc_model (the body file, or the race body dressed from the NPC's look,
/// exactly what Open model shows and Export writes as body.glb) and drawn by a
/// ModelSurface.
///
/// No Slint here: the window (src/shell/tool_windows.cpp) reads the state after
/// each on_change and calls the actions. UI thread only.

#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/npc/catalogue.h"
#include "castlemist/ui/list_anchor.h"

namespace castlemist::ui {
class ModelSurface;
}

namespace castlemist::ui::shell {

class NpcTool {
public:
    /// What an on_change tells the window to read again.
    enum Change : unsigned { Groups = 1, Npcs = 2, Clips = 4, Status = 8, Preview = 16 };
    /// The two lists, for view_of and scroll().
    enum List { Creatures = 0, Npcs_ = 1 };

    struct GroupRow {
        uint32_t key = 0;   ///< the body's model fileId, or a hash of its race
        std::string label;  ///< npc::group_label
        int npcs = 0;
    };
    struct NpcRow {
        uint32_t id = 0;
        std::string name, codename, race;
        int weapons = 0, skills = 0;
    };
    struct ClipRow {
        std::string name, group;
        float seconds = 0;
    };

    /// How long the selection rests before its preview loads when it moved by the
    /// keyboard (the main list's own figure). A click loads at once.
    static constexpr unsigned kRestMs = 70;

    /// @p top: the window the preview is a child of. Null: no preview surface (the
    /// headless tests); everything else works.
    explicit NpcTool(HWND top);
    ~NpcTool();
    NpcTool(const NpcTool&) = delete;
    NpcTool& operator=(const NpcTool&) = delete;

    std::function<void(unsigned changes)> on_change;
    /// Where a list stands on screen, asked just before its rows change, so the
    /// selection and the view stay on their entries (castlemist/ui/list_anchor.h).
    std::function<anchor::View(List)> view_of;

    /// Loads the catalogue: the content map first, then the cache or a build.
    void start();
    /// Shows @p catalogue as if it had been loaded (the tests' way in).
    void set_catalogue(npc::Catalogue catalogue, bool from_cache);

    const std::vector<GroupRow>& groups() const { return groups_; }
    const std::vector<NpcRow>& npcs() const { return npcs_; }
    const std::vector<ClipRow>& clips() const { return clips_; }
    int group() const { return group_; }
    int npc() const { return npc_; }
    int clip() const { return clip_; }
    /// The scroll offset the last change of @p list asks for (pixels from the top).
    int64_t scroll(List list) const { return scroll_[list]; }
    const std::string& status() const { return status_; }
    /// A catalogue build, a names fetch or an export is running.
    bool busy() const { return busy_ > 0; }
    bool preview_busy() const { return preview_busy_; }
    /// Under the preview: what it shows, or why it shows nothing.
    const std::string& preview_note() const { return preview_note_; }
    /// The NPC the preview shows or is loading (0: none).
    uint32_t preview_id() const { return preview_id_; }
    ModelSurface* surface() { return surface_.get(); }
    const npc::NpcRecord* current() const;

    void set_filter(const std::string& text);
    void select_group(int row);
    /// @p at_once: a click; otherwise the preview waits for kRestMs of rest.
    void select_npc(int row, bool at_once);
    /// Plays clip @p row in the preview; the clip playing stops (back to rest).
    void play_clip(int row);
    void open_model();
    /// Export and Export to Unity keep the body parts an NPC's armor covers (on unless turned off).
    bool whole_body() const { return whole_body_; }
    void set_whole_body(bool on);
    /// Why Export cannot start now ("" when it can): asked before the folder chooser opens.
    std::string export_blocker() const;
    void export_to(const std::wstring& folder);
    /// Export to Unity...: the selected NPC into the Unity project (unity_export.h); questions
    /// and the message after it belong to @p owner.
    void export_unity(HWND owner);
    void fetch_names();

private:
    bool whole_body_ = true;
    struct Impl;
    void emit(unsigned changes);
    void set_status(std::string s);
    void begin_build(bool use_cache);
    void refill();
    void request_preview(bool at_once);
    void load_preview();
    void fill_clips();

    std::unique_ptr<Impl> impl_;
    std::unique_ptr<ModelSurface> surface_;
    std::vector<GroupRow> groups_;
    std::vector<NpcRow> npcs_;
    std::vector<ClipRow> clips_;
    int group_ = -1, npc_ = -1, clip_ = -1;
    int64_t scroll_[2] = {0, 0};
    std::string status_, preview_note_, filter_;
    int busy_ = 0;
    bool preview_busy_ = false;
    uint32_t preview_id_ = 0;
    std::shared_ptr<int> life_ = std::make_shared<int>(0);   ///< what outlives this tool asks it first
};

} // namespace castlemist::ui::shell
