#ifndef CASTLEMIST_RIPPER_BONE_RULE_H
#define CASTLEMIST_RIPPER_BONE_RULE_H

// The game's bone scale rule, once for everything that uses it: body types baked into a
// character (ripper/physique.h), the character view, and bone scale files on their model
// (ui/shell_bone_play.h). The face's bone regions have the same records (ripper/face_morphs.h).
//
// A record names a bone and has nine values: a turn (degrees), a size and a place (x y z each).
// The size and the place are factors: 0 is no change, 0.2 is a fifth more. The place's factors go
// on the bone's place on its parent, along the parent's axes, so 0.2 on a finger's root puts it a
// fifth further out, on the left hand as on the right one.
//
//   t     = value * (value < 0 ? |min| : max)
//   turn  = the sum of t * turn                      (-180 to 180)
//   size  = the product of (1 + t * size), at least 0.1
//   place = the product of (1 + t * place), at least 0.1
//
// In the bone's own frame the size comes first, then the turn. All of it carries down to the
// child bones, except the size of a bone with flag bit 1: its children neither grow nor move for
// it. Flag bit 2 gives the change to the bone's twin too ("...l" and "...r"); the last change
// that reaches a bone in one of these two ways replaces the ones before it.
//
// Proof and sources: docs/research/gw2-armor-skins-and-dyes.md, "Physique and face presets". The
// rule was traced in the client by Ridwan Hidayatullah (the original Castlemist, MIT, commit ed2c257).

#include <array>
#include <cstdint>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/format/composite.h"

namespace castlemist::ripper {

inline constexpr uint8_t kBoneSizeKept = 1;     ///< record flag: the size stays on its bone
inline constexpr uint8_t kBoneBothSides = 2;    ///< record flag: the change is for the bone's twin too

/// How much of a record applies at its region's `value`: `t` above.
double bone_amount(double value, double min, double max);

/// One record at the amount it applies.
struct BoneRecord {
    uint64_t bone = 0;   ///< tokenizeBoneName
    uint8_t flags = 0;
    double amount = 0;
    std::array<float, 9> values{};   ///< turn x y z (degrees), size x y z, place x y z
};

/// What the records do to one bone.
struct BoneChange {
    std::array<double, 3> turn{0, 0, 0}, size{1, 1, 1}, place{1, 1, 1};
    bool kept = false;   ///< the size stays on the bone
    bool any = false;
};

/// One change per joint, by the rule above.
std::vector<BoneChange> bone_changes(const std::vector<ModelJoint>& joints, const std::vector<BoneRecord>& records);

/// A preset's records at its own values.
std::vector<BoneRecord> preset_records(const composite::BoneScalePreset& preset);

/// The turn as a 3x3, row-major, column vectors (v' = m * v): about z, then x, then y.
std::array<double, 9> turn_matrix(const std::array<double, 3>& degrees);

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_BONE_RULE_H
