/// @file
/// @brief A made-up body with arms, legs and a few fingers, for the tests of a model bent by hand
///        (castlemist/render/pose_view.h). Nothing is copied from game data.

#pragma once

#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/extract/model_types.h"

/// It stands along -Z, 70 tall, and looks along -Y; its left is +X. One box hangs on each joint.
/// Two clips: "still" keeps the rest pose, "leans" turns Spine01 by 90 degrees about X at once.
inline std::shared_ptr<ModelPreview> bendable_model(float size = 1.0f) {
    auto m = std::make_shared<ModelPreview>();
    const auto add = [&](const std::string& name, const std::string& parent, float x, float y, float z) {
        ModelJoint j;
        j.name = name;
        j.parent = -1;
        for (size_t i = 0; i < m->joints.size(); ++i)
            if (m->joints[i].name == parent) j.parent = static_cast<int>(i);
        const float at[3] = {x * size, y * size, z * size};
        for (int k = 0; k < 3; ++k) {
            j.pos[k] = at[k];
            j.localPos[k] = at[k] - (j.parent < 0 ? 0.0f : m->joints[static_cast<size_t>(j.parent)].pos[k]);
        }
        for (float& q : j.localQuat) q = 0;
        j.localQuat[3] = 1;
        for (int k = 0; k < 9; ++k) j.localScale[k] = k % 4 == 0 ? 1.0f : 0.0f;
        for (int k = 0; k < 16; ++k) j.invWorld[k] = k % 5 == 0 ? 1.0f : 0.0f;
        for (int k = 0; k < 3; ++k) j.invWorld[12 + k] = -at[k];
        m->joints.push_back(j);
    };
    add("COG", "", 0, 0, -44);
    add("Spine01", "COG", 0, 0, -48);
    add("Neck01", "Spine01", 0, 0, -62);
    add("Head", "Neck01", 0, 0, -66);
    for (const auto& [side, s] : {std::pair{std::string("L"), 1.0f}, {std::string("R"), -1.0f}}) {
        add("Clavicle" + side, "Spine01", 2 * s, 0, -60);
        add("Shoulder" + side, "Clavicle" + side, 7 * s, 0, -60);
        add("Elbow" + side, "Shoulder" + side, 12 * s, 1, -50);
        add("Wrist" + side, "Elbow" + side, 16 * s, 0, -41);
        add("Index" + side + "01", "Wrist" + side, 17 * s, -2, -38);
        add("Index" + side + "02", "Index" + side + "01", 17.5f * s, -2, -36);
        add("Hip" + side, "COG", 4 * s, 0, -42);
        add("Knee" + side, "Hip" + side, 5 * s, -1, -23);
        add("Ankle" + side, "Knee" + side, 5 * s, 1, -4);
    }

    ModelMeshCPU mesh;
    mesh.hasSkin = true;
    for (size_t b = 0; b < m->joints.size(); ++b) {
        const float* p = m->joints[b].pos;
        const auto first = static_cast<uint32_t>(mesh.vertices.size());
        for (int c = 0; c < 8; ++c) {
            GVertex v{};
            const float d = 1.5f * size;
            v.px = p[0] + (c & 1 ? d : -d), v.py = p[1] + (c & 2 ? d : -d), v.pz = p[2] + (c & 4 ? d : -d);
            v.nz = -1;
            v.bidx[0] = static_cast<uint32_t>(b);
            v.bwt[0] = 1;
            mesh.vertices.push_back(v);
        }
        for (const uint32_t i : {0u, 2u, 1u, 1u, 2u, 3u, 4u, 5u, 6u, 5u, 7u, 6u, 0u, 1u, 4u, 1u, 5u, 4u, 2u, 6u, 3u, 3u, 6u, 7u, 0u, 4u, 2u, 2u, 4u, 6u, 1u, 3u, 5u, 3u, 7u, 5u})
            mesh.indices.push_back(first + i);
    }
    mesh.vertexCount = static_cast<uint32_t>(mesh.vertices.size());
    m->meshes.push_back(std::move(mesh));
    m->center[0] = m->center[1] = 0;
    m->center[2] = -35 * size;
    m->radius = 40 * size;

    for (const char* name : {"still", "leans"}) {
        castlemist::granny::Anim a;
        a.name = name;
        a.valid = true;
        a.duration = 2.0f;
        if (std::strcmp(name, "leans") == 0) {
            castlemist::granny::Track t;
            t.name = "Spine01";
            t.ori.fmt = castlemist::granny::F_D4Constant32f;
            t.ori.dim = 4;
            t.ori.knots = {0.0f};
            t.ori.controls = {0.70710678f, 0, 0, 0.70710678f};
            a.tracks.push_back(t);
        }
        m->animClips.push_back(std::move(a));
    }
    return m;
}
