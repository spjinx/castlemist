/// @file
/// @brief WorldView: a self-contained Direct3D 11 view that draws a
///        castlemist::world::WorldScene (the map window's surface).
///
/// It owns its own device, swap chain and targets and shares nothing with the
/// main window's renderer (`model_renderer.h`), so it can be created, resized
/// and destroyed without disturbing the preview. Map space throughout, up = -Z.
/// @ingroup render
#pragma once

#include <array>
#include <windows.h>

#include <cstdint>
#include <map>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/render/world_decals.h"
#include "castlemist/render/world_foliage_grid.h"
#include "castlemist/render/world_changes.h"
#include "castlemist/render/world_markers.h"
#include "castlemist/render/world_shadow_map.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/world/map_states.h"
#include "castlemist/world/world_scene.h"

struct ModelPreview;    // castlemist/extract/model_types.h
struct CappedTexture;   // castlemist/extract/model_types.h
struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11Texture2D;

namespace castlemist::render {

struct WorldSkyLive;    // castlemist/render/world_sky_live.h
class WorldActors;      // src/render/world_actors.h (internal)
struct ActorPart;
struct CineActorDraw;     // castlemist/render/cine_view.h
struct CineLamp;
struct WorldBodyModel;    // castlemist/render/world_bodies.h
struct WorldFootsteps;    // castlemist/render/world_footsteps.h
struct WorldRoundShadow;
class TextureCache;     // src/render/world_materials.h (internal)

/// @brief What the view can draw; each can be toggled with WorldView::set_layer.
///        Collision is off after create(); the rest are on. Foliage is the
///        scene's zone instances (spec D6), as set_foliage_show selects.
///        Homestead is the decorations of a homestead layout (world/homestead.h): they show with the
///        Props layer off too. A scene without them has nothing on it.
enum class WorldLayer { Terrain = 0, Props, Collision, Water, Foliage, Homestead, Count };

/// @brief How the view shades. Geometry is sub-project 2's look (flat tint,
///        hemisphere + sun, baked AO); Materials paints what has its textures
///        (terrain: note §1.2; props: their diffuse per submesh, alpha as the
///        glTF export decides it) and falls back to Geometry for the rest.
///        Shader draws the static props near the camera with the game's own
///        bgfx DXBC material shaders (the main window's Shader mode, lit by
///        the map's env rig) and everything else -- terrain, water, animated
///        props, props beyond WorldMaterialSettings::shaderRange or past
///        shaderMaxInstances, and props whose game materials are missing,
///        failed or still building -- in the Materials look (stats() counts
///        them). InGame (docs/research/map-game-look-plan.md) is the whole
///        scene on the game's shaders: every prop (animated ones on their
///        game skinned shader) in the view's far plane and frustum, with no
///        range, instance cap or draw budget (LOD by screen size, game
///        materials built as they stream in); what is not on a game shader yet falls back to the
///        Materials look, counted in stats() and named in warnings(). The sky
///        (set_sky) shows under Materials, Shader and InGame. Materials after
///        create().
enum class WorldShading { Geometry, Materials, Shader, InGame };

/// @brief True for the shadings that draw with the game's shaders (Shader, InGame).
inline bool world_shading_uses_game(WorldShading s) {
    return s == WorldShading::Shader || s == WorldShading::InGame;
}

/// @brief How far a baked shadow picture is: none given (or shadows are off), on its way to the graphics card, there, or
///        too large for it.
enum class WorldShadowState { None, Sending, Ready, Failed };

/// @brief A free camera in map space (up = -Z). `fwd` and `up` need not be
///        unit or exactly perpendicular; the view orthonormalizes them.
struct WorldCamera {
    float pos[3]{};
    float fwd[3]{1, 0, 0};
    float up[3]{0, 0, -1};
    float fovY = 1.15f;       ///< Vertical field of view, radians.
    float farDist = 40000;    ///< Far plane and fog end, map units.
};

/// @brief Last frame's numbers, for a status bar.
struct WorldViewStats {
    /// items drawn (terrain chunks + prop and collision instances + the water
    /// plane), draw calls, triangles (thousands)
    int visible = 0, draws = 0, ktris = 0;
    float ms = 0;                            ///< CPU time of the last render()
    /// Models uploaded / rejected by add_models since set_world; chunks = terrain chunks uploaded.
    int modelsLoaded = 0, modelsFailed = 0, chunks = 0;
    /// Models that loaded and have no mesh (particles or sounds only): nothing to upload, not failed.
    int modelsEmpty = 0;
    /// Loaded placements that draw with their own textures (prp2 blitTextures), and
    /// the distinct (model, textures) sets they make (cumulative since set_world).
    int swappedProps = 0, swapSets = 0;
    /// Collision meshes on the GPU: 0 until the Collision layer is first shown
    /// after set_world (they upload lazily, then stay).
    int collisionMeshes = 0;
    /// The texture cache: textures on the GPU, fileIds whose decode or upload
    /// failed, and the GPU size of the ready ones (MB, all mips). Cleared by
    /// set_world and create().
    int textures = 0, texturesFailed = 0;
    float textureMB = 0;
    /// Terrain chunks drawn last frame in the AO look (unresolved material,
    /// no pages, a colour texture or page pending or failed, or Geometry shading).
    int chunksUntextured = 0;
    /// Prop sub-range draws last frame in the AO look under Materials shading:
    /// no diffuse, a diffuse on UV2+, or its texture pending or failed. 0
    /// under Geometry, which draws one range per (model, LOD) bucket.
    int materialsUntextured = 0;
    /// Loaded prop materials whose diffuse scrolls (texTransforms, note section 4).
    int scrollingMaterials = 0;
    /// Loaded placements that play their clip (spec SkinnedPropPass): a
    /// non-zero animSequence naming a clip of a model prepared with skin.
    int animated = 0;
    /// Placements drawn last frame with bones that turn to the camera or swing (world_billboards.h).
    int billboards = 0;
    int springs = 0;   ///< of those, the ones whose bones swung on
    /// Parts of plants drawn last frame in the wind (set_wind); 0 while they all stand still.
    int plantsMoved = 0;
    /// Loaded placements with a non-zero animSequence left in bind pose: it
    /// names no clip of their model (the fallback rule is UNPROVEN, note
    /// section 5), or the model has no skin stream (no joints, or
    /// prepared without skin).
    int unresolvedClips = 0;
    /// Of unresolvedClips: the placement's clip exists (animationTokens) but failed to decode.
    int clipsFailedDecode = 0;
    /// The water plane has an env preset (spec WaterPass):
    /// `environment.water[light.presetIndex]` exists. Materials shading then
    /// draws it from the preset; Geometry, or no preset, the flat sub-project
    /// 2 water (no preset also adds a warnings() line, note section 6).
    bool waterPreset = false;
    /// The sky mode drawn last frame (sky_mode()), -1 for none.
    int skyMode = -1;
    float skyMB = 0;   ///< the sky's pictures and the textures of its cards and clouds, on the card
    /// Moving sky layers and lens flares drawn last frame.
    int skyLayers = 0, skyFlares = 0;
    /// Shader shading, last frame: prop instances drawn with game shaders,
    /// their draw calls, and the instances in range (and frustum) that fell
    /// back to the Materials look: their model's game materials are not in
    /// (not traced yet, or still building on the GPU; `shaderPending`), some
    /// submesh has none or failed to build (`shaderNoShader`), or the
    /// placement plays a clip (`shaderAnimated`). `shaderCapped`: in range
    /// but past shaderMaxInstances. All 0 under Geometry and Materials.
    /// Under InGame there is no range, cap or draw budget: the counts cover
    /// every prop in the far plane and frustum, and `shaderAnimated` counts
    /// only the playing placements that could not go on their game skinned
    /// shader (shaderSkinned* below).
    int shaderInstances = 0, shaderDraws = 0;
    int shaderPending = 0, shaderNoShader = 0, shaderAnimated = 0, shaderCapped = 0;
    /// In-game animated props (map-game-look-plan.md §8): of shaderInstances,
    /// the playing placements drawn on their AMAT's game shaders (the skinned
    /// VS variant 1 with the clip's pose as `grbones`, rigid attaches with
    /// their bone in World). Built models with a smooth-skinned submesh whose
    /// skinned VS failed to build here (their animated placements keep the
    /// Materials skinned pass), and with one whose AMAT has no skinned VS (the
    /// client then draws it unskinned, so does castlemist), cumulative since
    /// set_world.
    int shaderSkinned = 0, shaderSkinModelsFailed = 0, shaderSkinModelsUnskinned = 0;
    /// The built game models' vertex and index buffers, MB (cumulative since set_world).
    float shaderMB = 0;
    /// In-game: the env haze slot the game shaders fog with (0 day, 1 night),
    /// -1 = no fog (no haze slot, or the Fog toggle off).
    int gameFog = -1;
    /// The Fog toggle (WorldMaterialSettings::fog) last frame drew with.
    bool fog = true;
    /// The Filter toggle (WorldMaterialSettings::colourFilter), and the filter's draw calls in the last frame:
    /// 0 when it is off, in the other looks, and where the map's numbers change nothing.
    bool colourFilter = true;
    int filterDraws = 0;
    /// The last picture steps (PictureStep bits) that changed the last frame, and the draw calls of the normals the
    /// shine step reads: with the materials' own normal passes, and with vertex normals in their stead.
    uint32_t pictureSteps = 0;
    int ownNormalDraws = 0, standInNormalDraws = 0;
    /// What those steps cost on the graphics card, the normals and the filter with them: the quickest of the last
    /// `stepsGpuFrames` frames with the same steps, in ms.
    float stepsGpuMs = 0;
    int stepsGpuFrames = 0;
    /// The live shadows' pictures in the last frame: what was put in them, the draw calls and the processor's time in ms.
    int liveCasters = 0, liveDraws = 0;
    float liveMs = 0;
    /// The lamps' shadows in the last frame: how many lamps have one, what was put in their pictures, how many pictures
    /// were drawn again, and the draw calls. Their time is in liveMs.
    int lampShadows = 0, lampCasters = 0, lampPictures = 0, lampDraws = 0;
    /// In-game with the water shown: the camera of the last frame was under it, so the map's under-water light, haze,
    /// filter and water drew.
    bool underWater = false;
    /// Models whose game materials are built on the GPU / failed to build
    /// (cumulative since set_world); built submeshes whose shader samples the
    /// light buffer (served by the Shader pass's light pre-pass).
    int shaderModels = 0, shaderModelsFailed = 0, shaderLightStandIns = 0;
    /// Distinct game VS / PS objects created (cache by DXBC bytes).
    int shaderPrograms = 0;
    /// UI-thread ms the last frame spent building game materials
    /// (prepare_shader), and the most any frame has since set_world.
    float shaderBuildMs = 0, shaderBuildMsMax = 0;
    /// Foliage (spec D6): zone instances in the scene and those whose model
    /// has arrived (placed, cumulative since set_world); last frame's
    /// instances drawn, their draw calls and triangles (thousands), the grid
    /// tiles kept by the cull and the instances dropped past
    /// kFoliageMaxVisible. zoneTrees: Collider instances; zoneUnlinked: the
    /// scene's colliders with no tree model (ZoneScatter::collidersUnlinked).
    /// shaderFoliage: under Shader and In-game shading, the foliage instances
    /// drawn in the Materials look (Shader: all of them; 0 otherwise);
    /// shaderFoliageGame: In-game, those drawn with their game shader; of the
    /// rest, shaderFoliageFading are past the middle of their fade band and not drawn at all,
    /// shaderFoliagePending wait for their game material, shaderFoliageNoShader have none. The foliage counts are
    /// included in visible, draws and ktris above.
    int foliageInstances = 0, foliagePlaced = 0, foliageVisible = 0, foliageDraws = 0, foliageKtris = 0,
        foliageTiles = 0, foliageCapped = 0, zoneTrees = 0, zoneUnlinked = 0, shaderFoliage = 0, shaderFoliageGame = 0,
        shaderFoliageFading = 0, shaderFoliagePending = 0, shaderFoliageNoShader = 0;
    /// Decals (world_decals.h): the parts drawn last frame, their draw calls, and the parts there are so far.
    int decals = 0, decalDraws = 0, decalParts = 0;
    float foliageCullMs = 0;   ///< CPU ms of last frame's foliage cull and bucketing
    /// In-game, last frame: terrain chunks drawn with their game material
    /// (lo-res AMAT), and those in view that kept the Materials terrain (no
    /// trace for their AMAT yet, the trace failed, or their textures are
    /// pending). Both 0 under the other shadings.
    int terrainGame = 0, terrainGameFallback = 0;
    /// Terrain AMATs traced (add_terrain_game_materials) / failed, and
    /// chunks built for the game shaders / failed (cumulative since set_world).
    int terrainAmats = 0, terrainAmatsFailed = 0, terrainChunksBuilt = 0, terrainChunksFailed = 0;
    /// In-game water (map-game-look-plan.md §7). waterGame: last frame drew
    /// the water with its preset's game material (AMAT 187551's shaders with
    /// the reflection, scene depth and scene colour copy), 0 when it kept the
    /// Materials preset water or the flat plane. waterGameState: 0 no game
    /// material asked for (no preset, or not traced yet), 1 waiting for its
    /// textures, 2 ready, 3 failed (trace, build, or no terrain below the
    /// plane). waterReflDraws: draw calls of last frame's reflection pass.
    /// waterMB: the water mesh and its targets on the GPU.
    int waterGame = 0, waterGameState = 0, waterReflDraws = 0;
    float waterMB = 0;
    /// Rivers (world/water_shape.h): those with a shape, last frame's in view, and of them those with the game's shaders.
    int rivers = 0, riversShown = 0, riversGame = 0;
    /// The props' particles (set_effects): whether they are on, the models given that have any and their
    /// placements; last frame's placements and particles shown, and its CPU ms for them.
    bool effects = false;
    int effectModels = 0, effectPlacements = 0, effectsShown = 0, particles = 0;
    bool shadows = false;         ///< the last frame drew the map's baked shadow
    float shadowMB = 0;           ///< its pictures on the graphics card
    /// The map's points with a mirror picture, the one shown (-1: none, all is plain), the materials that mirror it, the
    /// last frame's CPU ms for it and the memory of the pictures.
    int mirrorPoints = 0, mirrorPoint = -1, mirrorMaterials = 0;
    float mirrorMs = 0, mirrorMB = 0;
    int lights = 0, lightsShown = 0;      ///< the lights known (the map's own and its props'), and shining in the last frame
    /// The map's boxes of light worked out ahead (In-game), those in the last frame and their pictures; its lit doorways.
    int volumeLights = 0, volumeLightsShown = 0, portalLights = 0;
    float volumeMB = 0;
    int weather = 0, weatherShown = 0;    ///< the map's own particle fields (rain, snow, mist, dust), and those drawn in the last frame
    float effectMs = 0, effectFill = 0;   ///< effectFill: how many times over their sprites cover the screen
    float effectMcycles = 0;              ///< as effectMs, in millions of processor cycles
    int sharpTextures = 0;   ///< full-size textures in use near the camera (sharpen), and their MB
    float sharpMB = 0;
    int highlighted = 0;   ///< Last frame's placements drawn in green (set_highlight).
};

/// @brief What a placement shows of its model's states (WorldView::prop_shows), by WorldPropState::token.
struct WorldPropShows {
    uint64_t state = 0;   ///< the state it was given; 0: as it was placed
    uint64_t looks = 0;   ///< the state it looks like now; 0: none of them, or we cannot tell
    bool operator==(const WorldPropShows&) const = default;
};

/// @brief WorldView::bench's frame times, ms: median and max of each.
struct WorldViewBench {
    float cpuMedian = 0, cpuMax = 0;    ///< the UI thread's draw (culling, uploads, submits)
    float gpuMedian = 0, gpuMax = 0;    ///< GPU timestamps around the frame's commands
    float wallMedian = 0, wallMax = 0;  ///< submit to GPU idle (includes any wait for the GPU to be scheduled)
    float cyclesMedian = 0, cyclesMax = 0;   ///< the UI thread's draw in millions of processor cycles: other programs weigh less on it
};

/// @brief Draws one WorldScene into one window.
class WorldView {
public:
    WorldView();
    ~WorldView();
    WorldView(const WorldView&) = delete;
    WorldView& operator=(const WorldView&) = delete;

