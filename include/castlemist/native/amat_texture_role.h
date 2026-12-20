#pragma once

#include <cstdint>
#include <string>

namespace castlemist::model {

/// AMAT sampler `textureIndex` values at or above this are engine-global texture
/// roles, not indices into the material's own texture list.
constexpr uint32_t kAmatGlobalRoleBase = 33;
/// The binding that names no texture at all (the engine fills it).
constexpr uint32_t kAmatNoTexture = 0xFFFFFFFFu;

enum class AmatGlobalRole { None, EnvCube, LightBuffer, SceneDepth, Shadow, Other };

/// The role of a sampler's `textureIndex`: None below kAmatGlobalRoleBase (a material
/// texture) and for kAmatNoTexture; Other for a global id with no known meaning.
inline AmatGlobalRole amatGlobalRole(uint32_t textureIndex) {
    if (textureIndex < kAmatGlobalRoleBase || textureIndex == kAmatNoTexture) return AmatGlobalRole::None;
    switch (textureIndex) {
        case 33: return AmatGlobalRole::EnvCube;
        case 34: return AmatGlobalRole::LightBuffer;
        case 35: return AmatGlobalRole::SceneDepth;
        case 37: return AmatGlobalRole::Shadow;
        default: return AmatGlobalRole::Other;
    }
}

/// Short code name used in recipes and dumps: "envCube", "lightBuffer",
/// "sceneDepth", "shadow", or "global<N>" for an unknown id.
inline std::string amatGlobalRoleName(uint32_t textureIndex) {
    switch (amatGlobalRole(textureIndex)) {
        case AmatGlobalRole::EnvCube: return "envCube";
        case AmatGlobalRole::LightBuffer: return "lightBuffer";
        case AmatGlobalRole::SceneDepth: return "sceneDepth";
        case AmatGlobalRole::Shadow: return "shadow";
        default: return "global" + std::to_string(textureIndex);
    }
}

/// Plain words for the UI: "environment cubemap", "light buffer", "scene depth",
/// "shadow map", or "engine global <N>" for an unknown id.
inline std::string amatGlobalRoleLabel(uint32_t textureIndex) {
    switch (amatGlobalRole(textureIndex)) {
        case AmatGlobalRole::EnvCube: return "environment cubemap";
        case AmatGlobalRole::LightBuffer: return "light buffer";
        case AmatGlobalRole::SceneDepth: return "scene depth";
        case AmatGlobalRole::Shadow: return "shadow map";
        default: return "engine global " + std::to_string(textureIndex);
    }
}

} // namespace castlemist::model
