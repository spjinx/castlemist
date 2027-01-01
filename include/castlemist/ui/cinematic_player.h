/// @file
/// @brief The cinematic viewer's 3D view without its window: loads a scene's models and
///        its map, and draws the moments it is asked for.
///
/// The public calls run on the UI thread and never wait for the work. Each open() starts
/// threads of its own: one owns the CineView and draws, one loads, and a few help with the
/// map's models. What they find reaches the UI thread through Env::post. close() and
/// cancel() tell them to stop; a step that cannot be broken off (reading a map) ends in the
/// background and its result is dropped.
#pragma once

#include <array>
#include <cstdint>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/extract/cinematic_play.h"
#include "castlemist/render/cine_view.h"
#include "castlemist/render/world_view.h"

namespace castlemist::ui::shell {

/// Where a clip command stands inside the clips it plays.
struct CineClipPose {
    int clip = -1;         ///< index into the durations given; -1 = no clip
    double seconds = 0.0;  ///< inside that clip
};
/// The clip and the time inside it, @p time seconds after its start. @p durations: the
/// clips that play one after the other; the last one repeats unless @p once.
CineClipPose cine_clip_pose(const std::vector<double>& durations, double time, bool once);

/// The clips clip name @p token plays, one after the other, as indices into @p names; none when no
/// clip has that name. The first @p own of @p names are the model's, searched before the others:
/// those of the animation file the scene gives it.
std::vector<int> cine_find_clips(const std::vector<uint64_t>& names, size_t own, uint64_t token);

/// What the loading found out, for cine_missing().
struct CineLoadFacts {
    bool map_wanted = false;     ///< the scene plays in a map
    bool map_loaded = false;
    std::string map_why;         ///< why not
    int models_failed = 0;       ///< actors' models that did not load
    int models_empty = 0;        ///< actors' models without a mesh: effects only
    int clips_missing = 0;       ///< named clips their models do not have
    int props_failed = 0;        ///< map models that did not load
    int props_left = 0;          ///< map models not loaded: the limit, or Cancel
    bool cancelled = false;
};
/// What the view does not show, in plain words, "" when nothing is missing.
std::string cine_missing(const castlemist::extract::CinematicPlay& play, const CineLoadFacts& facts);
/// Why the scene has nothing to show in 3D; "" when it has something. @p map_why: why its map
/// is not there ("" while that is not known yet).
std::string cine_nothing_to_show(const castlemist::extract::CinematicPlay& play, const std::string& map_why = {});

/// The scene camera at @p time as the renderer's camera, always finite. False without a camera.
bool cine_scene_camera(const castlemist::extract::CinematicPlay& play, double time, castlemist::render::WorldCamera& out);
/// Whether the picture at @p now does not go on from the one at @p before: the scene cut in between, or the time jumped.
bool cine_jumps(const castlemist::extract::CinematicPlay& play, double before, double now);

/// The lamps @p m carries as it stands at @p world, posed by @p palette (render::actor_palette) @p seconds into its clip
/// @p clip (-1: at rest), and as strong as it is itself (@p opacity).
void cine_add_lamps(const ModelPreview& m, int clip, double seconds, const std::vector<float>& palette,
                    const std::array<float, 16>& world, float opacity, std::vector<castlemist::render::CineLamp>& out);

/// What the 3D view shows of the loading.
struct CinePlayerState {
    bool open = false;
    bool loading = false;        ///< something is still on its way
    bool ready = false;          ///< the actors are in: pictures can be asked for
    std::string phase;           ///< "Loading the map: 120 of 800 models"
    std::string error;           ///< nothing can be shown, and why
    std::string missing;         ///< cine_missing()
    bool map = false;            ///< the map is drawn
    castlemist::render::WorldCamera front;  ///< a camera that sees the actors, for a scene without one
    float size = 200.0f;         ///< how big the actors are, for the free camera's speed
    castlemist::render::WorldShading look = castlemist::render::WorldShading::Materials;  ///< the one chosen
    bool look_ready = true;      ///< the pictures have it; else they show Materials while it loads
    std::string look_note;       ///< what this look draws as Materials, or why it does not come
    uint64_t content = 0;        ///< goes up whenever a picture would look different
};

/// A picture to draw.
struct CineShot {
    double time = 0.0;
    castlemist::render::WorldCamera camera;
    int width = 0, height = 0;
    bool fades = false;  ///< with the scene's fades from and to a color
};
struct CinePicture {
    double time = 0.0;
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;  ///< empty: this one could not be drawn
};

class CinematicPlayer {
public:
    struct Env {
        std::string dat_path;
        /// The map file a scene's map path stands for; 0 when unknown, and why. Called on a worker.
        using MapFile = std::function<uint32_t(const std::wstring&, std::string& why)>;
        /// Asked at every open(), as the names may have come since. @p quit: stop waiting for them.
        std::function<MapFile(std::function<bool()> quit)> map_finder;
        std::function<void(std::function<void()>)> post;  ///< onto the UI thread
        std::function<void()> changed;                    ///< state() moved on
        /// How much of the game's finish the In-game look has, asked for each picture on the drawing thread. None: Medium.
        std::function<castlemist::render::PictureLook()> finish;
        std::function<void(CinePicture&&)> picture;       ///< the answer to a shot, also when it failed
    };
    explicit CinematicPlayer(Env env);
    /// Stops everything; the threads end by themselves (wait_idle).
    ~CinematicPlayer();
    CinematicPlayer(const CinematicPlayer&) = delete;
    CinematicPlayer& operator=(const CinematicPlayer&) = delete;

    /// Loads sequence @p sequence of @p view.
    void open(std::shared_ptr<const castlemist::extract::CinematicView> view, int sequence);
    /// How the pictures look; kept from scene to scene. Shader and In-game load the game's shaders
    /// first: until the actors have theirs, the pictures show Materials.
    void set_look(castlemist::render::WorldShading look);
    /// Stops the loading and keeps what is there.
    void cancel();
    /// Lets go of the scene.
    void close();
    /// Draws @p shot next; a shot not begun yet is replaced.
    void want(const CineShot& shot);

    const castlemist::extract::CinematicPlay& play() const;
    const CinePlayerState& state() const;
    /// No thread of the player runs any more, for tests.
    static bool idle();
    /// Waits for that, @p most at most: before the program ends.
    static bool wait_idle(std::chrono::milliseconds most);

private:
    struct Scene;
    static bool start(std::shared_ptr<Scene> scene, void (Scene::*run)());
    void card_lost();
    void start_look();
    void look_loaded();
    void look_done();
    void look_failed(const std::string& why);
    Env env_;
    std::shared_ptr<const castlemist::extract::CinematicView> view_;
    int sequence_ = -1;
    std::chrono::steady_clock::time_point lost_at_{};
    std::shared_ptr<Scene> scene_;
    std::shared_ptr<bool> alive_;
    castlemist::extract::CinematicPlay play_;
    CinePlayerState state_;
    castlemist::render::WorldShading look_ = castlemist::render::WorldShading::Materials;
    bool look_started_ = false;  ///< this scene loads or has the game's shaders
    bool look_broken_ = false;   ///< and they did not start
};

/// An Env for the archive at @p datPath that knows its maps by name; `post`, `changed` and
/// `picture` are the caller's. UI thread.
CinematicPlayer::Env cinematic_player_env(const std::string& datPath);

} // namespace castlemist::ui::shell
