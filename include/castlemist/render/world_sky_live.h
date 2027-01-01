/// @file
/// @brief The parts of the Map window's sky that move: the sky cards and the
///        clouds, drawn over a sky picture baked without them, and the lens
///        flares of the cards (docs/research/gw2-sky-motion.md). No Direct3D
///        here: what is drawn at a moment is worked out from the clock alone,
///        so the same moment always gives the same picture.
/// @ingroup render
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "castlemist/exportgltf/sky_bake.h"
#include "castlemist/exportgltf/sky_export.h"
#include "castlemist/render/world_prep.h"

namespace castlemist::render {

/// @brief The four materials a sky card can have, all the maps use (dataGlobal, client data of 2026-12-20).
inline constexpr uint32_t kSkyFlowMaterial = 1262294;       ///< a flame or cloud that flows
inline constexpr uint32_t kSkyFlowCellsMaterial = 1794548;  ///< the same with a flipbook
inline constexpr uint32_t kSkyRippleMaterial = 3135800;     ///< a picture that two moving maps bend
inline constexpr uint32_t kSkyCellsMaterial = 1019343;      ///< a flipbook

/// @brief The lens flares' material that shows a frame without mixing in the next (the other one, 1498571, mixes).
inline constexpr uint32_t kFlareStillMaterial = 1383306;

/// @brief How one layer is shaded.
enum class SkyLayerKind : uint8_t { Card, Flow, FlowCells, Ripple, Cells, Cloud, Count };

/// @brief A card or cloud layer at one moment: a quad seen from the camera and its shader's numbers. The
///        layout is the constant buffer's, less the camera.
struct SkyLayerValues {
    float corner[4][4] = {};       ///< from the camera, map axes; a triangle strip
    float uv01[4][4] = {};         ///< UV sets 0 (xy) and 1 (zw)
    float uv2[4][4] = {};          ///< UV set 2 (xy)
    float transform[6][4] = {};    ///< rows A and B of UV sets 0, 1, 2: u' = A.x u + A.y v + A.z
    float fog[4] = {}, sunDir[4] = {}, sunColor[4] = {}, sh[3][4] = {};
    float skypara[4] = {}, skyparb[4] = {};
    float time[4] = {};            ///< clock, day weight, how much of the night's / of the day's texture is there
    float cell[4] = {0, 1, 0, 1}, nextCell[4] = {0, 1, 0, 1}, flip[4] = {};
    float material[12][4] = {};    ///< a card material's constants, or a cloud's numbers (see layers())
};
struct SkyLayer {
    SkyLayerKind kind = SkyLayerKind::Card;
    uint32_t textures[5] = {};     ///< fileIds; Card: the night's, the day's
    bool marked = false;           ///< the sun's card: where it is bright, light rays start (card flag 2)
    SkyLayerValues v;
};

/// @brief One lens flare picture at a moment: four corners around the camera (map axes, a triangle strip)
///        with this frame's and the next frame's UVs.
struct SkyFlareQuad {
    float corner[4][3] = {}, uv[4][4] = {};
    float color[4] = {};           ///< red, green, blue, alpha, without what hides the flare
    float blend = 0;               ///< from this frame to the next
};
/// @brief A lens flare at a moment.
struct SkyFlareDraw {
    uint32_t texture = 0;
    float at[3] = {};              ///< where it shines, from the camera
    float disc[2][3] = {};         ///< the two half-axes of the disc that must be in sight, at `at`
    float fadeBand[2] = {};        ///< fades out between these two distances from the middle of the screen (1: its edge)
    std::vector<SkyFlareQuad> quads;
};

/// @brief The sky at a place: what the env blocks that count there make of it, each by its weight. The client mixes
///        haze, light and sky numbers into one set, and draws each block's own cards and clouds as strongly as the
///        block counts (docs/research/gw2-sky.md, "the sky by place").
struct SkyPlace {
    castlemist::exportgltf::sky::ApproxInputs in;            ///< haze and light
    castlemist::model::Extractor::MapSkyParams params;       ///< the sky numbers
    std::array<float, 4> sets{};                             ///< how much of the map's picture sets 0 to 3 shows
    struct Block {
        const castlemist::model::Extractor::MapEnvZone* zone = nullptr;   ///< null: the map's own
        float w = 0;
    };
    std::vector<Block> cards, clouds;                        ///< whose show, and how strongly
};

/// @brief What the view needs of a map's sky to move it. Made once per map; read-only after that.
struct WorldSkyLive {
    castlemist::model::Extractor::MapSky sky;               ///< its cards, clouds, params and skyDistance
    std::array<castlemist::exportgltf::sky::ApproxInputs, 3> inputs;   ///< by mode: day, night, dusk
    std::unordered_map<uint32_t, std::shared_ptr<const castlemist::exportgltf::sky::Image>> textures;
    std::array<bool, 3> live{};       ///< by mode: its cards and clouds are drawn live, not baked. All of them on a
                                      ///< map with zones: they change from place to place
    std::array<bool, 3> runs{};       ///< by mode: something of the map's own changes with the clock (else only with the camera)

