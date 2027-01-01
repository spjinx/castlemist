/// @file
/// @brief Maps an NPC's look preset (a composite variant) onto the Character Ripper's inputs.
/// @ingroup npc

#pragma once

#include "castlemist/character/manifest.h"
#include "castlemist/format/composite.h"
#include "castlemist/npc/catalogue.h"
#include "castlemist/ripper/assemble.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace castlemist::npc {

/// What the Character Ripper needs to dress one NPC look.
struct NpcAssembly {
    character::CharacterManifest manifest;  ///< Armour pieces (status Ok, skin_token set), race and gender.
    ripper::AssemblyOptions options;        ///< Face, hair, ears, skin style, physique and tints.
    std::vector<std::string> notes;         ///< Everything that could not be resolved.
};

/// Maps look `look_index` of `npc` through `composite`. nullopt (never a throw) when the look cannot be
/// resolved at all: no such look record, no race record for its race token, or no variant of that name.
/// `why`, when non-null, then receives the reason (e.g. "variant xpkurzwar: not in composite").
/// Anything partial (an unknown component, an unparsable colour) is a note on a returned result instead.
std::optional<NpcAssembly> npc_assembly(const NpcRecord& npc, size_t look_index,
                                        const composite::Composite& composite, std::string* why = nullptr);

/// The player's race whose body look @p look_index of @p npc has ("NornMale"); "" for any other body or no such look.
std::string player_race(const NpcRecord& npc, size_t look_index);

/// Note added when variant colours were applied.
inline constexpr const char* kColorsNote = "the colors are close, not exact";

/// A variant colour as a dye shift: the measured mapping of candidate_color_shift, for every tuple (the
/// identity tuple {128,128,0,128,128} gives the neutral shift). See the spec's "Colour bytes".
std::optional<character::DyeShift> variant_color_shift(const composite::VariantColor& c);

/// The measured mapping: brightness byte - 128, contrast / 128,
/// hue * 360 / 256 degrees, saturation / 128, lightness / 128.
character::DyeShift candidate_color_shift(const composite::VariantColor& c);

}  // namespace castlemist::npc
