/// @file
/// @brief The Map window's worker threads: the world loader, the collision
///        index builder and the model pool (map_window_loader.cpp).
///
/// Every result goes back to the window as a PostMessage whose lparam is a
/// heap payload the window takes ownership of. Each payload carries the
/// window generation it was started for; the window drops (and frees) any
/// payload whose generation is not its own, and a worker stops as soon as the
/// current generation moves on (WM_DESTROY bumps it). A worker never touches
/// the window beyond IsWindow + PostMessage, and frees the payload itself when
/// the post cannot be made.
///
/// @warning Not a public header -- internal to `src/ui/`.

#pragma once

#include <functional>
#include <condition_variable>
#include <array>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "castlemist/armor/stand_figure.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/render/world_decals.h"
#include "castlemist/render/world_foliage_grid.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/world/homestead_lookup.h"
#include "castlemist/world/map_states.h"
#include "castlemist/world/prop_swaps.h"
#include "castlemist/world/stream.h"
#include "castlemist/world/walk.h"
#include "castlemist/world/world_scene.h"

struct ModelPreview;
struct CappedTexture;   // castlemist/extract/model_types.h

namespace castlemist::render {
struct WorldSkyLive;   // render/world_sky_live.h
}

namespace castlemist::ui {

/// @brief The current Map window generation. A new window takes a fresh value
///        (mapwin_next_generation); WM_DESTROY bumps it again so every worker
///        of the closed window stops and every late post is dropped.
uint64_t mapwin_generation();
uint64_t mapwin_next_generation();

/// @brief Model pool workers for @p hw hardware threads:
///        max(1, hw - 1). The workers share one parsed dat, so the count
///        does not multiply its index.
int mapwin_pool_size(unsigned hw);

/// @brief Waits up to @p ms for every Map window thread to finish (call after
///        the message loop, once WM_DESTROY has bumped the generation). True
///        when none is left.
bool mapwin_wait_workers(int ms);

/// @brief Counts one Map window thread for its whole body (RAII; what
///        mapwin_wait_workers waits on). Every worker body starts with one.
struct MapWinLiveThread {
    MapWinLiveThread();
    ~MapWinLiveThread();
    MapWinLiveThread(const MapWinLiveThread&) = delete;
    MapWinLiveThread& operator=(const MapWinLiveThread&) = delete;
};

/// @brief The models still to load and the scene they index, shared by the
///        window (which reorder()s it as the camera moves) and the pool
///        (which pops from the front). The scene outlives the queue.
///        `sequencesOf` is read-only after the constructor.
struct MapWinModelQueue {
    /// @p choices: what can be picked of this map; a clip a state can tell a prop to play is kept too.
    MapWinModelQueue(std::shared_ptr<const castlemist::world::WorldScene> s, const float cam[3],
                     const castlemist::world::MapChoices* choices = nullptr)
        : scene(std::move(s)), queue(*scene, cam), sequencesOf(scene->models.size()),
          swaps(castlemist::world::prop_swaps(*scene)) {
        for (const castlemist::world::PropInstance& p : scene->props) {
            if (p.model >= sequencesOf.size()) continue;
            if (p.group == castlemist::world::kHomesteadGroup) decorations.insert(p.model);
            if (castlemist::render::plays_rest_clip(p)) resting.insert(p.model);
            if (p.animSequence == 0) { still.insert(p.model); continue; }
            std::vector<uint64_t>& seq = sequencesOf[p.model];
            if (std::find(seq.begin(), seq.end(), p.animSequence) == seq.end()) seq.push_back(p.animSequence);
        }
        for (const castlemist::world::ZoneInstance& z : scene->zones.instances) still.insert(z.model);
        if (!choices || choices->empty()) return;
        for (const auto& [model, clips] : castlemist::world::state_clips(*scene, *choices)) {
            told.insert(model);
            for (const uint64_t clip : clips)
                if (std::vector<uint64_t>& seq = sequencesOf[model]; std::find(seq.begin(), seq.end(), clip) == seq.end())
                    seq.push_back(clip);
        }
    }
    std::shared_ptr<const castlemist::world::WorldScene> scene;
    castlemist::world::ModelQueue queue;
    /// Per model: the distinct non-zero PropInstance::animSequence of its
    /// instances (whether the worker prepares skinning and keeps the clips).
    std::vector<std::vector<uint64_t>> sequencesOf;
    std::unordered_set<uint32_t> still;   ///< the models some placement or zone plant has without a clip
    std::unordered_set<uint32_t> resting;   ///< the models some placement has that plays their rest clip
    std::unordered_set<uint32_t> decorations;   ///< the models a layout's decorations have: these can be switched
    std::unordered_set<uint32_t> told;   ///< the models a state of the map can give another clip
    /// Every clip the placements of model @p mi name, 0 for none (its zone plants have none).
    std::vector<uint64_t> clips_of(uint32_t mi) const {
        std::vector<uint64_t> out = mi < sequencesOf.size() ? sequencesOf[mi] : std::vector<uint64_t>{};
        if (out.empty() || still.count(mi)) out.push_back(0);
        return out;
    }
    /// The placements' own textures: which files a worker decodes besides the model's own.
    castlemist::world::PropSwaps swaps;
    /// @p own and every file some placement of model @p mi has in its place on a material with
    /// @p slots, each once. The model's own first: it is drawn where a swap's file fails.
    std::vector<uint32_t> files_of(uint32_t mi, const castlemist::world::BlitSlots& slots, uint32_t own) const {
        std::vector<uint32_t> out{own};
        if (mi < swaps.ofModel.size() && !slots.empty())
            for (uint32_t k : swaps.ofModel[mi]) {
                const uint32_t f = castlemist::world::swapped_texture(slots, own, swaps.sets[k].blit);
                if (std::find(out.begin(), out.end(), f) == out.end()) out.push_back(f);
            }
        return out;
    }
};

/// @brief The texture fileIds some thread of one window already decodes, so
///        each texture is decoded once across the model workers and the
///        terrain-texture thread. Thread-safe.
struct MapWinTextureClaims {
    /// @brief True for the first caller of a non-zero @p fileId; false for 0
    ///        or an id already taken at @p size or larger. One thread may want a picture small and
    ///        another want it large: the map must not look different by who came first.
    bool claim(uint32_t fileId, int size = kFull) {
        if (fileId == 0) return false;
        std::lock_guard<std::mutex> lock(m_);
        int& taken = taken_[fileId];
        if (taken >= size) return false;
        taken = size;
        return true;
    }
    static constexpr int kFull = 1 << 30;   ///< as large as the cache takes any

private:
    std::mutex m_;
    std::unordered_map<uint32_t, int> taken_;   ///< the size asked for
};

/// @brief A batch posts once its decoded textures reach this many bytes
///        (CappedTexture::bytes), which keeps each UI-thread add_textures +
///        add_models under the 50 ms target.
inline constexpr size_t kMapWinBatchTextureBytes = 16u * 1024 * 1024;

/// @brief Frees a worker payload by its message (WM_APP_MAPWIN_*); for
///        draining the queue of a window being destroyed.
void mapwin_free_payload(UINT msg, LPARAM lparam);

/// @brief WM_APP_MAPWIN_WORLD: the loaded scene, or the load error.
struct MapWinWorldMsg {
    uint64_t gen = 0;
    std::shared_ptr<const castlemist::world::WorldScene> scene;   ///< null on error
    std::string error;
    double seconds = 0;   ///< dat open + load_world + the foliage grid + the ground decals
    std::shared_ptr<Gw2Dat> dat;   ///< the parsed dat the world came from, for the model pool (read-only)
    /// The scene's FoliageGrid (build_foliage_grid), built on the worker so
    /// WorldView::set_world only takes it over (spec D6); null on error.
    std::unique_ptr<castlemist::render::FoliageGrid> foliage;
    double foliageSeconds = 0;   ///< the grid build alone
    /// The decals printed on the ground (terrain_decal_parts), for set_world as well; null on error.
    std::unique_ptr<std::vector<castlemist::render::DecalPart>> groundDecals;
    std::optional<castlemist::world::HomesteadReport> homestead;   ///< how the layout went on the map; none without one
    size_t firstHome = 0;   ///< the layout's first decoration among the scene's props
    std::shared_ptr<const castlemist::world::MapChoices> choices;   ///< what can be picked of the map; null without any
    double choicesSeconds = 0;   ///< what reading them added to the load
};

/// @brief WM_APP_MAPWIN_GROUND: the map's ground alone (world::load_world_ground), drawn until the whole scene
///        is there. It may come after WM_APP_MAPWIN_WORLD, or never: a map without terrain has none.
struct MapWinGroundMsg {
    uint64_t gen = 0;
    std::shared_ptr<const castlemist::world::WorldScene> scene;
    std::shared_ptr<Gw2Dat> dat;   ///< for the terrain-texture thread
};

/// @brief WM_APP_MAPWIN_COLLISION: the walk index of the scene.
struct MapWinCollisionMsg {
    uint64_t gen = 0;
    std::shared_ptr<castlemist::world::CollisionIndex> index;   ///< null when the build failed
    std::string error;   ///< why the build failed
    double seconds = 0;
};

/// @brief WM_APP_MAPWIN_MODELS: up to 32 models, each with its preview and
///        its worker-prepared mesh (null when it failed), so the window only
///        uploads, plus the diffuse textures this worker claimed and decoded
///        for them (failed decodes included, with empty mips). `workerDone`
///        is set on a worker's last post (possibly with an empty batch).
struct MapWinModelsMsg {
    uint64_t gen = 0;
    std::vector<castlemist::render::WorldModelLoad> batch;
    std::vector<std::shared_ptr<const CappedTexture>> textures;
    bool workerDone = false;
};

/// @brief WM_APP_MAPWIN_TEXTURES: decoded terrain, page and water textures
///        from the terrain-texture thread. `done` is set on its last post.
struct MapWinTexturesMsg {
    uint64_t gen = 0;
    std::vector<std::shared_ptr<const CappedTexture>> textures;
    bool done = false;
};

/// @brief WM_APP_MAPWIN_SKY: the baked sky modes (bake_world_sky) and every
///        warning of the bake and its texture decode, for the proven-only
///        bake (`modes`, `warnings`) and the approximate one (`approxModes`,
///        `approxWarnings`).
struct MapWinSkyMsg {
    uint64_t gen = 0;
    std::vector<castlemist::render::WorldSkyImage> modes;
    std::vector<std::string> warnings;
    std::vector<castlemist::render::WorldSkyImage> approxModes;
    std::vector<std::string> approxWarnings;
    std::shared_ptr<const castlemist::render::WorldSkyLive> live;   ///< what moves over approxModes, and the lens flares
    double seconds = 0;   ///< texture decode + bake
};

/// @brief WM_APP_MAPWIN_SHADER: up to 32 models' traced game materials
///        (WorldGameLoad) plus the textures their shaders sample that this
///        worker claimed and decoded. `workerDone` on a worker's last post.
struct MapWinShaderMsg {
    uint64_t gen = 0;
    std::vector<castlemist::render::WorldGameLoad> batch;
    /// In-game: the terrain thread's positional AMAT traces (mapwin_start_terrain_game), in one post.
    std::vector<castlemist::render::WorldTerrainGameLoad> terrain;
    bool terrainDone = false;   ///< the terrain thread's post (it may carry no AMAT)
    /// In-game: the water preset's game material, traced by the same thread
    /// (empty when the map has no preset water; one entry, null when the trace failed).
    std::vector<castlemist::render::WorldWaterGameLoad> water;
    std::vector<std::shared_ptr<const CappedTexture>> textures;
    bool workerDone = false;
};

/// @brief Starts the terrain thread (In-game shading): traces each distinct
///        terrain AMAT of @p scene (world_terrain_amats) with
///        trace_terrain_game_material and posts them all in one
///        WM_APP_MAPWIN_SHADER (`terrain`, never `workerDone`), with the
///        world_terrain_game_texture_ids it claim()s from @p claims, decoded.
///        A failed trace is delivered null (counted, its chunks keep the
///        Materials terrain). The same post carries the water preset's game
///        material (world_water_preset, trace_water_game_material; `water`)
///        and the world_water_game_texture_ids it claims.
void mapwin_start_terrain_game(HWND wnd, uint64_t gen, std::shared_ptr<Gw2Dat> dat,
                               std::shared_ptr<const castlemist::world::WorldScene> scene,
                               std::shared_ptr<MapWinTextureClaims> claims);

/// @brief Equirect width of the Map window's sky (height = width / 2).
inline constexpr int kMapWinSkyWidth = 2048;

/// @brief Starts the sky thread: decodes the textures of
///        `scene->environment.sky` (load_sky_textures) and bakes modes 0 and
///        1 at kMapWinSkyWidth (bake_world_sky), proven-only and approximate;
///        posts one WM_APP_MAPWIN_SKY.
void mapwin_start_sky(HWND wnd, uint64_t gen, std::shared_ptr<Gw2Dat> dat,
                      std::shared_ptr<const castlemist::world::WorldScene> scene, uint32_t mapFileId);

/// @brief Shader pool workers for @p hw hardware threads: max(1, (hw - 1) / 2),
///        so it shares the cores with a model pool still loading.
int mapwin_shader_pool_size(unsigned hw);

/// @brief Starts the shader pool: mapwin_shader_pool_size workers pop models
///        from @p queue (nearest the camera first), load each again with the
///        game shaders traced and header-only textures
///        (ModelLoadOptions{wantGame, !decodeTextures}), keep only its
///        `gameMaterials` and `textures`, decode every material texture those
///        shaders sample that they claim() from @p claims, and post
///        WM_APP_MAPWIN_SHADER batches as the model pool does.
/// @return the number of workers started (each posts workerDone once).
int mapwin_start_shader_models(HWND wnd, uint64_t gen, std::shared_ptr<Gw2Dat> dat,
                               std::shared_ptr<MapWinModelQueue> queue, std::shared_ptr<MapWinTextureClaims> claims);

/// @brief The models whose particles are still to be readied. The window add()s each one the model pool
///        found to have some, and look()s from its camera; a worker takes the one placed nearest to it.
class MapWinEffectQueue {
public:
    explicit MapWinEffectQueue(std::shared_ptr<const castlemist::world::WorldScene> s) : scene(std::move(s)) {}
    void add(uint32_t model);
    void look(const float eye[3]);
    /// @brief While paused (Effects off) the workers take nothing more.
    void pause(bool on);
    /// @brief The next model, waiting for one, and while paused; false once @p stop says so (asked four times a second).
    /// @p sequences: for each placement, the clip it plays (0: none).
    bool pop(uint32_t& model, std::vector<uint64_t>& sequences, const std::function<bool()>& stop);
    /// @brief Some placement of @p model is a layout's decoration, or one a state gives another clip.
    bool decoration(uint32_t model) const;

