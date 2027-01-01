/// @file
/// @brief A made-up rig that can look at the camera, and one that stands on the ground, for the views' tests
///        (castlemist/render/aim_view.h). Nothing is copied from game data.

#pragma once

#include "castlemist/extract/aim_ik.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2model.hpp"

#include <memory>

/// Hip, spine and head along -Z with eyes that look along -Y, and one setting, "idle".
inline void give_a_head(ModelPreview& m) {
    const auto name = [](const char* n) { return castlemist::model::tokenizeBoneName(n); };
    const struct { const char* name; int parent; float at[3]; } bones[] = {
        {"hip", -1, {0, 0, 0}}, {"spine", 0, {0, 0, -0.2f}}, {"head", 1, {0, 0, -0.5f}}, {"ikeye", 2, {0, -0.1f, -0.6f}}, {"iksight", 2, {0, -0.3f, -0.6f}}};
    m.joints.clear();
    for (const auto& b : bones) {
        ModelJoint j;
        j.name = b.name;
        j.parent = b.parent;
        for (int k = 0; k < 3; ++k) {
            j.pos[k] = b.at[k];
            j.localPos[k] = b.at[k] - (b.parent < 0 ? 0.0f : bones[b.parent].at[k]);
        }
        for (float& q : j.localQuat) q = 0;
        j.localQuat[3] = 1;
        for (int k = 0; k < 9; ++k) j.localScale[k] = k % 4 == 0 ? 1.0f : 0.0f;
        for (int k = 0; k < 16; ++k) j.invWorld[k] = k % 5 == 0 ? 1.0f : 0.0f;
        for (int k = 0; k < 3; ++k) j.invWorld[12 + k] = -b.at[k];
        m.joints.push_back(j);
    }
    auto doc = std::make_shared<castlemist::extract::AimIkDoc>();
    doc->ok = true;
    castlemist::extract::AimConfig off, idle;
    off.name = name("disabled");
    idle.name = name("idle");
    off.eye = idle.eye = name("ikeye");
    off.sight = idle.sight = name("iksight");
    off.end = idle.end = name("head");
    idle.bones = {{name("spine"), 0.6f, 0.4f, 0.1f}, {name("head"), 1.0f, 0.6f, 0.1f}};
    doc->aims = {off, idle};
    m.aimSettings = std::move(doc);
}

/// Pelvis and two legs with the knees ahead, whose feet the game would put on the ground.
inline void give_legs(ModelPreview& m) {
    const struct { const char* name; int parent; float at[3]; } bones[] = {
        {"pelvis", -1, {0, 0, -1.1f}}, {"hipl", 0, {0.3f, 0, -1}}, {"kneel", 1, {0.3f, -0.1f, -0.55f}}, {"anklel", 2, {0.3f, 0, -0.1f}},
        {"hipr", 0, {-0.3f, 0, -1}}, {"kneer", 4, {-0.3f, -0.1f, -0.55f}}, {"ankler", 5, {-0.3f, 0, -0.1f}}};
    m.joints.clear();
    for (const auto& b : bones) {
        ModelJoint j;
        j.name = b.name;
        j.parent = b.parent;
        for (int k = 0; k < 3; ++k) {
            j.pos[k] = b.at[k];
            j.localPos[k] = b.at[k] - (b.parent < 0 ? 0.0f : bones[b.parent].at[k]);
        }
        for (float& q : j.localQuat) q = 0;
        j.localQuat[3] = 1;
        for (int k = 0; k < 9; ++k) j.localScale[k] = k % 4 == 0 ? 1.0f : 0.0f;
        for (int k = 0; k < 16; ++k) j.invWorld[k] = k % 5 == 0 ? 1.0f : 0.0f;
        for (int k = 0; k < 3; ++k) j.invWorld[12 + k] = -b.at[k];
        m.joints.push_back(j);
    }
    m.rigProps.found = m.rigProps.foot_ik = true;
    m.rigProps.hinges[0] = m.rigProps.hinges[1] = castlemist::model::tokenizeBoneName("xminus");
}