    /// @brief Creates the device + swap chain on @p surface (hardware, WARP
    ///        fallback) and the pipeline. False when any of it fails. Resets
    ///        everything (world, layers, stats), so call it first.
    bool create(HWND surface);

    /// @brief create() for a picture without a window: on the caller's @p dev and @p ctx, into target().
    ///        render() then presents nothing. For the cinematic view, which also has actors().
    bool create_offscreen(ID3D11Device* dev, ID3D11DeviceContext* ctx, int w, int h);
    /// @brief Starts compiling what create_offscreen() needs, on other threads. Any thread.
    static void prepare_offscreen();
    /// @brief The picture of the last render() (R8G8B8A8, w x h); null for a view with a window.
    ID3D11Texture2D* target() const;
    /// @brief A cinematic's actors, drawn in Shader and In-game (create_offscreen() views only).
    WorldActors& actors();
    /// @brief Gives actor @p actor the game's shaders (WorldActors::add), lit as this view's map is.
    void add_actor(int actor, const std::vector<ActorPart>& parts, std::shared_ptr<const ModelPreview> game);
    int actor_state(int actor);   ///< WorldActors::state
    /// @brief A body that is not the map's (who walks on it). Its number for show_bodies, -1 when the card refuses it.
    ///        create() drops them; set_world() does not, but it drops their textures.
    int add_body(const WorldBodyModel& body);
    /// @brief Drops them, and the textures made for them: the ids from @p ownFrom up to, not including, @p ownTo.
    void clear_bodies(uint32_t ownFrom, uint32_t ownTo);
    /// @brief The bodies on show from now on, and the shadow under them. With none the picture is as without this.
    void show_bodies(std::vector<CineActorDraw> bodies, const WorldRoundShadow& shadow);
    /// @brief The same for others beside them, from add_body too: the creatures on their paths.
    void show_creatures(std::vector<CineActorDraw> bodies, std::vector<WorldRoundShadow> shadows);
    /// @brief Another number after each clear_bodies(): the numbers add_body gave before are no good then.
    int bodies_round() const;
    /// @brief What the walker's feet left, from now on: drawn while the effects are on (set_effects).
    void show_steps(WorldFootsteps steps);
    /// @brief Uses the textures of a view on the same device too. After set_world(), which drops all.
    void share_textures(const TextureCache& from);

