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

#include "castlemist/extract/foot_pose.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ui/char_editor.h"
#include "castlemist/ui/char_history.h"
#include "castlemist/ui/char_random.h"
#include "castlemist/ui/character_view.h"
#include "castlemist/ui/model_sounds.h"
#include "castlemist/ui/preview_controls.h"
#include "castlemist/ui/shell_photo.h"

namespace castlemist::ui {
class Game11Surface;
class CharacterExporter;
class ModelSurface;
class ToolWorker;
}

namespace castlemist::ui::shell {
class MoveHearing;
class MoveSession;
}

namespace castlemist::ripper {
class MovePad;
struct MoveModel;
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
    /// The editor. Change the character through edit(), not here. Not its clip
    /// calls either: the pane keeps the clock.
    Editor& editor() { return *editor_; }
    const Editor& editor() const { return *editor_; }
    bool live() const { return editor_ && !putting_ && !dressing_ && editor_->live(); }
    /// @p fn changes the character at once: a color, a slider, a piece hidden. One step for undo(), when it changed
    /// anything. @p held: a slider that is still held, whose whole way is one step. Nothing without a character.
    void edit(const std::function<void(Editor&)>& fn, bool held = false);
    /// The same after a change through editor(): the pane draws it, and undo() has it.
    void edited(bool held = false);
    /// Starts Editor::set_race / load_manifest: the slow half on the worker, the rest here when
    /// it is done, a part at a time, then on_built. The picture stays until then. A second build() drops
    /// the first; the clip goes back to the bind pose, the view starts over. False + @p error
    /// (and no on_built) when there is no such race. @p what names the step for undo(), "" for the race.
    bool build(int race, std::string& error);
    bool build(const character::CharacterManifest& manifest, const ripper::AssemblyOptions& look, std::string& error,
               character::WornOutfit outfit = {}, std::shared_ptr<const Extras> extras = nullptr, const std::string& what = {});
    bool building() const { return building_; }
    /// A build ended: @p error is empty when the character is there, @p notes names what was left out.
    std::function<void(const std::string& error, const std::vector<std::string>& notes)> on_built;

    /// @name A slot's change
    /// Editor::apply(), step() and remove() with their slow half on the worker: the slot keeps what
    /// it holds until then, and on_changed says how it went. A newer change of the same slot drops
    /// an older one still being read; a build drops them all. Steps asked for in a row add up.
    /// A weapon that leaves no room in the other hand takes that one off, in the same step (Editor::make_room()).
    /// @{
    void wear(Slot slot, const SlotRequest& request);
    void step(Slot slot, int direction);
    void remove(Slot slot);
    /// Puts the infusion with item @p id on, 0 = none: read on the worker, then a piece at a time.
    void infuse(uint32_t id);
    /// It is on (or @p error says why not).
    std::function<void(const std::string& error)> on_infused;
    /// Puts a guild emblem on what has a place for one; an empty one takes it off. Drawn on the worker.
    void wear_emblem(const castlemist::character::GuildEmblem& emblem);
    std::function<void(const std::string& error)> on_emblem;
    /// A change ended: @p error is empty when it is on the character. Can come before the call returns.
    std::function<void(Slot slot, const std::string& error)> on_changed;
    /// Puts weapon set @p set in the hands (Editor::weapon_set()), its weapons read on the worker. No step for undo:
    /// it is what is looked at. on_weapon_set when it is there. Not while something else is being read.
    void show_weapon_set(int set);
    std::function<void(const std::string& error)> on_weapon_set;
    bool changing() const { return !coming_.empty() || infusing_ || infusing_on_ || picking(); }
    /// @}

    /// @name Random picks
    /// Read on the worker, then put on a part at a time while the picture holds still. A second pick that
    /// comes while one is still being read takes its place.
    /// @{
    /// @p rows: the wardrobe's list for this race.
    void randomize(RandomPick what, const std::vector<WardrobeRow>& rows);
    /// Puts other dyes on (Editor::Picks::slot_dyes, ::outfit_dyes; char_dyes.h): one step.
    void dye(const Editor::Picks& dyes);
    bool picking() const { return picking_ || dressing_; }
    /// The same seed gives the same picks from here on. Without one, each start has its own.
    void seed(uint64_t seed) { dice_ = Dice(seed); }
    /// A pick is on: the slots it touched, and what did not go on (@p error, else empty).
    std::function<void(const std::vector<Slot>& slots, const std::string& error)> on_picked;
    /// @}

