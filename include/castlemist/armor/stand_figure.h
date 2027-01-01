#ifndef CASTLEMIST_ARMOR_STAND_FIGURE_H
#define CASTLEMIST_ARMOR_STAND_FIGURE_H

// What a homestead stand holds (format/stand_payload.h), as a model: the figure in its look, skins,
// dyes and pose, or the weapon, in the space of the stand's own model. Placed with the stand's world
// matrix it stands as in the game. Which numbers are proven: docs/research/gw2-saved-looks.md.
//
// Two steps: find_stand() asks the content map (its reader held) and is quick; a StandBuilder reads
// the archive and takes about a second per figure, on any one thread.

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/armor/dress.h"
#include "castlemist/character/manifest.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/format/composite.h"
#include "castlemist/format/face_sliders.h"
#include "castlemist/format/stand_payload.h"
#include "castlemist/ripper/assemble.h"

struct Gw2Dat;

namespace castlemist::armor {

struct StandLook {
    look::StandPayload payload;
    std::vector<std::pair<std::string, std::string>> lines;   ///< "Chest" -> the skin and its dyes, for people
    std::vector<std::string> notes;                           ///< what is not as in the game, a short sentence each
    character::CharacterManifest manifest;                    ///< a figure's race, sex and pieces
    ripper::AssemblyOptions options;                          ///< ... its look
    uint32_t display = 0;                                     ///< the stand's own model, for a weapon
    uint32_t weapon_file = 0;                                 ///< a weapon's model
    uint8_t weapon_type = cmap::SkinFacts::kUnknown;          ///< SkinFacts::part
    /// There is something to build.
    bool ready() const { return weapon_file != 0 || !manifest.race.empty(); }
};

struct StandSource {
    const composite::Composite* comp = nullptr;
    const std::vector<face::SliderSet>* sliders = nullptr;
    DressSource skins;
};
StandLook find_stand(const look::StandPayload& payload, const StandSource& source);

/// Weapon -> the display's hook: the turn (rows of a column-vector 3x3) and the place the game has
/// for a weapon of type @p type (SkinFacts::part), and for the 14 skins it places by hand.
/// False for a type no display takes.
struct WeaponHold {
    std::array<std::array<float, 3>, 3> turn{};
    std::array<float, 3> at{};
};
bool weapon_hold(uint8_t type, uint32_t skin, WeaponHold& out);

/// Moves @p weapon from its own space to that of the display @p display (its joints are read).
void hold_weapon(ModelPreview& weapon, const ModelPreview& display, const WeaponHold& hold);

/// Takes out the effect surfaces wider than any body (the star field around back item skin 9732):
/// without the game's own shader they are solid sheets.
void drop_wide_effects(ModelPreview& figure);
/// A posed character as one still model: its shape keys in the mesh, no rig and no clips, scaled by
/// @p height and moved by @p at.
void make_still(ModelPreview& figure, float height, const std::array<float, 3>& at);

/// One figure after another; keeps the archive open and what the last figure shares with the next.
class StandBuilder {
public:
    explicit StandBuilder(std::string dat_path);
    /// The figure of @p look, its textures decoded. Null with @p why (a plain sentence).
    std::shared_ptr<ModelPreview> figure(const StandLook& look, std::string& why);

private:
    std::string dat_path_;
    ripper::CharacterComposer composer_;
};
/// The order that keeps StandBuilder quick: figures that share a race and a body next to each other.
bool builds_before(const StandLook& a, const StandLook& b);

}  // namespace castlemist::armor

#endif  // CASTLEMIST_ARMOR_STAND_FIGURE_H
