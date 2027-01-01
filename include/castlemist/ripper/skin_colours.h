/// @file
/// @brief The colors a skin shows by itself, and the skins that go with a color.
///
/// Armor is read as its pictures are in its own dyes, back items (in theirs) and weapons as the game's shaders draw them. What counts is the surface: the
/// colors are taken all over the model, each place for its size, so a color in a corner of a texture that nothing
/// uses is not there. Skin that shows through a piece, holes, glows and effects are left out. How well it works:
/// docs/research/gw2-skin-colors.md.
///
/// Reading every skin takes a few minutes; pack_skin_colours() keeps the result for the archive it is of.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "castlemist/character/manifest.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/format/colour_match.h"
#include "castlemist/ripper/armor_preview.h"

struct Gw2Dat;
class MaterialBlendWords;

namespace castlemist::ripper {

struct SkinColour {
    colour::Rgb8 rgb{};
    uint8_t share = 0;   ///< of the surface, in 255ths
    bool operator==(const SkinColour&) const = default;
};
struct SkinColours {
    uint32_t skin = 0;
    uint32_t file = 0;   ///< the model it was read from
    bool dyed = false;   ///< it has dye channels: these are its own dyes
    std::vector<SkinColour> main;   ///< the largest share first; none: it could not be read, or shows no color
    bool operator==(const SkinColours&) const = default;
};

/// What to read for one skin.
struct SkinPaint {
    uint32_t skin = 0, file = 0;
    PieceOf piece;                              ///< armor: whose piece it is; else empty
    std::vector<character::ManifestDye> dyes;   ///< its own
    bool same_look(const SkinPaint& o) const;   ///< one reading does for both
};
/// Every armor, weapon and back skin with a model, by skin id, the same looks one after another. Armor on the first
/// race of @p comp that has a piece for it, a human man first. Reads the content map.
std::vector<SkinPaint> skins_to_paint(const composite::Composite& comp);

/// The main colors of a model's surface and their shares.
std::vector<SkinColour> surface_colours(const ModelPreview& model);
/// Reads the skin's model and pictures. Any thread, each with its own @p dat; @p words is for all of them.
SkinColours read_skin_colours(Gw2Dat& dat, const SkinPaint& what, MaterialBlendWords& words);

/// The file kept beside the index. @p archive: which Gw2.dat it is of (db::ArchiveIdentity).
std::vector<uint8_t> pack_skin_colours(const std::vector<SkinColours>& all, const std::string& archive);
/// Null when it is of another archive or another version, or is broken.
std::optional<std::vector<SkinColours>> unpack_skin_colours(std::span<const uint8_t> file, const std::string& archive);

struct SkinMatch {
    size_t at = 0;       ///< in the list
    double share = 0;    ///< how much of the surface has the color, 0 to 1; a color near it counts for a part
    double apart = 0;    ///< how far its nearest color is: skin_colour_distance()
};
/// colour::difference() with lightness counted half: one color is darker in the folds and brighter in the sun.
double skin_colour_distance(const colour::Lab& x, const colour::Lab& y);
/// The skins that have the color, the one with the most of it first.
std::vector<SkinMatch> skins_in_colour(const std::vector<SkinColours>& all, colour::Rgb8 want);

} // namespace castlemist::ripper