    /// @name Undo and redo
    /// The one way back for everything that changes the character, a new race and a whole new character too. A step
    /// is the character after it (Editor::State): going there reads and puts on only what differs. A new change drops
    /// what was undone. The camera, the clip and the pose are no steps. While something is still being read, undo()
    /// stops that instead, and the character stays as it is. Asked for again while one is on its way, they add up.
    /// @{
    void undo() { go(-1); }
    void redo() { go(1); }
    bool can_undo() const;
    bool can_redo() const;
    /// What the next one takes back or does again ("Chest armor"); "" for nothing, and for what is still being read.
    std::string undo_what() const;
    std::string redo_what() const;
    /// The same for a button: "Undo: Chest armor (Ctrl+Z)".
    std::string undo_tip() const;
    std::string redo_tip() const;
    /// The character is as it was at that step (or @p error says why not). @p what: the step.
    std::function<void(const std::string& what, bool redo, const std::string& error)> on_undone;
    /// undo() stopped something that was still being read: a slot's change, else a pick or an infusion.
    std::function<void(std::optional<Slot> slot)> on_stopped;
    /// What the window knows of the character on show and wants back with it. Goes along to the next steps.
    void keep(std::shared_ptr<const void> what);
    std::shared_ptr<const void> kept() const { return history_.empty() ? nullptr : history_.now().kept; }
    /// Ends an undo or redo that is still being read, here and now. For what reads the character and then builds
    /// another from it; everything in this class does so by itself.
    void settle();
    /// @}

    /// @name Files
    /// @{
    /// The Character Ripper's exports (char_export.h), of the character on show: with the weapon set in its hands.
    CharacterExporter& exporter() { return *exporter_; }
    std::function<void(const std::string& text)> on_export_said;   ///< its status line
    std::function<void()> on_export_busy;
    /// @}

    /// @name The pane
    /// @{
    /// A key pressed while the pane has the keyboard, as after a click into it; true: taken.
    std::function<bool(WPARAM key)> on_key;
    void place(const RECT& r);
    void hide();
    PaneMode mode() const { return mode_; }
    void set_mode(PaneMode mode);
    /// Grid and skeleton are the model renderer's: not in Game 1:1.
    bool has_grid() const { return mode_ != PaneMode::Game11; }
    bool grid() const;
    void set_grid(bool on);
    /// The character stands on this ground (extract/foot_pose.h), in every mode, and so does the next.
    void set_ground(const castlemist::extract::SlopedGround& ground);
    const castlemist::extract::SlopedGround& ground() const { return ground_; }
    /// The armor is in a fight, in every mode, and so is the next character's.
    void set_in_combat(bool on);
    bool in_combat() const { return in_combat_; }
    /// Something it wears looks otherwise in a fight.
    bool has_combat_look() const;
    bool skeleton() const;
    void set_skeleton(bool on);
    void reset_view();
    /// Free, or one of the game's cameras: the same in every mode, turned and zoomed alike.
    CharacterView::Camera camera() const { return view_->camera(); }
    void set_camera(CharacterView::Camera camera);
    /// Where the character stands and how it is turned.
    const CharacterView& view() const { return *view_; }
    /// @name Two characters side by side
    /// @{
    /// Somebody turned or zoomed this one, or picked another camera for it.
    void on_turned(std::function<void()> tell) { view_->on_moved = std::move(tell); }
    /// Turned and zoomed as @p other is, the same camera.
    void follow_view(const CharCreator& other);
    /// The same display mode, clip and moment as @p other has, where this race has that clip.
    void follow_pose(const CharCreator& other);
    /// @}
    bool busy() const { return busy_ || building_ || changing(); }
    /// What the pane shows, for the line under it.
    std::string note() const;
    int composed_count() const { return composed_; }   ///< characters composed so far
    bool save_frame(const std::string& bmp_path, RECT& screen_rect);
    unsigned long long frames() const;
    /// Photo mode's subject: the composed character with every move, as the modes other than
    /// Game 1:1 show it (photo mode does not draw Game 1:1).
    shell::PhotoSource photo();
    /// The composed character as those modes show it now; null in Game 1:1, and while it is put together.
    const ModelSurface* model_view() const;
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
    /// Plays what the clip passed since the last call, while the sounds are on (model_sounds.h): call it on
    /// every frame of a playing clip, and when the clip or the clothes change.
    void follow_sounds();
    void stop_sounds();
    std::string sound_note() const;
    /// @}