    /// @brief Where the last create() stopped, so a caller can tell a machine without a
    ///        D3D11 device from a renderer that failed to initialise on one.
    enum class CreateStage {
        None,      ///< the last create() succeeded (or none was made)
        Surface,   ///< no window was given
        Device,    ///< D3D11CreateDeviceAndSwapChain failed on hardware and on WARP
        Targets,   ///< render target or depth buffer
        Pipeline,  ///< the view's own shaders, states and buffers
        Game,      ///< the Game 1:1 shading resources
        Prepass,   ///< the Game 1:1 depth prepass
    };
    struct CreateFailure {
        CreateStage stage = CreateStage::None;
        long hr = 0;   ///< the device call's HRESULT (WARP's, after hardware failed); 0 otherwise
    };
    /// @brief Why the last create() returned false ({None, 0} after a success).
    CreateFailure create_failure() const;
    /// @brief A stable name for @p s ("device", "pipeline", ...).
    static const char* stage_name(CreateStage s);

    /// @brief Resizes the swap chain and depth buffer (no-op for w or h <= 0).
    void resize(int w, int h);
    /// @brief Uploads the scene's terrain (one vertex buffer per chunk),
    ///        water plane and lighting, records every prop instance, and keeps
    ///        a CPU copy of the collision. Replaces anything set before, loaded
    ///        models included. Needs a created view (before create() nothing is
    ///        uploaded). Clears the texture cache; a resolved chunk's page with
    ///        no fileId becomes a 1x1 texture of its stored solid colour (byte
    ///        order as stored, UNPROVEN, note §1.6). The collision meshes upload on the first
    ///        set_layer(Collision, true) or the first render() with that layer
    ///        on (not while device_lost()); the CPU copy is then released.
    ///        Foliage: takes ownership of @p grid (build_foliage_grid of @p s,
    ///        built on a worker) and records each zone instance's matrix;
    ///        they draw once add_models brings their model. A null @p grid,
    ///        or one not sized for @p s.zones.instances, is built here on
    ///        the calling thread instead. The same goes for @p groundDecals (terrain_decal_parts of @p s).
    ///        @p afterGround: @p s is the whole of the map whose ground alone (world::load_world_ground) was set
    ///        last, so its uploaded chunks and the textures added since then stay.
    void set_world(const castlemist::world::WorldScene& s, std::unique_ptr<FoliageGrid> grid = nullptr,
                   std::unique_ptr<std::vector<DecalPart>> groundDecals = nullptr, bool afterGround = false);
    /// @brief Uploads streamed, already prepared prop models
    ///        (prepare_world_model_shared, typically on a load worker): GPU
    ///        buffers and instance placement only, no CPU prep. Instances of a
    ///        model are drawn once it has arrived. An out-of-range model, a null
    ///        preview, or a null or not-ok prep counts as failed; a model
    ///        already added (loaded or failed) is ignored. Does nothing before
    ///        create() or while device_lost(). Call it on the thread that
    ///        renders. The previews are kept (for picking). A model's zone
    ///        instances are placed too (their world spheres go into the
    ///        foliage grid); a model shared by props and zones is uploaded once.
    void add_models(const std::vector<WorldModelLoad>& batch);
    /// @brief Uploads worker-decoded textures (decode_texture_capped) into the
    ///        view's cache, keyed by fileId: once per fileId, a decode that
    ///        failed (empty mips) is counted in `texturesFailed`, null entries
    ///        are skipped. Does nothing before create() or while device_lost().
    ///        Call it on the thread that renders. create() drops the cache with
    ///        the old device and nothing restores it.
    void add_textures(const std::vector<std::shared_ptr<const CappedTexture>>& batch);
    /// @brief As above from (index into the scene's `models`, decoded
    ///        preview) pairs: prepares them across cores on the calling
    ///        thread first, then forwards. For tests and tools; the map window
    ///        prepares on its workers instead.
    void add_models(const std::vector<std::pair<uint32_t, std::shared_ptr<const ModelPreview>>>& batch);
    /// @brief Culls, draws and presents one frame.
    void render(const WorldCamera& cam);
    /// @brief The prop under pixel (@p sx, @p sy) (0,0 = top left of the
    ///        surface) seen from @p cam: the index into the scene's `props`
    ///        of the nearest loaded prop whose LOD0 triangles the pixel's ray
    ///        hits, or -1 (none, or the Props layer is hidden). Terrain does
    ///        not block it. CPU only; works while device_lost().
    int pick(int sx, int sy, const WorldCamera& cam) const;
    /// @brief The ray through that pixel: from the camera, @p dir of length 1.
    void ray(int sx, int sy, const WorldCamera& cam, float origin[3], float dir[3]) const;
    /// @brief Paints every placement of prop model @p model (index into the scene's
    ///        `models`) green over the frame, whatever the shading, and placement @p prop
    ///        (index into `props`, -1 for none) in a brighter green. It is drawn with the
    ///        Props layer off too. A @p model < 0 takes it off, as do set_world() and
    ///        create(). View state only: the scene is not touched. Foliage is not painted.
    void set_highlight(int model, int prop = -1);
    /// @brief The states a decoration of a layout has (a lamp: on and off), once its model is in. Empty for one with a
    ///        single look and for the map's own props. @p prop: index into the scene's `props`, as pick() returns it.
    std::vector<WorldPropState> prop_states(uint32_t prop) const;
    WorldPropShows prop_shows(uint32_t prop) const;
    /// @brief Puts decoration @p prop in state @p token (WorldPropState::token; 0: as it was placed). Its model's clips
    ///        play on the way there, with set_time's clock. View state only: set_world() and create() forget it. False
    ///        when it has no such state.
    bool set_prop_state(uint32_t prop, uint64_t token);
    /// @brief The clip placement @p prop plays now, by its token, and where in it. No clip: 0.
    struct PropClip { uint64_t clip = 0; float seconds = 0, duration = 0; };
    PropClip prop_clip(uint32_t prop) const;
    /// @brief By model: the clips set_shown can tell its props to play (world::state_clips). Said before set_world,
    ///        which makes room for the parts they show; kept until said again.
    void set_told_clips(std::map<uint32_t, std::vector<uint64_t>> clips);
    /// @brief What of the scene is on the map now (world/map_states.h): the props and lamps that are not are drawn,
    ///        picked and heard of nowhere, and props play the clip they were told to. Nothing is loaded again.
    ///        @p fade: as the game does it, props over half a second, lamps over one, clips from their beginning;
    ///        else at once. set_world() and create() show everything again.
    void set_shown(const castlemist::world::MapShown& shown, bool fade);
    /// @brief The collision instances of the scene that stop nobody now (world::open_collision): the Collision layer
    ///        leaves them out.
    void set_open_collision(std::vector<uint8_t> open);
    /// @brief Whether a change of set_shown is still on its way: the owner draws again.
    bool fading() const;
    /// @brief The world sphere of placement @p prop (index into the scene's `props`).
    ///        False, outputs untouched, until its model has loaded.
    bool prop_sphere(uint32_t prop, float centre[3], float& radius) const;
    /// @brief The textures to decode at full size (WorldMaterialSettings::sharpTextureSize) for a camera at
    ///        @p from, nearest first: those of the props, plants and ground around it that still draw small
    ///        ones, within a limit set by the graphics card's memory. Far ones go back to small when room is
    ///        needed. Give the decoded ones to add_sharp_textures. None under Geometry.
    std::vector<uint32_t> sharpen(const float from[3]);
    void add_sharp_textures(const std::vector<std::shared_ptr<const CappedTexture>>& batch);
    /// @brief The signs drawn over the world (world_markers.h). create() leaves none.
    WorldMarkers& markers();
    /// @brief How to read a file of the archive, for the pictures that shiny things mirror under Shader and InGame, and
    ///        for the map's boxes of light. Called on threads of their own while the camera moves about. Without it things
    ///        mirror a plain grey and those boxes give no light.
    void set_mirror_files(std::function<std::vector<uint8_t>(uint32_t)> read);
    void show_mirror(bool on);   ///< off: the plain grey
    /// @brief The mirror picture and the boxes of light for @p cam now, without waiting and without a slow change.
    void settle_mirror(const WorldCamera& cam);
    /// @brief A picture that does not go on from the last one (a camera cut): settle_mirror(), and every lamp near @p cam
    ///        is on at once.
    void begin_shot(const WorldCamera& cam);
    bool mirror_changing() const;   ///< the next picture is being read, or fades in
    /// @brief The map's baked sun shadow (world_shadow_map.h), or null; set_world() forgets it, unless it only adds to the
    ///        ground alone. Drawn while set_shadows(true), in every look but Geometry, where the sun shines. It goes to
    ///        the graphics card over the next frames.
    void set_shadow_map(std::shared_ptr<const WorldShadowMap> map);
    void set_shadows(bool on);
    WorldShadowState shadow_state() const;
    /// @brief One more set of signs, over those: the player's own place, which moves (map_window_live.h).
    WorldMarkers& live_signs();
    /// @brief And one more, over the map's: what a tool of the Map window shows, such as a measured way.
    WorldMarkers& tool_signs();
    /// @brief And the paths creatures walk on, under a tool's.
    WorldMarkers& path_signs();
    /// @brief Shapes painted over the world (world_changes.h): what is another since a game update. Null: none. create()
    ///        and set_world() leave none.
    void set_changes(std::shared_ptr<const std::vector<WorldChangeShape>> shapes);
    /// @brief The signs that belong to them, under all the others.
    WorldMarkers& change_signs();
    /// @brief The Collision layer with a colour for each kind of ground, as in world::known_ground_kinds(), or plain.
    ///        @p only: a place in world::ground_table(scene).kinds, to leave the others out; -1 = all. create()
    ///        goes back to plain, set_world() keeps the choice.
    void set_ground_kinds(bool on, int only = -1);
    /// @brief The walls you can not see, see-through with edges (off after create()). The Collision layer never has
    ///        them: solid, they would hide the map behind them.
    void set_unseen_walls(bool on);
    /// @brief One colour over the finished picture, signs and all: red, green, blue and how much of it (0: none).
    ///        True: it changed.
    bool set_curtain(const std::array<float, 4>& color);
    /// @brief Shows or hides one layer (all but Collision are on after create()).
    void set_layer(WorldLayer l, bool on);
    /// @brief Shows or hides the props' particles (off after create()): the nearest placements in view, up to a
    ///        limit (src/render/world_fx.h). Not under Geometry, nor with the Props layer off. They run with
    ///        set_time's clock.
    void set_effects(bool on);
    bool effects() const;
    /// @brief At most @p particles of them at once; 0: as many as the view shows by itself.
    void set_effects_most(size_t particles);
    /// @brief The lights of set_effects without its particles, rain and snow: the map's lamps, boxes of light and
    ///        doorways, and the lamps its props carry. Off after create().
    void set_lamps(bool on);
    /// @brief Lamps that move, for the next frames: those of a cinematic's actors. With set_lamps() or set_effects().
    void show_lamps(const std::vector<CineLamp>& lamps);
    bool lamps_changing() const;   ///< one comes or goes: the next picture differs
    /// @brief Takes models' particles (prepare_world_effects) for set_effects. Their textures come through
    ///        add_textures (world_effect_texture_ids). The view steps them: give them to one view only.
    void add_effects(const std::vector<WorldEffectLoad>& batch);
    /// @brief The sphere the particles fill at the placement nearest @p from: of scene model @p model, or any (-1).
    ///        False without one.
    bool effect_sphere(const float from[3], int model, float centre[3], float& radius) const;
    /// @brief Whether layer @p l is shown.
    bool layer(WorldLayer l) const;
    /// @brief Numbers from the last presented frame, plus upload counts.
    WorldViewStats stats() const;
    /// @brief True after the device was removed or reset (e.g. a TDR) or the
    ///        targets could not be rebuilt on resize. render(), resize() and
    ///        save_screenshot() then do nothing; the owner should call create()
    ///        and set_world() again (create() clears the flag).
    bool device_lost() const;
    /// @brief Writes the last frame (re-drawn with the last camera) as a
    ///        24-bit BMP. False with no device, no frame yet, or on I/O failure.
    bool save_screenshot(const char* bmpPath);
    /// @brief The same frame as pixels: RGBA rows from the top, as wide and high as resize() last said.
    bool read_pixels(std::vector<uint8_t>& rgba);
    /// @brief A camera that frames the whole map (terrain, bounds and prop
    ///        positions) from above, and a fly speed
    ///        hint (map units per second) when @p speedHint is non-null.
    WorldCamera frame_all(float* speedHint) const;

