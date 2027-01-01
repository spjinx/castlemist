#ifndef CASTLEMIST_RIPPER_SAVED_LOOK_H
#define CASTLEMIST_RIPPER_SAVED_LOOK_H

// The game's 45 numbers of a character's look (format/saved_look.h) as the ripper's options, and
// the options as those numbers. docs/research/gw2-saved-looks.md says which number is what.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "castlemist/format/composite.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/face_sliders.h"
#include "castlemist/format/saved_look.h"
#include "castlemist/ripper/assemble.h"

namespace castlemist::ripper {

/// What a race and sex offers: the numbers are places in its lists.
struct LookLists {
    const composite::CompositeRace* race = nullptr;
    const face::SliderSet* sliders = nullptr;   ///< null: no sliders and no body types
    /// A palette by its uid (null: unknown). Empty: cmap::palette, for which the content map must be loaded.
    std::function<const cmap::Palette*(uint32_t)> palette;
};

/// Puts @p look into @p options: face, hair, ears, beard, body type, pattern, colours, glow and
/// sliders. The rest of @p options stays. @p left_out gets a short name of each thing that could
/// not be used ("the hair colour"), and "the height", which the options have no place for.
void apply_saved_look(AssemblyOptions& options, const look::SavedLook& look, const LookLists& lists,
                      std::vector<std::string>* left_out = nullptr);

/// The numbers for @p options. Start from @p base, the look they were opened from (for a character
/// made in another way, a_saved_look): a number changes only where the options no longer show what it
/// gives, so an untouched look keeps all 45. @p left_out gets what the numbers cannot say; the
/// nearest one is taken.
look::SavedLook saved_look_of(const AssemblyOptions& options, const LookLists& lists, const look::SavedLook& base,
                              std::vector<std::string>* left_out = nullptr);

/// A plain look of the race and sex to start from: the game's first ready-made one, or the middle of
/// everything where it has none.
look::SavedLook a_saved_look(const LookLists& lists);

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_SAVED_LOOK_H
