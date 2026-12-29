/// @file
/// @brief CineView: draws one moment of a cinematic into a picture: the map around it
///        (ground, props, water, sky) or a plain floor, and the actors in their poses.
/// @ingroup render
///
/// It owns a Direct3D 11 device and draws off screen, so it has no window and may live on
/// any one thread: every call on that thread. The map is drawn in the Map window's
/// Materials look, by the same shaders; the props stand still. Space: the map's, up = -Z.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "castlemist/render/world_prep.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/world_scene.h"

struct CappedTexture;  // castlemist/extract/model_types.h

namespace castlemist::render {

/// One actor to draw.
struct CineActorDraw {
    int model = -1;                 ///< add_actor_model()'s answer
    std::array<float, 16> world{};  ///< column-major (p' = M p)
    float opacity = 1.0f;
    std::vector<float> palette;     ///< 16 floats a bone (actor_palette()); empty = as modelled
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
};

struct CineViewStats {
    int props = 0, chunks = 0, actors = 0;  ///< drawn in the last frame
    int models = 0, textures = 0;           ///< on the card
};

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

    /// Draws @p frame as @p width x @p height RGBA8 pixels, top row first. False when the
    /// device is lost or the size makes no sense.
    bool render(const CineFrame& frame, int width, int height, std::vector<uint8_t>& rgba);
    CineViewStats stats() const;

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