    /// @brief Replaces the baked sky modes (bake_world_sky, world_sky.h):
    ///        one texture per mode, uploaded once. Empty clears the sky.
    ///        Does nothing before create() or while device_lost().
    /// @param live what moves in that sky (make_world_sky_live), drawn over the
    ///        pictures baked without it and, for the lens flares, over the scene.
    void set_sky(const std::vector<WorldSkyImage>& modes, std::shared_ptr<const WorldSkyLive> live = nullptr);
    /// @brief The time of day the sky shows (Day after create()); takes
    ///        effect next frame.
    void set_sky_time(WorldSkyTime t);
    WorldSkyTime sky_time() const;
    /// @brief The second kind of weather some zones have (MapEnvZone::bindTarget): on, every zone with one shows it, in
    ///        light, haze, filter, sky and particles. Off after create(). The game shows it while something is going on
    ///        there; its files do not say when.
    void set_event_weather(bool on);
    bool event_weather() const;
    /// @brief Whether the map has a zone with one.
    bool has_event_weather() const;
    /// @brief The mode the next frame draws: world_sky_mode(the baked modes,
    ///        sky_time()), and -1 under Geometry or with no sky.
    int sky_mode() const;

    /// @brief Records worker-traced game materials (WorldGameLoad): CPU data
    ///        only; the GPU objects are built by prepare_shader / render() as
    ///        the models come into range. A model already given, an
    ///        out-of-range index or a null `game` (counted failed) is
    ///        ignored after the first. Does nothing before create() or while
    ///        device_lost(). Call it on the thread that renders.
    void add_game_materials(const std::vector<WorldGameLoad>& batch);
    /// @brief Records worker-traced terrain AMATs (In-game shading;
    ///        world_terrain_amats, trace_terrain_game_material): CPU data only;
    ///        each chunk on that AMAT is built for the game shaders by
    ///        prepare_shader / render() under In-game. An AMAT already given
    ///        is ignored; a null `game` counts failed (its chunks keep the
    ///        Materials terrain). Does nothing before create() or while
    ///        device_lost(). Call it on the thread that renders.
    void add_terrain_game_materials(const std::vector<WorldTerrainGameLoad>& batch);
    /// @brief Gives the water preset's worker-traced game material (In-game
    ///        shading; world_water_preset, trace_water_game_material) and
    ///        builds the water mesh on it. Only the first call after
    ///        set_world counts; a null `game` counts failed (the water keeps
    ///        the Materials preset water). Its textures come through
    ///        add_textures (world_water_game_texture_ids). Does nothing
    ///        before create() or while device_lost(). Call it on the thread
    ///        that renders.
    void add_water_game_material(const WorldWaterGameLoad& load);
    /// @brief Builds the game-shader GPU state (shaders from a cache by DXBC
    ///        bytes, input layouts, a GVertex buffer, blend states) of models
    ///        with an instance within shaderRange of @p cam, nearest first,
    ///        until @p budgetMs is spent (<= 0: no limit). render() calls it
    ///        under Shader with a small budget, so the UI thread never
    ///        stalls on it. Returns how many such models still wait for
    ///        their preview, their game data or this build.
    int prepare_shader(const WorldCamera& cam, double budgetMs);

