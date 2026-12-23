/// @file
/// @brief The particle sim's frame as sprites (detail/particle_sprites.h).

#include "detail/particle_sprites.h"

#include <algorithm>
#include <cmath>

namespace castlemist::render {

using Vec3 = fx::Vec3;

// GW2 refraction/heat-haze emitters store a flat surface normal (~0,0,1) as their
// "color" and perturb the framebuffer instead of adding light -- invisible in-game.
// Our additive pass would draw them as huge blue/purple streaks, so skip them.
static bool fxIsDistortion(const ParticleEmitterCPU& e) {
    float r = e.colorBegin[0][0], g = e.colorBegin[0][1], b = e.colorBegin[0][2];
    float er = e.colorEnd[0][0], eg = e.colorEnd[0][1];
    bool beginNormal = (b > 0.8f && r < 0.2f && g < 0.2f);       // flat normal (0,0,1)
    bool endNormal   = (er > 0.8f && eg < 0.2f);                 // -> tilted normal (1,0,*)
    return beginNormal && endNormal;
}

SpriteSet build_sprites(const fxsim::Sim* sim, const std::vector<EffectLightCPU>& lights, fx::Vec3 right, fx::Vec3 up,
                        const std::function<float(int)>& gain, const std::vector<bool>& solo, float intensity,
                        float lightCap) {
    SpriteSet out;
    static const std::vector<fxsim::Particle> kNone;
    static const std::vector<fxsim::EmitterIn> kNoEmitters;
    const std::vector<fxsim::Particle>& parts = sim ? sim->frame().particles : kNone;
    const std::vector<fxsim::EmitterIn>& emitters = sim ? sim->input().emitters : kNoEmitters;
    std::vector<PartVtx>& vtx = out.vtx;
    std::vector<SpriteSpan>& spans = out.spans;
    vtx.reserve((parts.size() + lights.size()) * 6);

    // A quad from its two half-axes (already scaled by the sizes).
    auto emitAxes = [&](Vec3 c, Vec3 ax, Vec3 ay, const float col[4], float u0, float v0, float u1, float v1) {
        auto corner = [&](float dx, float dy, float u, float v) -> PartVtx {
            return { c.x + ax.x*dx + ay.x*dy, c.y + ax.y*dx + ay.y*dy, c.z + ax.z*dx + ay.z*dy,
                     u, v, dx, dy, col[0], col[1], col[2], col[3] };
        };
        PartVtx a = corner(-1,-1,u0,v1), b = corner(1,-1,u1,v1), d = corner(1,1,u1,v0), e = corner(-1,1,u0,v0);
        vtx.push_back(a); vtx.push_back(b); vtx.push_back(d);
        vtx.push_back(a); vtx.push_back(d); vtx.push_back(e);
    };
    // Camera-facing, rotated in the view plane (sprite case 1; also the stand-in for 0, 2, 3).
    auto emitQuad = [&](Vec3 c, float sx, float sy, float rot, const float col[4], float u0, float v0, float u1, float v1) {
        const fx::SpriteAxes s = fx::camera_sprite_axes(rot, sx, sy);
        emitAxes(c, {right.x*s.u.x + up.x*s.u.y, right.y*s.u.x + up.y*s.u.y, right.z*s.u.x + up.z*s.u.y},
                    {right.x*s.v.x + up.x*s.v.y, right.y*s.v.x + up.y*s.v.y, right.z*s.v.x + up.z*s.v.y},
                 col, u0, v0, u1, v1);
    };
    // The view axis in model space, from the same basis as right / up (its sign only mirrors
    // an axis billboard across its own axis).
    const fx::Vec3 toEye{right.y*up.z - right.z*up.y, right.z*up.x - right.x*up.z, right.x*up.y - right.y*up.x};

    // Group particles by material so we can bind each cloud material's texture in
    // one draw. We build all verts, tracking per-material spans.
    // sort particle indices by their cloud's material
    auto materialOf = [&](const fxsim::Particle& p) {
        const int cloud = emitters[p.emitter].cloud;
        const auto& clouds = sim->input().clouds;
        return cloud >= 0 && static_cast<size_t>(cloud) < clouds.size()
                   ? static_cast<int>(clouds[static_cast<size_t>(cloud)].materialIndex) : -1;
    };
    std::vector<int> mats(parts.size());
    for (size_t i = 0; i < parts.size(); ++i) mats[i] = materialOf(parts[i]);
    std::vector<int> order;
    order.reserve(parts.size());
    for (size_t i = 0; i < parts.size(); ++i)
        if (!fxIsDistortion(emitters[parts[i].emitter].e) && !(gain(mats[i]) < 0.0f) &&
            (solo.size() != emitters.size() || solo[parts[i].emitter]))
            order.push_back(static_cast<int>(i));
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return mats[a] < mats[b]; });

    int curMat = -2; uint32_t spanStart = 0;
    for (int oi : order) {
        const fxsim::Particle& p = parts[static_cast<size_t>(oi)];
        if (mats[oi] != curMat) {
            if (curMat != -2) spans.push_back({curMat, spanStart, (uint32_t)vtx.size() - spanStart});
            curMat = mats[oi]; spanStart = (uint32_t)vtx.size();
        }
        // The sim's colour (begin -> end, opacity curve or preset), size, rotation and flipbook
        // cell; uv is (u0, v0, u1, v1) as the emitter's texCoordRect is stored.
        float col[4] = {p.colour[0], p.colour[1], p.colour[2], std::clamp(p.colour[3], 0.0f, 1.0f) * intensity};
        for (int k = 0; k < 3; ++k) col[k] *= gain(curMat);
        // Sprite alignment by the client's case (fx::plane_alignment_case): 5 along the motion,
        // 4 along the on-screen motion, 0 / 2 / 3 planes facing a direction, 1 camera-facing.
        const Vec3 c{p.pos.x, p.pos.y, p.pos.z};
        switch (fx::plane_alignment_case(emitters[p.emitter].e.alignmentType)) {
            case 5: {
                const fx::Axes3 a = fx::axis_sprite_axes(p.vel, toEye, p.size[0], p.size[1]);
                emitAxes(c, {a.u.x, a.u.y, a.u.z}, {a.v.x, a.v.y, a.v.z}, col, p.uv[0], p.uv[1], p.uv[2], p.uv[3]);
                break;
            }
            case 4: {
                const fx::Vec2 sv{p.vel.x*right.x + p.vel.y*right.y + p.vel.z*right.z, p.vel.x*up.x + p.vel.y*up.y + p.vel.z*up.z};
                const fx::SpriteAxes s = fx::screen_velocity_axes(sv, p.size[0], p.size[1]);
                emitAxes(c, {right.x*s.u.x + up.x*s.u.y, right.y*s.u.x + up.y*s.u.y, right.z*s.u.x + up.z*s.u.y},
                            {right.x*s.v.x + up.x*s.v.y, right.y*s.v.x + up.y*s.v.y, right.z*s.v.x + up.z*s.v.y},
                         col, p.uv[0], p.uv[1], p.uv[2], p.uv[3]);
                break;
            }
            case 0: case 2: case 3: {
                // a plane facing alignmentDir (0; model space here, the client uses the cloud's
                // matrix), the motion (2) or against it (3)
                const ParticleEmitterCPU& em = emitters[p.emitter].e;
                const int k = fx::plane_alignment_case(em.alignmentType);
                const fx::Vec3 n = k == 0 ? fx::Vec3{em.alignmentDir[0], em.alignmentDir[1], em.alignmentDir[2]}
                                 : k == 2 ? p.vel : fx::Vec3{-p.vel.x, -p.vel.y, -p.vel.z};
                const fx::Axes3 a = fx::facing_axes(n, p.rotation, p.size[0], p.size[1]);
                emitAxes(c, {a.u.x, a.u.y, a.u.z}, {a.v.x, a.v.y, a.v.z}, col, p.uv[0], p.uv[1], p.uv[2], p.uv[3]);
                break;
            }
            default:
                emitQuad(c, p.size[0], p.size[1], p.rotation, col, p.uv[0], p.uv[1], p.uv[2], p.uv[3]);
        }
    }
    if (curMat != -2) spans.push_back({curMat, spanStart, (uint32_t)vtx.size() - spanStart});

    // Effect lights: a soft additive glow disc at the bone position.
    if (!lights.empty()) {
        uint32_t ls = (uint32_t)vtx.size();
        for (const auto& L : lights) {
            // A light with no strength or no colour lights nothing: no disc.
            if (!(L.intensity > 0.0f) || !(std::max(L.color[0], std::max(L.color[1], L.color[2])) > 0.0f)) continue;
            // A preview choice, not the game's: the game lights the surfaces around the model and
            // draws no disc at all. Half the falloff distance, and no wider than lightCap (a
            // quarter of the model's size), so a light made to reach a whole room does not
            // fill the view (3769964: one cyan disc over everything).
            float rad = std::max(0.02f, L.farDistance * 0.5f);
            if (lightCap > 0.0f) rad = std::min(rad, std::max(0.02f, lightCap));
            float inten = std::clamp(L.intensity, 0.05f, 4.0f);
            float col[4] = {L.color[0]*inten, L.color[1]*inten, L.color[2]*inten, 1.0f};
            emitQuad({L.pos[0], L.pos[1], L.pos[2]}, rad, rad, 0, col, 0, 0, 1, 1);
        }
        if (vtx.size() > ls) spans.push_back({-1, ls, (uint32_t)vtx.size() - ls});
    }
    return out;
}

} // namespace castlemist::render