    /// @brief The layers of sky mode @p mode (0 day, 1 night, kWorldSkyDusk) at @p clock seconds from
    ///        @p eye, in drawing order: the cards in card order, then the clouds, the farthest first.
    ///        A cloud layer over @p ground (how high most of the map's land is) stays overhead when the eye
    ///        climbs past it: the window looks at a map from far higher than the game ever does.
    ///        @p here: the sky where the eye is; null: the map's own block with `inputs`.
    std::vector<SkyLayer> layers(int mode, double clock, const float eye[3], float ground = 1e30f,
                                 const SkyPlace* here = nullptr) const;
    /// @brief The flares of mode @p mode seen from @p eye along @p fwd (@p right, @p up: the screen's axes,
    ///        all unit length); none at dusk, when the game fades every flare out.
    std::vector<SkyFlareDraw> flares(int mode, double clock, const float eye[3], const float fwd[3],
                                     const float right[3], const float up[3], const SkyPlace* here = nullptr) const;
    /// @brief Whether mode @p mode has a flare in any block, and whether one plays frames; the map's own, or those @p here.
    bool has_flares(int mode) const;
    bool flares_run(int mode, const SkyPlace* here = nullptr) const;
    /// @brief Whether any block has a card in mode @p mode that light rays start from.
    bool has_rays(int mode) const;
    /// @brief `runs` for the cards and clouds that show at @p here.
    bool runs_at(int mode, const SkyPlace& here) const;
};

/// @brief Reads what moves in @p in's sky (load_sky_textures with its `live` textures) and takes the
///        textures it needs. Lines for @p warnings when a mode is live. Null without a sky.
std::shared_ptr<const WorldSkyLive> make_world_sky_live(const castlemist::exportgltf::sky::SkyInputs& in,
                                                        std::vector<std::string>& warnings);

/// @brief The approximate sky's pictures with dusk (bake_world_sky, add_dusk_sky), for @p live: a mode that
///        is live is baked without cards and clouds and marked WorldSkyImage::bare; the others are baked whole.
///        On a map with zones instead every picture a place can show, each once (WorldSkyImage::sets), so that a
///        border finds both ready.
std::vector<WorldSkyImage> bake_world_sky_live(const castlemist::exportgltf::sky::SkyInputs& in, int width,
                                               std::vector<std::string>& warnings, const WorldSkyLive* live);

/// @brief The texture movement of a card @p clock seconds after the map opened: rows A and B of its UV
///        transform (0x140cb6990). The size runs to and fro in its range, the turn is about the middle.
void sky_card_transform(const castlemist::model::Extractor::MapSkyCard::TextureAnimation& a, double clock, float rowA[4],
                        float rowB[4]);
/// @brief The flipbook's two cells {u0, u1, v0, v1} and how far it is from the first to the second.
void sky_card_flipbook(const castlemist::model::Extractor::MapSkyCard::Flipbook& f, double clock, float cell[4],
                       float next[4], float& blend);

} // namespace castlemist::render
