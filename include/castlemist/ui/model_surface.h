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

#include <memory>
#include <string>

struct ModelPreview;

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

    struct ViewDeleter {
        void operator()(void* view) const;
    };
    HWND hwnd_ = nullptr;
    std::unique_ptr<void, ViewDeleter> view_;   // castlemist::render::View
    std::shared_ptr<const ModelPreview> model_;
    float aspect() const;   ///< the client area's width / height
    Mode mode_ = Mode::Full;
    bool skeleton_ = false;
    bool dragging_ = false;
    bool ticking_ = false;
    POINT drag_last_{};
    unsigned long long frames_ = 0;
};

} // namespace castlemist::ui
