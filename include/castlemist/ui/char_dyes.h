/// @file
/// @brief Dyes on the whole character: which channels each piece offers, one set of dyes for all of them, the dyes
///        nearest to a colour, and sets that go together.
/// @ingroup ui
///
/// The channel rules are the game's (docs/research/gw2-engine-body-and-gear.md, "Recipe 3: the dye helper"). Plain
/// functions but for dyeable(), which asks the editor what is worn.

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/character/manifest.h"
#include "castlemist/format/colour_match.h"
#include "castlemist/format/composite.h"
#include "castlemist/format/content_map.h"
#include "castlemist/ui/char_editor.h"

namespace castlemist::ui::char_editor {

/// Dye colour ids by channel. 0: the piece's own colour.
using DyeSet = std::array<uint32_t, 4>;

/// CompositeFileData::flags: channel 1 takes the character's skin colour and is no dye channel (bark and leaves of
/// Sylvari armor).
inline constexpr uint8_t kChannel1IsSkin = 2;
/// Whether @p piece has a dye button for channel @p c (0-3): it has the mask, and does not take the skin colour.
bool offers_dye(const composite::CompositeFileData& piece, int c);
/// The material of a channel: 0 cloth, 1 leather, 2 metal, 3 fur.
int dye_material(const composite::CompositeFileData& piece, int c);

/// Dye @p color on channel @p c, as @p material shows it; none when the palette does not have it.
std::optional<character::ManifestDye> dye_on(const cmap::Palette& palette, uint32_t color, int c, int material);

/// One model of what is worn.
struct DyePart {
    Slot slot = Slot::Chest;   ///< the armor's, or that of an outfit's piece
    std::optional<composite::CompositeFileData> piece;   ///< on this body; none: a back item
    std::vector<character::ManifestDye> now;   ///< the dyes it shows
    std::vector<character::ManifestDye> own;   ///< its own: the skin's, and Dye Remover's where it names none
};
/// What gets dye buttons of its own: a piece of armor, the outfit with all its pieces, the back item.
struct DyeThing {
    Slot slot = Slot::Chest;
    std::vector<DyePart> parts;
    int channels = 4;                ///< how many it has: outfit_channels()
    std::array<bool, 4> offered{};   ///< by channel, not by place on the button
    bool skin_channel = false;       ///< channel 1 is the character's skin colour
    /// The dye a channel shows; null when it has none.
    const character::ManifestDye* now(int c) const;
    const character::ManifestDye* own(int c) const;
};

/// How many dye channels the game gives outfit @p id: a number in its record, whatever masks its pieces have.
int outfit_channels(uint32_t id);
/// The own dyes of an armor piece whose skin names @p colors.
std::vector<character::ManifestDye> own_dyes(const cmap::Palette& palette, const composite::CompositeFileData& piece,
                                             const std::array<uint32_t, 4>& colors);
/// Fills in `offered` and `skin_channel` from the parts and `channels`. A back item takes a dye on each channel it has one of its own
/// on, up to the first without.
void settle(DyeThing& thing);

/// What is worn and can be seen: the armor, or the outfit over it, then the back item. No weapons: the game has no dyes
/// for them. Reads the content map.
std::vector<DyeThing> dyeable(const Editor& editor);

/// @p part in @p set: the dye of each channel @p offered, its own colour for 0 and for Dye Remover, as in the game. A
/// channel that takes the skin colour stays as it is.
std::vector<character::ManifestDye> in_set(const cmap::Palette& palette, const DyeThing& thing, const DyePart& part, const DyeSet& set);
/// All of @p things in @p set, for Editor::plan_change(): one change, one step back.
Editor::Picks set_picks(const cmap::Palette& palette, const std::vector<DyeThing>& things, const DyeSet& set);
/// One channel of one thing in another dye; the rest stays.
Editor::Picks channel_picks(const cmap::Palette& palette, const DyeThing& thing, int c, uint32_t color);

// ---- finding a dye -----------------------------------------------------------------------

struct DyeColour {
    uint32_t id = 0;
    std::string name;
    std::array<colour::Rgb8, 4> rgb{};   ///< on cloth, leather, metal, fur
    std::array<colour::Lab, 4> lab{};
};
/// Every dye but Dye Remover, neighbours alike (dyes_by_colour()).
std::vector<DyeColour> dye_book(const cmap::Palette& palette);
const DyeColour* find_dye(const std::vector<DyeColour>& book, uint32_t id);

/// How much each material counts, by its number.
using MaterialShare = std::array<double, 4>;
/// The materials channel @p c has on @p things: how many parts have it in cloth, leather, ... Cloth when none has it.
MaterialShare materials_of(const std::vector<DyeThing>& things, int c);
/// The one that counts most.
int main_material(const MaterialShare& share);

struct DyeMatch {
    size_t at = 0;        ///< in the book
    double apart = 0;     ///< colour::difference(), the mean over the materials by their share
};
/// The whole book, the nearest to @p want first.
std::vector<DyeMatch> nearest_dyes(const std::vector<DyeColour>& book, colour::Rgb8 want, const MaterialShare& share);
/// "Almost the same", "Close", ... for a DyeMatch::apart.
const char* closeness(double apart);

struct ReadySet {
    std::string name;
    DyeSet dyes{};
};
/// A few sets that go with @p start: lighter and darker ones, the opposite colour, its neighbours. Empty when the book
/// does not have it.
std::vector<ReadySet> sets_from(const std::vector<DyeColour>& book, uint32_t start, const std::array<MaterialShare, 4>& share);
/// The nearest dye for each colour, no dye twice; channels past the last colour start over.
DyeSet set_of(const std::vector<DyeColour>& book, const std::vector<colour::Rgb8>& colours, const std::array<MaterialShare, 4>& share);

} // namespace castlemist::ui::char_editor