    const std::shared_ptr<const castlemist::world::WorldScene> scene;
    std::unordered_set<uint32_t> told;   ///< the models of the second kind; set before the threads start

private:
    struct Entry { uint32_t model; std::vector<std::array<float, 3>> at; std::vector<uint64_t> sequences; };
    std::mutex m_;
    std::condition_variable cv_;
    std::vector<Entry> waiting_;
    bool paused_ = false;
    float eye_[3] = {0, 0, 0};
};

/// @brief WM_APP_MAPWIN_EFFECTS: models whose particles are ready (null: nothing of them is ever drawn),
///        with the textures they draw with that nobody had claimed.
struct MapWinEffectsMsg {
    uint64_t gen = 0;
    std::vector<castlemist::render::WorldEffectLoad> batch;
    std::vector<std::shared_ptr<const CappedTexture>> textures;
    bool weather = false;   ///< the textures of rain, snow and mist (sent once, also when there are none)
};

/// @brief Starts the threads that ready the particles of @p queue's models until the window closes: each model
///        is loaded once more with its materials traced (prepare_world_effects needs them and the rest clip,
///        which the model pool leaves out). Started when Effects is first on.
void mapwin_start_effects(HWND wnd, uint64_t gen, std::shared_ptr<Gw2Dat> dat, std::shared_ptr<MapWinEffectQueue> queue,
                          std::shared_ptr<MapWinTextureClaims> claims);

/// @brief The textures to decode at full size for the camera's surroundings (WorldView::sharpen).
class MapWinSharpQueue {
public:
    /// @brief The window's list, nearest first; it replaces the last one.
    void want(const std::vector<uint32_t>& ids);
    /// @brief A worker's next one, waiting for it; false once @p stop says so (asked four times a second).
    bool pop(uint32_t& id, const std::function<bool()>& stop);
    void done(std::shared_ptr<const CappedTexture> t);
    /// @brief The finished ones for the window, one or more until they pass @p bytes.
    std::vector<std::shared_ptr<const CappedTexture>> take(size_t bytes);
    /// @brief Nothing asked for, being decoded or finished.
    bool idle();

private:
    std::mutex m_;
    std::condition_variable cv_;
    std::vector<uint32_t> want_;
    std::unordered_set<uint32_t> busy_;   ///< popped and not yet taken
    std::vector<std::shared_ptr<const CappedTexture>> done_;
};

/// @brief Starts the threads that decode @p queue's textures until the window closes.
void mapwin_start_sharp(uint64_t gen, std::shared_ptr<Gw2Dat> dat, std::shared_ptr<MapWinSharpQueue> queue);

/// @brief Opens a Gw2Dat on @p datPath and runs load_world on @p mapFileId
///        with the struct template, and places @p homestead's decorations (null:
///        none) on it; posts WM_APP_MAPWIN_WORLD. @p oldEntry: read the map file from there
///        in place of its own entry (how it was before a game update).
void mapwin_start_world(HWND wnd, uint64_t gen, std::string datPath, uint32_t mapFileId,
                        std::shared_ptr<const castlemist::world::HomesteadPlan> homestead = nullptr,
                        std::optional<MftData> oldEntry = std::nullopt);

/// @brief Builds CollisionIndex::build(scene, includeTerrain = true); posts
///        WM_APP_MAPWIN_COLLISION.
void mapwin_start_collision(HWND wnd, uint64_t gen, std::shared_ptr<const castlemist::world::WorldScene> scene);

/// @brief Starts the terrain-texture thread: decodes every
///        world_texture_ids(*scene) fileId it claim()s from @p claims
///        (decode_texture_capped at WorldMaterialSettings::maxTextureSize) and
///        posts WM_APP_MAPWIN_TEXTURES batches as the model pool does (32
///        textures, 250 ms or 16 MB), `done` on the last. Start it before
///        mapwin_start_models, so the terrain claims its textures first.
void mapwin_start_terrain_textures(HWND wnd, uint64_t gen, std::shared_ptr<Gw2Dat> dat,
                                   std::shared_ptr<const castlemist::world::WorldScene> scene,
                                   std::shared_ptr<MapWinTextureClaims> claims);

/// @brief Starts the model pool: mapwin_pool_size(hardware_concurrency) workers,
///        sharing the one parsed, read-only @p dat, pop models from @p queue
///        (nearest to the camera at the time each is taken) and post batches
///        of up to 32 models, every 250 ms, or once the batch's textures reach
///        kMapWinBatchTextureBytes. Each worker decodes the diffuse texture of
///        every material (diffuseTex >= 0, diffuseUv <= 1) whose fileId it
///        claim()s from @p claims and attaches it to its batch.
///        What stands hold (PropModel::stand) one more thread builds from @p stands, one after
///        another, so that figures share what they have in common and only one is in the making.
/// @return the number of workers started (each posts workerDone once).
int mapwin_start_models(HWND wnd, uint64_t gen, std::shared_ptr<Gw2Dat> dat, std::shared_ptr<MapWinModelQueue> queue,
                        std::shared_ptr<MapWinTextureClaims> claims,
                        std::shared_ptr<const std::vector<castlemist::armor::StandLook>> stands = nullptr,
                        const std::string& datPath = {});

/// @brief The textures of figures are made, not read: their ids in the window's texture cache start
///        here, far past every file's.
inline constexpr uint32_t kMapWinMadeTexture = 0xF0000000u;

} // namespace castlemist::ui
