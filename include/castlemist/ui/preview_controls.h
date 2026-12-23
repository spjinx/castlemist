/// @file
/// @brief The Character Ripper preview's view controls, without any window: which
///        armor is on show, the light, and the pose.
/// @ingroup ui
///
/// RipperTool (shell_character.h) keeps one of each and the shell's View page
/// drives them. Nothing here touches an export: armor taken off for the preview
/// is left out of the preview's own copy of the manifest only, so the body under
/// it shows the way the game would show it bare. The body meshes are never dropped:
/// under armor that is worn they stay in the model, hidden by UV discard alone
/// (ripper::AssemblyOptions::keep_covered_body).

#pragma once

#include <array>
#include <set>
#include <string>
#include <vector>

#include "castlemist/character/manifest.h"

namespace castlemist::ui::preview {

/// The pieces the preview can take off, in the order the View page lists them.
/// The manifest's own slot names; "Helm" takes "HelmAquatic" with it.
inline constexpr std::array<const char*, 7> kArmorSlots = {"Helm",     "Shoulders", "Coat", "Gloves",
                                                           "Leggings", "Boots",     "Backpack"};
/// "Head", "Shoulders", "Chest", "Hands", "Legs", "Feet", "Back": the labels shown.
const char* armor_label(int index);

/// Which armor slots are taken off.
class ArmorToggles {
public:
    bool shown(int index) const;
    void set_shown(int index, bool on);
    /// Every piece on (true) or off (false).
    void set_all(bool on);
    bool all_shown() const { return off_.empty(); }
    bool none_shown() const { return off_.size() == kArmorSlots.size(); }
    const std::set<std::string>& off() const { return off_; }
    bool operator==(const ArmorToggles&) const = default;

private:
    std::set<std::string> off_;
};

/// @p manifest with the pieces in @p toggles' off slots left out. Weapons and
/// anything else stay. The input is not changed.
character::CharacterManifest without_hidden(const character::CharacterManifest& manifest,
                                            const ArmorToggles& toggles);

/// The preview's light. Defaults are the renderer's own; is_default() means
/// "as the main view lights a model" (no headlight).
struct Light {
    float turn = 0;          ///< degrees, -180..180: the light swung left / right
    float height = 0.22f;    ///< 0..1: from in front (0) up and over the top (1)
    float brightness = 1;    ///< 0..4: the direct light
    float ambient = 1;       ///< 0..3: the light from all around
    bool follow = false;     ///< the light moves with the camera (turn and height apply)

    /// Each value kept in its range (a NaN becomes the default).
    void clamp();
    bool is_default() const;
    void reset() { *this = Light{}; }
    bool operator==(const Light&) const = default;
};

/// A slider change: turn and height only mean something when the light follows
/// the camera, so moving one turns following on.
void set_turn(Light& light, float degrees);
void set_height(Light& light, float height);

/// What the preview's pose is.
struct Pose {
    enum class Kind { Bind, Playing, Paused };
    Kind kind = Kind::Bind;
    int clip = -1;      ///< -1 with Bind
    float time = 0;     ///< seconds into the clip
};

/// Frames in a clip of @p duration seconds at @p fps (at least 1).
int frame_count(float duration, float fps = 30.0f);
/// The time of frame @p frame (clamped to the clip) at @p fps.
float frame_time(int frame, float duration, float fps = 30.0f);
/// The frame at @p time (clamped to the clip) at @p fps.
int frame_at(float time, float duration, float fps = 30.0f);

/// Pose changes, the way the View page asks for them.
Pose bind_pose();
/// Picks @p clip and plays it from the start (a negative clip is the bind pose).
Pose play(int clip);
/// The race's idle clip among @p names: the shortest name holding "ugmidle" (the
/// unarmed stand), else the shortest holding "idle"; -1 when there is none.
int idle_clip(const std::vector<std::string>& names);
/// Pauses where it is (the bind pose stays the bind pose).
Pose pause(const Pose& pose, float now);
/// Pauses @p pose on frame @p frame of a clip @p duration long.
Pose pause_on_frame(const Pose& pose, int frame, float duration, float fps = 30.0f);

} // namespace castlemist::ui::preview
