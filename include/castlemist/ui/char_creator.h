/// @file
/// @brief The Character Creation window's controller: the editor (char_editor.h) with a
///        3D pane of its own, the pane's display modes, and one clock for the clip on show.
/// @ingroup ui
///
/// The pane is two child windows over one placeholder, one of them on show: a
/// Game11Surface the editor builds on, and the ModelSurface the Character Ripper and the
/// NPC catalogue use, for Full, Plain, Wire and Shader. The second shows the same
/// character put together by the Ripper's own assembly (Editor::composed) on a worker,
/// again after each edit while it is on show. The main window's views are not touched.
///
/// UI thread only. No Slint here: src/shell/tool_windows.cpp draws it.

#pragma once

#include <windows.h>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/native/gw2dat.h"
#include "castlemist/ui/char_editor.h"
#include "castlemist/ui/preview_controls.h"
#include "castlemist/ui/shell_photo.h"

namespace castlemist::ui {
class Game11Surface;
class ModelSurface;
class ToolWorker;
}

namespace castlemist::ui::char_editor {

/// The pane's display modes: ModelSurface's four, then the game's own shaders.
enum class PaneMode { Full = 0, Plain = 1, Wireframe = 2, Shader = 3, Game11 = 4 };

/// "Frame 12 of 36, 0.40 s" ("" with no clip): the slider's text, frames counted from 1.
std::string frame_text(int frame, int frames);
/// Where a clip @p duration long stands after its clock has run to @p time: a playing
/// clip loops, so its clock runs past the end.
float loop_time(float time, float duration);

class CharCreator {
public:
    /// @p parent hosts the pane's windows. error() says why when there is no 3D view.
    CharCreator(HWND parent, Gw2Dat& dat);
    ~CharCreator();
    CharCreator(const CharCreator&) = delete;
    CharCreator& operator=(const CharCreator&) = delete;

    /// The pane changed by itself (a composed character came in).
    std::function<void()> on_change;
    /// The graphics card was reset and the character is gone from the view: note() says so.
    std::function<void()> on_emptied;

    const std::string& error() const { return error_; }
    /// The editor; call edited() after changing the character through it. Not its clip
    /// calls: the pane keeps the clock.
    Editor& editor() { return *editor_; }
    const Editor& editor() const { return *editor_; }
    bool live() const { return editor_ && !putting_ && editor_->live(); }
    void edited();
    /// Starts Editor::set_race / load_manifest: the slow half on the worker, the rest here when
    /// it is done, a part at a time, then on_built. The picture stays until then. A second build() drops
    /// the first; the clip goes back to the bind pose, the view starts over. False + @p error
    /// (and no on_built) when there is no such race.
    bool build(int race, std::string& error);
    bool build(const character::CharacterManifest& manifest, const ripper::AssemblyOptions& look, std::string& error,
               character::WornOutfit outfit = {});
    bool building() const { return building_; }
    /// A build ended: @p error is empty when the character is there, @p notes names what was left out.
    std::function<void(const std::string& error, const std::vector<std::string>& notes)> on_built;

    /// @name A slot's change
    /// Editor::apply(), step() and remove() with their slow half on the worker: the slot keeps what
    /// it holds until then, and on_changed says how it went. A newer change of the same slot drops
    /// an older one still being read; a build drops them all. Steps asked for in a row add up.
    /// @{
    void wear(Slot slot, const SlotRequest& request);
    void step(Slot slot, int direction);
    void remove(Slot slot);
    /// Puts the infusion with item @p id on, 0 = none: read on the worker, then a piece at a time.
    void infuse(uint32_t id);
    /// It is on (or @p error says why not).
    std::function<void(const std::string& error)> on_infused;
    /// A change ended: @p error is empty when it is on the character. Can come before the call returns.
    std::function<void(Slot slot, const std::string& error)> on_changed;
    bool changing() const { return !coming_.empty() || infusing_; }
    /// @}

    /// @name The pane
    /// @{
    void place(const RECT& r);
    void hide();
    PaneMode mode() const { return mode_; }
    void set_mode(PaneMode mode);
    /// Grid and skeleton are the model renderer's: not in Game 1:1.
    bool has_grid() const { return mode_ != PaneMode::Game11; }
    bool grid() const;
    void set_grid(bool on);
    bool skeleton() const;
    void set_skeleton(bool on);
    void reset_view();
    bool busy() const { return busy_ || building_ || changing(); }
    /// What the pane shows, for the line under it.
    std::string note() const;
    int composed_count() const { return composed_; }   ///< characters composed so far
    bool save_frame(const std::string& bmp_path, RECT& screen_rect);
    unsigned long long frames() const;
    /// Photo mode's subject: the composed character with every move, as the modes other than
    /// Game 1:1 show it (photo mode does not draw Game 1:1).
    shell::PhotoSource photo();
    /// @}

    /// @name The clip
    /// @{
    int clip() const { return pose_.clip; }
    bool playing() const { return pose_.kind == preview::Pose::Kind::Playing; }
    void play_clip(int clip);            ///< -1: the bind pose
    void toggle_playing();
    void pause_on_frame(int frame);
    void set_speed(float speed);
    int frame_count() const;             ///< at 30 frames a second; 1 with no clip
    int frame() const;
    float time() const;                  ///< seconds into the clip
    /// @}

private:
    bool shows_model() const;            ///< the composed character is on show
    int model_clip() const;              ///< the clip on show, among the composed character's; -1 = not there
    void pose_at(float seconds);         ///< the pose on the surface on show, the other one stopped
    void compose();
    float duration() const;
    void prepare(std::shared_ptr<const Editor::Plan> plan);
    void put_next();                     ///< one part of the character that is going on
    void infuse_next();                  ///< the infusion on one more of its pieces
    void started();
    /// Reads what @p wanted names on the worker, then @p change here. Both can run again.
    void change(Slot slot, uint32_t model, std::function<std::shared_ptr<const Editor::Wanted>()> wanted,
                std::function<bool(Editor&, std::string&)> change);

    Gw2Dat& dat_;
    std::string error_, compose_error_;
    std::unique_ptr<Game11Surface> game_;
    std::unique_ptr<ModelSurface> model_;
    std::unique_ptr<Editor> editor_;     // after game_: it draws there
    std::unique_ptr<ToolWorker> worker_;
    PaneMode mode_ = PaneMode::Game11;
    preview::Pose pose_;
    bool clock_on_model_ = false;
    bool stale_ = true, busy_ = false, fresh_ = true, building_ = false;
    unsigned generation_ = 0, build_ = 0, change_ = 0;
    struct Coming {
        unsigned change = 0;
        uint32_t model = 0;   // step()'s, 0 otherwise
    };
    std::map<Slot, Coming> coming_;   // changes being read
    struct Putting {
        unsigned build = 0;
        std::vector<std::string> notes;
    };
    std::optional<Putting> putting_;  // a character read and going on, part by part
    std::optional<std::vector<std::string>> untold_;   // notes of one that went on while a later build was on its way
    int composed_ = 0;
    bool infusing_ = false;
    unsigned infusion_ = 0;   // infuse()'s newest
    std::string infuse_error_;
    std::shared_ptr<std::atomic<bool>> photo_stop_;   // photo mode waits for no moves any more
    RECT at_{};
    bool placed_ = false;
};

} // namespace castlemist::ui::char_editor
