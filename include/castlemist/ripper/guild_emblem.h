/// @file
/// @brief Guild emblems: the game's two lists of pictures, and one emblem drawn from them.
///
/// An emblem is a background in one dye and a picture in two, each of them turned over as asked.
/// draw_emblem() follows the program step by step; docs/research/gw2-guild-emblems.md has the rules
/// and how they were checked. Everything but load_emblem_lists() and load_emblem_layers() is pure.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "castlemist/character/guild_emblem.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/format/content_map.h"
#include "castlemist/ripper/dye.h"

struct Gw2Dat;

namespace castlemist::ripper {

/// One entry of a list. A background has one file; an emblem has its picture, then its masks.
struct EmblemImage {
    uint32_t id = 0;   ///< the web API's id
    std::vector<uint32_t> files;
};
struct EmblemLists {
    std::vector<EmblemImage> backgrounds, foregrounds;   ///< in the game's order
    bool complete() const { return !backgrounds.empty() && !foregrounds.empty(); }
};

/// How an emblem is turned over; the numbers are the game's.
enum EmblemFlip : uint8_t { kFlipBackgroundX = 1, kFlipBackgroundY = 2, kFlipForegroundX = 4, kFlipForegroundY = 8 };

/// What a guild chose.
using Emblem = castlemist::character::GuildEmblem;

/// The color palette (cmap::palette) with the 26 dyes the game's emblem window offers.
inline constexpr uint32_t kEmblemPalette = 18;
/// A drawn emblem is this many pixels wide and high.
inline constexpr int kEmblemSize = 256;

/// The list with @p guid in a decompressed content pack; empty when the pack has it not.
std::vector<EmblemImage> read_emblem_images(std::span<const uint8_t> pack, std::span<const uint32_t> file_refs,
                                            const std::array<uint8_t, 16>& guid);
extern const std::array<uint8_t, 16> kEmblemBackgrounds, kEmblemForegrounds;
/// Both lists of an archive. Reads one content pack, or all when the game moved them.
EmblemLists load_emblem_lists(Gw2Dat& dat);

/// The pictures of an emblem, RGBA8, all @c size wide and high. An empty one is not drawn.
struct EmblemLayers {
    int size = 0;
    std::vector<uint8_t> background, picture;
    std::vector<std::vector<uint8_t>> masks;   ///< the red channel counts
};
/// Reads the pictures of @p background and @p foreground (null: none) at @p size, from their
/// full-size files when that is over 128. False when one of them does not read.
bool load_emblem_layers(Gw2Dat& dat, const EmblemImage* background, const EmblemImage* foreground, int size, EmblemLayers& out);
/// @p rgba from @p from pixels to @p to, by averages. @p to divides @p from.
std::vector<uint8_t> shrink_picture(const std::vector<uint8_t>& rgba, int from, int to);

/// The dye as the game puts it on an emblem: its cloth values. @p lift: a little brighter, as the
/// game does in its list of backgrounds so that dark ones show.
ColorMatrix emblem_dye(const cmap::PaletteColor& color, bool lift = false);

/// The emblem, RGBA8, layers.size wide and high, with the alpha the game stores.
std::vector<uint8_t> draw_emblem(const EmblemLayers& layers, const std::array<ColorMatrix, 3>& dyes, uint8_t flips);
/// How banners and armor use that alpha: half of it already covers.
void solid_emblem(std::vector<uint8_t>& rgba);
/// The picture on one plain color; no alpha is left.
void lay_on(std::vector<uint8_t>& rgba, std::array<uint8_t, 3> under);

/// @p e drawn from the archive's pictures and dyes (the content map's), RGBA8, kEmblemSize wide and high, the
/// alpha as stored. The last few are kept. Null when there is nothing to draw or a part of it is not there.
std::shared_ptr<const std::vector<uint8_t>> emblem_picture(Gw2Dat& dat, const Emblem& e);

/// Models that take an emblem. The first five are the game's own choice in its emblem window.
struct EmblemModel {
    const char* name;
    uint32_t file;
};
inline constexpr EmblemModel kEmblemModels[] = {{"Guild shield", 65742},    {"Guild bow", 65766},     {"Guild staff", 65760},
                                                {"Guild rifle", 65778},     {"Carried banner", 60348}, {"Standing banner", 60402},
                                                {"Guild backpack", 65748}, {"Guild cape", 2229228}};
/// Puts @p rgba (kEmblemSize wide and high, the alpha as stored) in the emblem slot of every
/// material of @p model that has one, in place of the last one put there. False when none has.
/// Only the game's own shaders draw it (ModelPreview::gameMaterials).
bool put_emblem_on(ModelPreview& model, const std::vector<uint8_t>& rgba);

/// @name The web API's answers
/// @{
/// /v2/guild/search: the first guild id; empty when there is none or it is no guild id.
std::string guild_id_from_search(std::string_view json);
/// /v2/guild/<id>: the guild's emblem; none when it has not made one or the answer does not read.
using castlemist::character::emblem_from_guild;
/// @}

} // namespace castlemist::ripper
