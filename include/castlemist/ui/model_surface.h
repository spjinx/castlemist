/// @file
/// @brief A model view of its own for a tool window: the model renderer on a
///        child window, with the main view's orbit, zoom and display modes.
/// @ingroup ui
///
/// The Character Ripper's and the NPC catalogue's previews. A ModelSurface is a
/// bare child window (no border, no controls) that the tool places over a
/// placeholder of its own window, exactly as the shell places the main model
/// view. What it draws is castlemist::render, the renderer the main view uses, on
/// a view state of its own (castlemist/render/model_view.h): the same shading,
/// modes, grid, skeleton and animation code, another model, another camera.
/// Left drag orbits, the wheel zooms, a double click resets the view: the main
/// view's own mapping (model_view_input.h).
///
/// UI thread only. The model handed to set_model is kept alive by the surface.

#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/pose_edit.h"
#include "castlemist/extract/rider_scene.h"
#include "castlemist/render/model_view.h"
#include "castlemist/render/photo.h"
#include "castlemist/ui/character_view.h"
#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/preview_controls.h"

namespace castlemist::ui {

/// Gives @p model the bounding sphere the views frame their camera on, from its
/// vertices, when the one it carries does not hold them. A model read from the
/// archive has its own; one composed from parts (an NPC's dressed race body, a
/// ripped character) comes with the defaults, a unit sphere at the origin.
/// Returns whether the bounds changed.
bool fit_model_bounds(ModelPreview& model);

class ModelSurface {
public:
    /// The display modes the main model view offers, as its toolbar names them.
    enum class Mode { Full = 0, Plain = 1, Wireframe = 2, Shader = 3 };

    /// A hidden child of @p parent with its own renderer; null when no Direct3D 11
    /// device could be created.
    static std::unique_ptr<ModelSurface> create(HWND parent);
    ~ModelSurface();
    ModelSurface(const ModelSurface&) = delete;
    ModelSurface& operator=(const ModelSurface&) = delete;

    HWND window() const { return hwnd_; }
    /// Moves the surface over @p r (the parent's client pixels) and shows it.
    void place(const RECT& r);
    void hide();

    /// Shows @p model (uploaded now, framed, at rest); null clears the view.
    /// @p keep_view: the same subject composed anew (another look, another option), so
    /// the orbit and the zoom stay as the user left them; otherwise the view starts over.
    void set_model(std::shared_ptr<const ModelPreview> model, bool keep_view = false);
    /// One mesh of the model on show with other vertices (as many as it has).
    struct MeshVertices {
        size_t mesh = 0;   ///< index into ModelPreview::meshes
        std::vector<GVertex> vertices;
    };
    /// Draws @p meshes with these vertices from now on (another blend of their blend shapes);
    /// the view, the clip and the mode stay. False when they do not fit the model on show.
    bool update_vertices(const std::vector<MeshVertices>& meshes);
    bool has_model() const { return model_ != nullptr; }
    const ModelPreview* model() const { return model_.get(); }

    /// Frames the model on show by this box in place of its rest's, and starts the view over.
    void frame_box(const float lo[3], const float hi[3]);
    void reset_view();
    /// Two views of two models that turn together (Tools > Compare): one takes the other's camera.
    castlemist::render::Camera camera() const;
    void set_camera(const castlemist::render::Camera& camera);
    std::function<void(bool home)> on_view;   ///< the user turned or zoomed this view, or (home) reset it
    /// The game's camera before a character: while it is on it says where the camera is, and the
    /// mouse goes to it. Call camera_changed() after its camera was picked. With a free camera
    /// (photo mode) it is only the place to start from and to go back to.
    void set_character_view(std::shared_ptr<CharacterView> view) { character_ = std::move(view); }
    const std::shared_ptr<CharacterView>& character_view() const { return character_; }
    void camera_changed();
    void set_mode(Mode mode);
    Mode mode() const { return mode_; }
    /// The model carries the game's own materials, so Shader mode has something to draw.
    bool shader_available() const;
    void set_grid(bool on);
    bool grid() const;
    /// The model looks at the camera (render/aim_view.h); it stays so for the next model.
    void set_look_at_camera(bool on);
    bool looks_at_camera() const;
    bool can_look_at_camera() const;
    /// The armor on the model is in a fight (render/worn_view.h), and so is the next model's.
    void set_in_combat(bool on);
    bool in_combat() const;
    /// Something on this model looks otherwise in a fight.
    bool has_combat_look() const;
    /// The model stands on this ground (render/ground_view.h), this one and the next.
    void set_ground(const castlemist::extract::SlopedGround& ground);
    void set_skeleton(bool on);
    bool skeleton() const { return skeleton_; }
    bool has_skeleton() const;

