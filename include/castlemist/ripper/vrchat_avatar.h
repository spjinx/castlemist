#ifndef CASTLEMIST_RIPPER_VRCHAT_AVATAR_H
#define CASTLEMIST_RIPPER_VRCHAT_AVATAR_H

// The VRChat avatar export together with its GW2 locomotion (package U3, U1 item 4):
// export_vrchat plus the race's animator plan (ripper/animator.h) and the
// <name>.animator.json beside the .fbx that the Unity menu
// Castlemist > Avatar > Build GW2 Locomotion reads. The same steps as
// `gw2dat_cli character-vrchat --animator --stance ...`, so the app writes
// what the command line does.

#include <cstddef>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "castlemist/character/manifest.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/vrchat.h"

namespace castlemist::ripper {

/// The stances the app's avatar export plans: unarmed, one-handed, greatsword
/// (the user guide's `--stance u,w,g`).
inline constexpr const char* kAvatarStances = "u,w,g";

struct AvatarExportReport {
    VrchatReport vrchat;          ///< export_vrchat's report (ok, error, glb, fbx, ...)
    std::string animator;         ///< the .animator.json written (UTF-8), or empty
    std::string animator_error;   ///< why there is none (the avatar is still exported)
    size_t animator_clips = 0;    ///< the clips the plan selected
    nlohmann::json animator_stances = nlohmann::json::array();   ///< per stance: states, clips, missing, extras, stand-ins (animator_stance_report)
};

/// export_vrchat(@p manifest, @p dat_path, @p out_dir, @p options, @p vrc) with, when
/// @p stances is not empty ("u,w,g"; commas optional), the race's animator: its clips are
/// selected into the export and its plan is written as <glb stem>.animator.json. A plan that
/// fails (no machine for the race) leaves the animator out with animator_error, and the
/// avatar is exported without it. @p extra_clips: more clips by name prefix. Never throws.
AvatarExportReport export_vrchat_avatar(const character::CharacterManifest& manifest, const std::string& dat_path,
                                        const std::string& out_dir, AssemblyOptions options,
                                        const VrchatOptions& vrc, const std::string& stances,
                                        const std::vector<std::string>& extra_clips = {});

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_VRCHAT_AVATAR_H
