#ifndef CASTLEMIST_RIPPER_INFUSION_H
#define CASTLEMIST_RIPPER_INFUSION_H

// An infusion (format/infusions.h) on an assembled character: colours and patterns go into its
// textures, for every view and export, and what cannot is said in words. How each of the client's
// ways of colouring comes out as textures: docs/research/skin-infusions.md.

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "castlemist/character/manifest.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/format/infusions.h"
#include "castlemist/native/gw2dat.h"

namespace castlemist::ripper {

struct ImageRgba;

/// By texture index, one byte a texel: the alpha the game's shaders read there. A character's own
/// textures have only holes in theirs; in the game it is also where the skin takes a pattern.
using GameAlpha = std::map<int, std::vector<uint8_t>>;
GameAlpha::mapped_type alpha_of(const ImageRgba& image);

struct InfusionWear {
    const infusion::Effects* effects = nullptr;
    /// For the views: one picture with the light in it, and the game's own shaders changed too
    /// (ModelPreview::gameMaterials). Off: base colour and glow apart, as a lit engine adds them up.
    bool preview = false;
    const GameAlpha* alpha = nullptr;   ///< a texture that is not there: its own
    std::function<bool()> stop;
};

struct InfusionResult {
    size_t meshes = 0;        ///< how many it reached
    bool edge_light = false;  ///< a colour along the edges (infusion::Op::Rim) was left out
    bool pattern = false;     ///< a pattern was drawn into the textures
    bool moving = false;      ///< ... and it moves in the game
    bool turning = false;     ///< ... and its glow is not the same from every side
    bool failed = false;      ///< a pattern could not be drawn
};

/// Colours @p model. Not its weapons and back item: only the body and what is worn on it.
InfusionResult wear_infusion(ModelPreview& model, Gw2Dat& dat, const InfusionWear& wear);

/// Puts the infusion to show of @p worn (character::FetchResult::infusions) on @p manifest, with its
/// name when the content map is there. Nothing to do when none shows. Reads the archive's list once.
void show_worn_infusion(character::CharacterManifest& manifest, const std::vector<uint32_t>& worn, Gw2Dat& dat);
/// The same with an archive of its own, opened from @p dat_path. What went wrong, or "": the character
/// is there without its infusion then. Threadsafe.
std::string show_worn_infusion(character::CharacterManifest& manifest, const std::vector<uint32_t>& worn, const std::string& dat_path);

/// The sentences for the export's report: what of the infusion @p name is not in the file.
std::vector<std::string> infusion_notes(const std::string& name, const infusion::Effects& effects, const InfusionResult& done);

/// @name Colours, as the client's shaders add them (0..255, the numbers of the textures)
/// @{
struct InfusedPixel { uint8_t base[3], glow[3]; };
/// @p base under a tint of @p op, @p glow what already shines there. In a white light base + glow
/// (added as light, not as numbers) is the game's colour, in the dark glow is.
InfusedPixel infuse_pixel(const uint8_t base[3], const uint8_t glow[3], infusion::Op op, uint32_t argb);
/// @p lit less @p glow, as light.
uint8_t without_glow(uint8_t lit, uint8_t glow);
/// @}

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_INFUSION_H