    /// @name Moving about
    /// The round pad of the model viewer's "Move" panel (ripper/move_pad.h) on this character. It goes on while
    /// clothes, weapons and the look change; a clip, or another race without such moves, ends it. No step for undo.
    /// @{
    void move_about(bool on);
    bool moving_about() const { return moving_; }
    /// The movement tree that plays; null while it is read, and for a race without one: move_note() says which.
    const ripper::MovePad* pad() const { return pad_.get(); }
    const ripper::MoveModel* moves() const { return moves_.get(); }
    const std::string& move_note() const { return move_note_; }
    void ask(float right, float ahead);  ///< where to and how fast, metres a second
    /// One of MoveModel::stances. Until one is picked it is the one of the weapons in the hands.
    void set_stance(char stance);
    std::function<void()> on_moves;      ///< it began, ended, or its moves are there
    std::function<void()> on_moved;      ///< some times a second while it goes on
    /// @}

private:
    bool shows_model() const;            ///< the composed character is on show
    int model_clip() const;              ///< the clip on show, among the composed character's; -1 = not there
    void pose_at(float seconds);         ///< the pose on the surface on show, the other one stopped
    void compose();
    float duration() const;
    void prepare(std::shared_ptr<const Editor::Plan> plan, const std::string& what, bool travels = false);
    void put_next();                     ///< one part of the character that is going on
    void infuse_next();                  ///< the infusion on one more of its pieces
    void begun();
    void started(const std::string& what);
    void redraw();
    void record(const std::string& what, bool held = false);
    /// Reads what @p wanted names on the worker, then @p change here. Both can run again.
    void change(Slot slot, uint32_t model, std::function<std::shared_ptr<const Editor::Wanted>()> wanted,
                std::function<bool(Editor&, std::string&)> change);
    void dress(std::shared_ptr<const Editor::Change> change, const std::string& what);
    void put_on(const std::shared_ptr<const Editor::Change>& change, std::shared_ptr<Editor::Stock> parts, const std::string& what);
    void dress_next();                   ///< one part of a pick that is going on
    void finish_dressing();              ///< all that is left of it, now
    void go(int steps);
    void travel();                       ///< to the state going_ says
    void travelled(const std::string& what, const std::string& error);
    void read_moves(char stance);
    void moves_read();
    void begin_mix(bool game, bool model);   ///< the pad poses these views from here on
    void move_step();
    void stop_moving();
    void follow_weapons();               ///< another stance for other weapons
    SoundWearer sound_wearer_now();
    SoundGear sound_gear_now();
    bool stop_coming();                  ///< the newest change still being read

    Gw2Dat& dat_;
    std::string error_, compose_error_;
    std::shared_ptr<CharacterView> view_ = std::make_shared<CharacterView>();   // both surfaces'
    std::unique_ptr<Game11Surface> game_;
    castlemist::extract::SlopedGround ground_;
    bool in_combat_ = false;
    std::unique_ptr<ModelSurface> model_;
    std::unique_ptr<Editor> editor_;     // after game_: it draws there
    std::unique_ptr<ToolWorker> worker_;
    PaneMode mode_ = PaneMode::Game11;
    preview::Pose pose_;
    float speed_ = 1.0f;
    std::unique_ptr<CharacterSounds> sounds_;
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
        std::string what;
        bool travels = false;   // an undo's: its race, before its pieces
    };
    std::optional<Putting> putting_;  // a character read and going on, part by part
    std::optional<std::vector<std::string>> untold_;   // notes of one that went on while a later build was on its way
    int composed_ = 0;
    bool infusing_ = false, infusing_on_ = false;   // one is being read; one goes on, piece by piece
    unsigned infusion_ = 0;   // infuse()'s newest
    unsigned infusion_at_ = 0, pick_at_ = 0;   // when they were asked for, counted with change_
    std::string infuse_error_;
    unsigned emblem_ = 0;     // wear_emblem()'s newest
    Dice dice_;
    bool picking_ = false;    // a pick, or an undo, is being read
    unsigned pick_ = 0;       // the newest
    std::shared_ptr<const Editor::Change> reading_;   // what is being read
    std::shared_ptr<std::atomic<bool>> pick_stop_;
    struct Dressing {
        std::vector<Slot> slots;
        std::string what, error;
    };
    bool turning_ = false;               // the pick is a weapon set that comes into the hands
    std::optional<Dressing> dressing_;   // a pick read and going on, part by part
    struct Shown {
        std::shared_ptr<const Editor::State> state;
        std::shared_ptr<const void> kept;   // the window's
    };
    History<Shown> history_;
    int going_ = 0;           // steps an undo (below 0) or a redo on its way goes
    int asked_ = 0;           // asked for meanwhile
    std::shared_ptr<std::atomic<bool>> photo_stop_;   // photo mode waits for no moves any more
    RECT at_{};
    bool placed_ = false;
    std::unique_ptr<shell::MoveSession> move_session_;
    std::shared_ptr<const ripper::MoveModel> moves_;
    std::unique_ptr<ripper::MovePad> pad_;
    std::unique_ptr<shell::MoveHearing> hearing_;
    bool moving_ = false, stance_picked_ = false;
    char stance_ = 0;                    // asked for, 0 = the race's first
    uint32_t moves_rig_ = 0;             // whose moves are there, or on their way
    float gone_ahead_ = 0, gone_aside_ = 0;   // how far the ground has passed, inches
    float told_ = 0;                     // seconds since on_moved
    ULONGLONG stepped_ = 0;
    std::string move_note_;
    std::unique_ptr<CharacterExporter> exporter_;   // last: it asks for the character
};

} // namespace castlemist::ui::char_editor
