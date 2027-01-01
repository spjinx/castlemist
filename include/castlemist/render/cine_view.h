/// @file
/// @brief CineView: draws one moment of a cinematic into a picture: the map around it
///        (ground, props, water, sky) or a plain floor, and the actors in their poses.
/// @ingroup render
///
/// It owns a Direct3D 11 device and draws off screen, so it has no window and may live on
/// any one thread: every call on that thread. It has the Map window's looks (WorldShading):
/// Geometry and Materials by itself, smoothed; Shader and In-game through a WorldView on the
/// same device, which open_game() makes. The props stand still. Space: the map's, up = -Z.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "castlemist/render/stage_fx.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/world_scene.h"

struct CappedTexture;  // castlemist/extract/model_types.h

namespace castlemist::render {

/// A color mixed into an actor's lit picture: a flash as it is hit, a glow.
struct ActorGlow {
    enum class Way : uint8_t { None, Add, Blend, Twice } way = Way::None;   ///< added, laid over by its alpha, or times two times this
    std::array<float, 4> color{};
};

/// One actor to draw.
struct CineActorDraw {
    int model = -1;                 ///< add_actor_model()'s answer
    std::array<float, 16> world{};  ///< column-major (p' = M p)
    float opacity = 1.0f;
    std::vector<float> palette;     ///< 16 floats a bone (actor_palette()); empty = as modelled
    /// The clip and the seconds in it the pose is from, for the materials a clip moves (Shader and In-game; the
    /// game data given to WorldView::add_actor has the clips). -1: at rest; -2: they stay as they are made.
    int clip = -2;
    float clip_seconds = 0.0f;
    ActorGlow glow;                 ///< not in the Geometry look
    std::vector<int> hidden;        ///< the meshes its clip hides now (ModelMeshCPU::sourceIndex, ascending)
    bool casts = true;              ///< false for what is laid over the screen: no shadow, no lamp, no picture step
    bool fading() const { return opacity < 0.996f; }
    bool hides(int mesh) const { return std::binary_search(hidden.begin(), hidden.end(), mesh); }
};

/// A lamp an actor carries, as it shines in one frame.
struct CineLamp {
    std::array<float, 3> pos{};
    std::array<float, 3> color{};   ///< times its strength
    float full = 0.0f;              ///< full strength up to here,
    float reach = 0.0f;             ///< and nothing from here on
};

/// One frame.
struct CineFrame {
    WorldCamera camera;
    double time = 0.0;                 ///< moves the scrolling materials
    std::vector<CineActorDraw> actors;
    /// The scene's own light, 0..1 and beyond, shining from the viewer. Used without a map.
    std::array<float, 3> light{1, 1, 1};
    bool floor = false;                ///< a plain floor with a grid
    std::array<float, 3> floor_at{};   ///< a point of it
    float floor_cell = 100.0f;         ///< the grid's step
    std::vector<StageFxDraw> effects;  ///< particles and bolts, over the actors
    std::vector<StageRing> rings;      ///< circles on the ground, under the effects
    std::vector<CineLamp> lamps;       ///< those the actors carry, with `picture`
    /// It does not go on from the last frame (a camera cut, a jump in time): shiny things mirror the pictures of the
    /// new place at once, and its lamps are on at once.
    bool jump = false;
    /// In-game: the steps the picture has, as in the Map window. Above Low also the lamps of the map and the actors, and
    /// what stands before the light throws a sharp shadow near the camera; behind that the map's baked one goes on,
    /// when the view has it (WorldView::set_shadow_map). The light is the map's sun, or `light` without a map.
    PictureLook picture = PictureLook::Low;
    uint32_t steps_off = 0;            ///< PictureStep bits the scene goes without
    /// One color over the finished picture, in every look: red, green, blue and how much of it (0: none). How a scene
    /// fades from and to white or black.
    std::array<float, 4> curtain{};
};

struct CineViewStats {
    int props = 0, chunks = 0, actors = 0;  ///< drawn in the last frame
    int models = 0, textures = 0;           ///< on the card
    int particles = 0;                      ///< of CineFrame::effects, in the last frame
    int actors_game = 0;                    ///< of the actors, those on the game's shaders
};

/// An actor's model as WorldView::add_actor takes it (src/render/world_actors.h). Any thread.
std::shared_ptr<const std::vector<ActorPart>> cut_actor_shared(const ModelPreview& model);

class CineView {
public:
    CineView();
    ~CineView();
    CineView(const CineView&) = delete;
    CineView& operator=(const CineView&) = delete;

    /// A device and the shaders: the graphics card, else Windows' software one. False when
    /// neither works. Drops everything given before.
    bool create();
    /// The device was taken away: create() again, then give everything again.
    bool lost() const;
    /// Lets go of the device and all on it; create() starts over.
    void close();

    /// The map to stand in. Its props show as add_models() brings their models.
    void set_world(const castlemist::world::WorldScene& scene);
    void add_models(const std::vector<WorldModelLoad>& batch);
    void add_textures(const std::vector<std::shared_ptr<const CappedTexture>>& batch);
    /// The first of @p modes is the sky.
    void set_sky(const std::vector<WorldSkyImage>& modes);
    /// An actor's model, prepared with its skin (prepare_world_model_shared). -1 when it
    /// cannot be drawn.
    int add_actor_model(const ModelPreview& model, const PreparedModel& prep);

    /// How the next pictures look (Materials after create()). Shader and In-game show Materials
    /// until open_game().
    void set_look(WorldShading look);
    WorldShading look() const;
    /// The view that draws Shader and In-game, made on first use with @p scene (an empty one for a scene
    /// without a map), the textures given so far and all actors. Its map models, sky, game materials and
    /// further textures are the caller's to give, and WorldView::add_actor the actors'. Null when it cannot be made.
    WorldView* open_game(const castlemist::world::WorldScene& scene, std::unique_ptr<FoliageGrid> grid = nullptr,
                         std::unique_ptr<std::vector<DecalPart>> groundDecals = nullptr);
    WorldView* game() const;

    /// Draws @p frame as @p width x @p height RGBA8 pixels, top row first. False when the
    /// device is lost or the size makes no sense.
    bool render(const CineFrame& frame, int width, int height, std::vector<uint8_t>& rgba);
    CineViewStats stats() const;
    /// The same frame would look different a moment later: what shiny things mirror is changing over, or a lamp is.
    bool changing() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

/// The skin palette of @p model for its clip @p clip at @p seconds; with @p weight below 1
/// mixed with clip @p before at @p before_seconds. A clip of -1 is the rest pose. Looping
/// is the caller's. Finite whatever the clip holds; empty for a model without bones.
std::vector<float> actor_palette(const ModelPreview& model, int clip, double seconds, float weight = 1.0f,
                                 int before = -1, double before_seconds = 0.0);

} // namespace castlemist::render