    /// @brief Which zone instances the Foliage layer draws (Colliders after create()).
    void set_foliage_show(FoliageShow s);
    /// @brief `foliageDistanceScale` (1 after create(); <= 0 or non-finite
    ///        reads as 1): every fade range is multiplied by it (and by
    ///        foliage_fade_quality_scale()).
    void set_foliage_distance_scale(float scale);
    /// @brief The client's factor on every layer's fadeRange at the graphics
    ///        quality in force (2): 1.5 (castlemist::world::zone_fade_quality_scale).
    ///        The cull's distance scale is foliageDistanceScale times it.
    float foliage_fade_quality_scale() const;
    /// @brief Verification hook (spec D6 "Headless"): moves @p cam to frame
    ///        the placed Collider instance whose world sphere centre is
    ///        nearest @p cam's position, from 4x its radius back along @p
    ///        cam's view direction (direction and up kept), turns the
    ///        Collision layer on, and writes the sphere's pixel rect {left,
    ///        top, right, bottom} (as animated_screen_rect; all 0 when it is
    ///        off the surface) to @p rect. False, @p cam and the layers
    ///        untouched, when no Collider instance is placed.
    bool focus_zone_tree(WorldCamera& cam, int rect[4]);
    /// @brief Verification hook (GW2_MAPWIN_FOCUS=foliage / foliagemax /
    ///        forest): moves @p cam to foliage_focus_view's ground-level view
    ///        of the tile at @p quantile of placed density (of Collider
    ///        instances only with @p collidersOnly; up kept level). False,
    ///        @p cam untouched, when nothing that counts is placed.
    bool focus_foliage(WorldCamera& cam, float quantile, bool collidersOnly = false) const;