    /// The model's animation clips. Clip -1 is the rest pose.
    int clip_count() const;
    std::string clip_name(int index) const;
    float clip_duration(int index) const;
    /// Poses the model with @p index and plays it (-1: back to rest, stopped).
    void play_clip(int index);
    int clip() const;
    bool playing() const;
    void set_playing(bool on);
    /// Replaces the model's clips by @p carrier's (no upload; at rest, stopped).
    void set_clips(const ModelPreview& carrier);
    /// Poses the model @p seconds into clip @p clip and leaves it there: for a caller
    /// with a clock of its own. A clip that is not there: the rest pose.
    void pose_clip(int clip, float seconds);
    /// Poses the clip on show at @p seconds (wrapped into the clip), paused or not.
    void seek(float seconds);
    /// How fast a playing clip runs, 0..8 times real time.
    void set_speed(float speed);
    float clip_time() const;

    /// The view's own light (preview_controls.h): every display mode, Shader too.
    void set_light(const preview::Light& light);
    const preview::Light& light() const { return light_; }

    /// All a second view needs to show what this one shows.
    struct Snapshot {
        std::shared_ptr<const ModelPreview> model;
        std::vector<MeshVertices> moved;   ///< what update_vertices() changed since
        Mode mode = Mode::Full;
        preview::Light light;
        castlemist::render::Camera camera{};
        bool home = true;                  ///< nobody turned or zoomed this view yet
        int clip = -1;
        float time = 0;
        bool playing = false;
        bool in_combat = false;
        std::shared_ptr<const castlemist::extract::PoseEditor> by_hand;   ///< bent by the user, over the clip
        /// Only the main model view has these (shell_model_photo.cpp).
        std::optional<castlemist::render::ModelLook> look;
        std::optional<castlemist::render::StudioLight> studio;
        std::shared_ptr<const castlemist::extract::RiderScene> riders;   ///< render/riders.h
    };
    Snapshot snapshot() const;
    void show(const Snapshot& what);
    void set_look(const castlemist::render::ModelLook& look);
    void set_studio_light(const castlemist::render::StudioLight& light);
    castlemist::render::StudioLight studio_light() const;
    /// The model on show was changed where it is: its materials and textures are read again.
    void refresh_materials();
    /// Grows with every model and every vertex change: a second view looks again then.
    unsigned version() const { return version_; }

    /// Runs @p what with this view current, for render/pose_view.h, and draws again after it when it
    /// @p edits. False, and nothing was run: no model, or an edit while a picture is being taken.
    bool in_view(const std::function<void()>& what, bool edits);

    /// @name Photo mode (render/photo.h)
    /// @{
    void set_backdrop(const castlemist::render::Backdrop& backdrop);
    /// The right button (or Shift with the left) moves the model across the frame, a drag
    /// turns it about the middle of the frame, and keys go to on_key first.
    void set_free_camera(bool on) { free_camera_ = on; }
    std::function<bool(WPARAM key)> on_key;   ///< a key pressed over this view; true: taken
    void turn(float yaw, float pitch);        ///< radians, as a drag to the right and down
    void zoom(float factor);
    void move(float right, float up);         ///< parts of the frame's height
    /// Starts a picture of the view; the view stands still until it is done or dropped.
    bool begin_photo(int width, int height, bool clear, std::string& error);
    /// The next frame of it. False when it failed (@p error); it is dropped then.
    bool step_photo(std::string& error);
    bool photo_done() const { return shot_ && shot_->done(); }
    float photo_progress() const { return shot_ ? shot_->progress() : 0.0f; }
    castlemist::render::PhotoSums take_photo();   ///< and the view goes on
    void drop_photo();

