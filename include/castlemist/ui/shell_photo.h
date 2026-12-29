/// @file
/// @brief Photo mode: a character or model posed, lit and framed in a view of its own, and
///        saved as a PNG bigger than that view, with a clear background if wanted.
/// @ingroup ui
///
/// PhotoTool is the controller; the window is src/shell/photo_window.cpp over
/// src/shell/ui/photo.slint. It never touches the view it was opened from: it shows the same
/// model, dyes and face in a ModelSurface of its own and starts from the same light, camera
/// and pose, so nothing set here can stay behind there. It follows that view while both are
/// open (another look, a face slider): poll().
///
/// UI thread only, but for save_photo().

#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/render/photo.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/preview_controls.h"

namespace castlemist::ui {
class ToolWorker;
}

namespace castlemist::ui::shell {

/// Where a photo's subject comes from.
struct PhotoSource {
    std::string name;                       ///< for the title and the file name
    std::function<ModelSurface*()> view;    ///< the view it was opened from; null, or empty: none
    /// The same subject with every move it has, made in the background: the callback runs on the
    /// UI thread with it, or with the reason there is none. Null: the model has all there are.
    using Loaded = std::function<void(std::shared_ptr<const ModelPreview> model, const std::string& error)>;
    std::function<void(Loaded done)> load;
    std::function<void()> stop_load;        ///< nobody waits for it any more
};

/// A pose to pick: a clip, or the rest pose (clip -1).
struct PhotoPose {
    int clip = -1;
    std::string label;      ///< "Sit" for an emote, else the clip's name
    std::string clip_name;
    bool emote = false;
    float seconds = 0;
};
/// The rest pose, the player emotes by name, then every other clip by name; only those with
/// every word of @p filter in the label or the clip's name.
std::vector<PhotoPose> photo_poses(const std::vector<std::string>& clips, const std::vector<float>& seconds,
                                   const std::string& filter);

struct PhotoSize {
    const char* label;
    int width, height;
};
const std::vector<PhotoSize>& photo_sizes();

/// Ready-made light. The first one is the light of the view the photo was opened from.
struct PhotoLight {
    const char* label;
    preview::Light light;
};
const std::vector<PhotoLight>& photo_lights();

/// Writes @p picture to @p path as a PNG (without an alpha channel unless @p clear). "" when it
/// is there, else why not, in plain words. The file at @p path stays as it was when it fails.
std::string save_photo(const castlemist::render::PhotoPixels& picture, bool clear, const std::wstring& path);

/// "#RRGGBB" (the # is optional) as 0xRRGGBB.
std::optional<uint32_t> parse_colour(const std::string& text);

class PhotoTool {
public:
    enum Change : unsigned { Poses = 1, Pose = 2, Light = 4, Background = 8, Size = 16, Status = 32, Look = 64 };
    enum class Backing { Colour, Gradient, Clear };
    enum class Busy { No, Shooting, Asking, Saving };

    PhotoTool(HWND top, PhotoSource source);
    ~PhotoTool();
    PhotoTool(const PhotoTool&) = delete;
    PhotoTool& operator=(const PhotoTool&) = delete;

    std::function<void(unsigned changes)> on_change;
    std::function<void()> on_leave;   ///< Esc over the picture
    /// Shows the source's model and starts loading its moves.
    void start();
    /// Looks whether the source's view shows something else now. Call it a few times a second.
    void poll();

    ModelSurface* surface() { return surface_.get(); }
    const std::string& name() const { return source_.name; }
    const std::string& status() const { return status_; }
    Busy busy() const { return busy_; }
    float progress() const { return busy_ == Busy::Shooting && surface_ ? surface_->photo_progress() : -1.0f; }

    /// @name Pose
    /// @{
    const std::vector<PhotoPose>& poses() const { return poses_; }
    bool loading_poses() const { return loading_; }
    void set_filter(const std::string& text);
    int pose_row() const;               ///< the pose on show among poses(); -1: filtered out
    void pick_pose(int row);            ///< and plays it
    std::string pose_name() const;
    bool has_clip() const;
    bool playing() const;
    void toggle_playing();
    int frame_count() const;            ///< at 30 a second
    int frame() const;
    void set_frame(int frame);          ///< and stops there
    /// @}

    /// @name Camera
    /// @{
    void turn(float yaw_degrees, float pitch_degrees);
    void zoom(float factor);
    void move(float right, float up);
    void reset_view();
    bool key(WPARAM vk, bool shift);    ///< arrows, + and -, Home, Esc; true: taken
    /// @}

    /// @name Background, light, look
    /// @{
    Backing background() const { return background_; }
    void set_background(Backing kind);
    uint32_t colour(int which) const { return colours_[which ? 1 : 0]; }   ///< 0: the colour, or the top; 1: the bottom
    void set_colour(int which, uint32_t rgb);
    const preview::Light& light() const { return light_; }
    void set_light(const preview::Light& light);
    int light_preset() const { return light_preset_; }   ///< -1: moved by hand
    void pick_light(int preset);
    bool in_game_look_available() const;
    bool in_game_look() const;
    void set_in_game_look(bool on);
    /// @}

    /// @name Picture
    /// @{
    int width() const { return width_; }
    int height() const { return height_; }
    int size_row() const;               ///< among photo_sizes(); -1: a size of the user's own
    void set_size(int width, int height);
    /// The biggest rectangle of the picture's shape in the middle of @p host.
    RECT frame_in(const RECT& host) const;
    /// Takes the picture as it is now, then asks where it goes, then writes it.
    void save();
    /// Asks for the file (on a thread of its own, so the app goes on); the tests put theirs here.
    static std::function<std::optional<std::wstring>(HWND owner, const std::wstring& file)> ask;
    /// @}

private:
    struct Held {
        std::string clip;   ///< "": the rest pose
        float time = 0;
        bool playing = false;
    };
    void emit(unsigned changes);
    void say(std::string text);
    void show_source(bool first);
    void load_moves();
    void loaded(std::shared_ptr<const ModelPreview> model, const std::string& error);
    Held held() const;
    void hold(const Held& pose);
    void fill_poses();
    void apply_backdrop();
    void shoot();
    void ask_and_write(castlemist::render::PhotoSums sums);

    HWND top_ = nullptr;
    PhotoSource source_;
    std::unique_ptr<ModelSurface> surface_;
    std::unique_ptr<ToolWorker> worker_;
    std::shared_ptr<const ModelPreview> shown_;   ///< the source's model
    unsigned seen_ = 0;                           ///< its view's version()
    unsigned load_ = 0;                           ///< the newest load asked for
    bool loading_ = false;
    std::vector<std::string> clip_names_;
    std::vector<float> clip_seconds_;
    std::vector<PhotoPose> poses_;
    std::string filter_, status_;
    preview::Light light_, source_light_;
    int light_preset_ = 0;
    Backing background_ = Backing::Gradient;
    uint32_t colours_[2] = {0x5b6b86, 0x1b1f29};
    int width_ = 1920, height_ = 1080;
    Busy busy_ = Busy::No;
    bool clear_shot_ = false;
    struct Asking;
    std::shared_ptr<Asking> asking_;              ///< the file window is open
    std::shared_ptr<int> life_ = std::make_shared<int>(0);
};

} // namespace castlemist::ui::shell