    /// @brief Geometry, Materials or Shader (Materials after create()); takes effect next frame.
    void set_shading(WorldShading s);
    WorldShading shading() const;
    /// @brief Replaces the material settings (defaults after create()); takes
    ///        effect next frame. `maxTextureSize` and `waterBumpTextureIndex`
    ///        only steer what the owner decodes (world_texture_ids).
    void set_material_settings(const WorldMaterialSettings& s);
    const WorldMaterialSettings& material_settings() const;
    /// @brief The Motion toggle (on after create()). Off freezes the material clock.
    void set_motion(bool on);
    bool motion() const;
    /// @brief The map's wind where the camera is (on after create()): it moves the plants of the textured looks and the
    ///        bones that hang in it, feeds the effects that go by it and carries their particles. Off: the air is still. It blows with set_time's clock.
    void set_wind(bool on);
    bool wind() const;
    /// @brief The wind of the last picture.
    castlemist::world::WindNow wind_now() const;
    /// @brief The material clock, seconds; the window drives it.
    void set_time(double seconds);
    /// @brief The clock set by set_time; Motion off freezes it (animating() is false), it does not reset it.
    double time() const;
    /// @brief Materials shading && motion && (a scrolling prop material, a
    ///        water preset, a sky that moves by itself or a playing animated
    ///        placement is loaded); the owner repaints on a timer while true.
    bool animating() const;
    /// @brief Verification hook: moves @p cam to frame the playing animated
    ///        placement (stats().animated) whose world sphere centre is
    ///        nearest @p cam's position, from 4x its radius back along @p
    ///        cam's view direction (direction and up kept). False, and @p cam
    ///        untouched, when none is loaded.
    bool focus_animated(WorldCamera& cam) const;
    /// @brief The pixel rect {left, top, right, bottom} (right and bottom
    ///        exclusive, clamped to the surface) of the projected world sphere
    ///        of the placement focus_animated would pick for @p cam. False
    ///        when none is loaded, or the sphere is wholly behind the camera
    ///        or off the surface.
    bool animated_screen_rect(const WorldCamera& cam, int rect[4]) const;
    /// @brief Verification hook: chunk @p chunk's (index into the scene's
    ///        `terrain.chunks`) §1.2 albedo only (no light, fog or gamma),
    ///        linear, into a @p size x @p size RGBA8 UNORM offscreen target
    ///        drawn orthographically top down; row 0 = north, column 0 = west.
    ///        @p rgba gets size*size*4 bytes, rows tightly packed. The swap
    ///        chain and the next frame are untouched. False when the chunk
    ///        would not draw textured, @p size <= 0, or the device is lost.
    bool capture_chunk_albedo(size_t chunk, int size, std::vector<uint8_t>& rgba);
    /// @brief Verification hook: moves @p cam low over the densest 3000-unit
    ///        cell of loaded props, looking at it 15 degrees below the
    ///        horizon (so the near props fill the lower half and the sky the
    ///        upper). False, @p cam untouched, with no loaded prop.
    bool focus_props(WorldCamera& cam) const;
    /// @brief Points @p cam at a shore (GW2_MAPWIN_FOCUS=water): the
    ///        3000-unit cell of the terrain height grid whose samples are
    ///        nearest half under the water plane, more props breaking ties
    ///        (a harbour over open sea): 2500 units out over the water from
    ///        the cell's wet centroid, away from its dry side, 500 units above
    ///        the water, looking back at the shore 15 degrees down. False (nothing changed)
    ///        without a water plane or a shore.
    bool focus_water(WorldCamera& cam) const;
    /// @brief Verification hook: draws @p frames frames of @p cam (after
    ///        frames / 4 unmeasured warm-up frames) into the back buffer
    ///        without presenting, each waited on, and times each three ways
    ///        (WorldViewBench). stats() is left as it was.
    bool bench(const WorldCamera& cam, int frames, WorldViewBench& out);
    /// @brief The adapter the device runs on (DXGI description), "" before create().
    std::string adapter() const;
    /// @brief One line per UNPROVEN setting or castlemist choice in effect
    ///        (material_setting_warnings), for a log or the status bar.
    std::vector<std::string> warnings() const;

private:
    bool start();
    struct Impl;
    std::unique_ptr<Impl> d;
    CreateFailure createFailure_;
};

} // namespace castlemist::render