    /// Soft light (render/soft_light.h) needs the view's picture with parts of its light off.
    bool can_soft_light() const;
    /// Starts it at the view's size, for a picture of @p width x @p height. The view goes on: change()
    /// tells whether it still shows the same.
    bool begin_layers(int width, int height, bool clear, bool floor, std::string& error);
    bool step_layers(std::string& error);
    bool layers_done() const { return layers_ && layers_->done(); }
    struct LayerShot {
        castlemist::render::PhotoLayers layers;
        std::shared_ptr<const castlemist::render::soft::Scene> scene;
        float time = -1;
    };
    LayerShot take_layers();
    void drop_layers() { layers_.reset(); }
    /// As begin_photo(), for a picture with soft light at the moment @p time; take_layer_photo() ends it.
    bool begin_layer_photo(int width, int height, bool clear, bool floor, float time, std::string& error);
    LayerShot take_layer_photo();
    /// Another number when the view shows anything else (render::picture_key).
    uint64_t change();
    /// Shows @p picture, a picture of the view as it is now, until the view changes. Null: takes it away.
    void set_still(const castlemist::render::PhotoPixels* picture);
    bool has_still() const;
    bool dragging() const { return dragging_; }
    /// @}

    /// What the view shows, for a status line.
    struct Stats {
        int meshes = 0, triangles = 0, vertices = 0, joints = 0, clips = 0, textures = 0;
    };
    Stats stats() const;

    /// The frame as last drawn, written to @p bmp_path (a 24-bit BMP), with the
    /// surface's place on the screen in @p screen_rect: for the screenshot tour
    /// (PrintWindow cannot read a D3D surface). False when it is not on show.
    bool save_frame(const std::string& bmp_path, RECT& screen_rect);

    /// How many frames the surface has drawn (the tour checks a preview drew).
    unsigned long long frames() const { return frames_; }

private:
    ModelSurface() = default;
    static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT handle(UINT msg, WPARAM wparam, LPARAM lparam);
    void sync_timer();
    void redraw();
    void check_device();
    bool game_camera() const { return character_ && character_->on(); }
    void place_camera();

    struct ViewDeleter {
        void operator()(void* view) const;
    };
    HWND hwnd_ = nullptr;
    std::unique_ptr<void, ViewDeleter> view_;   // castlemist::render::View
    std::shared_ptr<const ModelPreview> model_;
    std::vector<MeshVertices> moved_;                      // over model_'s own vertices
    std::unique_ptr<castlemist::render::PhotoShot> shot_;  // holds the view still; made on view_'s device
    std::unique_ptr<castlemist::render::PhotoShot> layers_;   // does not
    uint64_t still_of_ = 0;                                // the change() the still shows
    unsigned version_ = 0;
    std::shared_ptr<CharacterView> character_;
    bool free_camera_ = false;
    bool at_place_ = true;                                 // a free camera nobody moved from character_'s place
    bool moving_ = false;                                  // the drag moves the view instead of turning it
    float aspect() const;   ///< the client area's width / height
    Mode mode_ = Mode::Full;
    preview::Light light_;
    bool skeleton_ = false;
    bool dragging_ = false;
    FrameTicker ticker_{[this] { redraw(); }};   ///< on only while something moves by itself
    float speed_ = 1.0f;
    ULONGLONG last_loss_ = 0;   // the graphics device was taken away (device_lost.cpp)
    bool down_ = false;         // and none came back: tried again with the next model
    POINT drag_last_{};
    unsigned long long frames_ = 0;
};

} // namespace castlemist::ui
