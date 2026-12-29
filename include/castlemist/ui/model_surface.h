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
#include <string>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/render/model_view.h"
#include "castlemist/render/photo.h"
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

    void reset_view();
    void set_mode(Mode mode);
    Mode mode() const { return mode_; }
    /// The model carries the game's own materials, so Shader mode has something to draw.
    bool shader_available() const;
    void set_grid(bool on);
    bool grid() const;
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
    };
    Snapshot snapshot() const;
    void show(const Snapshot& what);
    /// Grows with every model and every vertex change: a second view looks again then.
    unsigned version() const { return version_; }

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

    struct ViewDeleter {
        void operator()(void* view) const;
    };
    HWND hwnd_ = nullptr;
    std::unique_ptr<void, ViewDeleter> view_;   // castlemist::render::View
    std::shared_ptr<const ModelPreview> model_;
    std::vector<MeshVertices> moved_;                      // over model_'s own vertices
    std::unique_ptr<castlemist::render::PhotoShot> shot_;  // holds the view still; made on view_'s device
    unsigned version_ = 0;
    bool free_camera_ = false;
    bool moving_ = false;                                  // the drag moves the view instead of turning it
    float aspect() const;   ///< the client area's width / height
    Mode mode_ = Mode::Full;
    preview::Light light_;
    bool skeleton_ = false;
    bool dragging_ = false;
    bool ticking_ = false;
    float speed_ = 1.0f;
    ULONGLONG last_loss_ = 0;   // the graphics device was taken away (device_lost.cpp)
    bool down_ = false;         // and none came back: tried again with the next model
    POINT drag_last_{};
    unsigned long long frames_ = 0;
};

} // namespace castlemist::ui
