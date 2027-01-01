/// @file
/// @brief One open scene of the cinematic player: what its threads share. The player and the loading are
///        in cinematic_player.cpp, the Shader and In-game looks in cinematic_looks.cpp.
/// @warning Not a public header -- internal to `src/ui/`.
#pragma once

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/extract/clip_visibility.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/render/cine_view.h"
#include "castlemist/ui/cinematic_player.h"
#include "castlemist/world/prop_swaps.h"
#include "castlemist/world/world_scene.h"

namespace castlemist::ui::shell {

/// Held by each thread of the cinematic viewer: CinematicPlayer::wait_idle waits for them.
struct CinematicLive {
    CinematicLive();
    ~CinematicLive();
};

inline constexpr int kActorTexture = 1024;            ///< an actor's textures, at most
inline constexpr size_t kTextureBudget = 1u << 30;    ///< bytes of map textures at full size; smaller ones after
inline constexpr size_t kPendingBytes = 192u << 20;   ///< texture bytes waiting for the card, at most

/// An actor's model with only the clips the scene names.
struct ActorModel {
    std::shared_ptr<ModelPreview> model;
    std::map<uint64_t, std::vector<int>> clips;  ///< token -> clips, one after the other
    castlemist::extract::PartVisibility parts;   ///< what a clip shows and hides
    int gpu = -1;
};
/// The model file and the file of further clips.
using ActorKey = std::pair<uint32_t, uint32_t>;

/// Takes out the meshes with no material (editor helpers), and the far stand-ins, which lie over the real meshes;
/// those stay if the model has nothing else.
void cine_drop_standins(ModelPreview& m);
/// The model's diffuse textures, each once.
std::vector<uint32_t> cine_diffuse_files(const ModelPreview& m);
std::shared_ptr<const CappedTexture> cine_decode(Gw2Dat& dat, uint32_t id, int most);

/// Runs @p work on this thread and up to half the processor's others, and waits for all.
void cine_share_work(const std::function<void()>& work);

/// It lives as long as the last of its threads.
struct CinematicPlayer::Scene {
    std::atomic<bool> stop{false};         ///< let go of everything
    std::atomic<bool> enough{false};       ///< load no more
    std::atomic<bool> enough_look{false};  ///< the same for a look
    castlemist::extract::CinematicPlay play;
    CinematicPlayer::Env::MapFile map_file;
    std::function<castlemist::render::PictureLook()> finish;
    std::string dat_path;
    std::function<void(std::function<void(CinematicPlayer&)>)> post;

    std::mutex m;
    std::condition_variable cv, room;
    std::deque<std::function<void()>> todo;  ///< for the drawing thread
    size_t pending = 0;                      ///< texture bytes in `todo`
    bool has_shot = false;
    CineShot shot;

    std::atomic<castlemist::render::WorldShading> look{castlemist::render::WorldShading::Materials};
    std::atomic<bool> game_ready{false};     ///< Shader and In-game can be drawn

    // The drawing thread's own. `models` stays as it is once the actors are in.
    castlemist::render::CineView view;
    std::map<ActorKey, ActorModel> models;
    bool floor = false, map = false;
    std::array<float, 3> floor_at{};
    float floor_cell = 100.0f;
    castlemist::render::WorldCamera last;    ///< the last picture's
    double last_time = -1.0;                 ///< ... and its time in the scene
    bool building = false;                   ///< game materials wait to be built on the card
    int waiting = -1;                        ///< how many did, the last time
    int shown = 0;                           ///< built() at the last picture
    std::string note;                        ///< CinePlayerState::look_note as last told

    // The loading threads': what a look loaded later starts from.
    std::shared_ptr<Gw2Dat> dat;
    std::shared_ptr<const castlemist::world::WorldScene> world;
    uint32_t world_file = 0;
    castlemist::world::PropSwaps swaps;
    std::vector<uint32_t> order;             ///< the map's models that are loaded, the nearest first
    std::mutex kept_m;
    std::vector<castlemist::render::WorldModelLoad> kept;   ///< the map's models, until a look has them
    std::vector<castlemist::render::WorldEffectLoad> lamps;    ///< those the map's props carry, likewise (kept_m)
    std::mutex claims_m;
    std::set<uint32_t> claims;               ///< textures decoded, or being decoded
    size_t spent = 0;                        ///< bytes of the map's

    bool quit() const { return stop.load() || enough.load(); }
    bool quit_look() const { return stop.load() || enough_look.load(); }
    bool claim(uint32_t id) {
        std::lock_guard<std::mutex> lock(claims_m);
        return id && claims.insert(id).second;
    }
    std::shared_ptr<const CappedTexture> decode_actor(uint32_t id);
    std::shared_ptr<const CappedTexture> decode_map(uint32_t id);
    /// @p own and what the placements of map model @p model have in its place.
    std::vector<uint32_t> files_of(uint32_t model, const castlemist::world::BlitSlots& slots, uint32_t own) const;

    void draw_later(std::function<void()> f, size_t bytes = 0);
    void fail(const std::string& why);
    void phase(const std::string& text);

    void draw_loop();
    void take_shot(const CineShot& s);
    /// The In-game look's. A scene that lies over the screen has none, as in the game.
    castlemist::render::PictureLook picture() const;
    /// A slice of building the game's materials. False when there is nothing to do for now.
    bool build_some();
    int built() const;   ///< game materials on the card so far
    /// Tells the player what a look draws as Materials, when that changed.
    void tell_note();
    void load();
    void load_actors(CineLoadFacts& facts);
    void load_map(uint32_t file, CineLoadFacts& facts);
    std::vector<uint32_t> props_by_distance(const castlemist::world::WorldScene& s) const;
    /// What Shader and In-game need besides: after load(), on a thread of its own.
    void load_look();
};

} // namespace castlemist::ui::shell
