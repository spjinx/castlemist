/// @file
/// @brief WorldView's In-game shading rules (see world_ingame.h).

#include "world_ingame.h"

#include "world_camera.h"

#include "castlemist/world/terrain.h"
#include "castlemist/world/terrain_blend.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <map>
#include <utility>

namespace castlemist::render {

std::vector<GameTerrainVtx> game_terrain_vertices(int n, const std::vector<float>& pos, const std::vector<float>& nrm,
                                                  const float pickerOffset[2], float pickerScale, float groundRepeats,
                                                  float groundRepeats2) {
    std::vector<GameTerrainVtx> v;
    if (n < 2) return v;
    const size_t count = static_cast<size_t>(n) * static_cast<size_t>(n);
    if (pos.size() < count * 3 || nrm.size() < count * 3) return v;
    v.resize(count);
    auto at = [&](int i, int j) { return &pos[(static_cast<size_t>(j) * n + i) * 3]; };
    auto unit = [](const float* a, const float* b, float out[3]) {
        float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (int k = 0; k < 3; ++k) out[k] = l > 1e-12f ? d[k] / l : 0.0f;
    };
    const float inv = 1.0f / static_cast<float>(n - 1);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            GameTerrainVtx& o = v[static_cast<size_t>(j) * n + i];
            const float* p = at(i, j);
            const float* q = &nrm[(static_cast<size_t>(j) * n + i) * 3];
            o.px = p[0]; o.py = p[1]; o.pz = p[2];
            o.nx = q[0]; o.ny = q[1]; o.nz = q[2];
            float t[3], b[3];
            unit(at(std::max(i - 1, 0), j), at(std::min(i + 1, n - 1), j), t);
            unit(at(i, std::max(j - 1, 0)), at(i, std::min(j + 1, n - 1)), b);
            o.tx = t[0]; o.ty = t[1]; o.tz = t[2];
            o.bx = b[0]; o.by = b[1]; o.bz = b[2];
            const float s = static_cast<float>(i) * inv, tt = static_cast<float>(j) * inv;
            o.u0 = pickerOffset[0] + pickerScale * s;
            o.v0 = pickerOffset[1] + pickerScale * tt;
            float g1[2], g2[2];
            castlemist::world::ground_uv(s, tt, groundRepeats, g1);
            castlemist::world::ground_uv(s, tt, groundRepeats2 >= 0 ? groundRepeats2 : groundRepeats, g2);
            o.u1 = g1[0]; o.v1 = g1[1];
            o.u2 = g2[0]; o.v2 = g2[1];
        }
    return v;
}

GameFog game_fog_uniforms(const GameHaze& h) {
    GameFog f;
    for (int k = 0; k < 4; ++k) {
        f.nearMinusFar[k] = h.nearColor[k] - h.farColor[k];
        f.colorFar[k] = h.farColor[k];
        f.colorHeight[k] = h.heightColor[k];
        f.depthCue[k] = h.depthCue;
    }
    auto range = [](const float r[2], float& scale, float& bias) {
        const float span = r[1] - r[0];
        if (!(span > 0) || !std::isfinite(span) || !std::isfinite(r[0])) {
            scale = bias = 0;
            return;
        }
        scale = 1.0f / span;
        bias = -r[0] / span;
    };
    range(h.distRange, f.param0[0], f.param0[1]);
    range(h.heightRange, f.param0[2], f.param0[3]);
    return f;
}

void game_fog_eval(const GameFog& f, float dist, float z, float out[4]) {
    auto sat = [](float x) { return std::clamp(x, 0.0f, 1.0f); };
    float fx = dist * f.param0[0] + f.param0[1];
    float fy = z * f.param0[2] + f.param0[3];
    fx = 1.0f - sat(std::exp2(-fx));
    fy = 1.0f - sat(std::exp2(-fy));
    float cd[4];
    for (int k = 0; k < 4; ++k) cd[k] = f.colorFar[k] + f.nearMinusFar[k] * (1.0f - fx);
    fx = std::min(fx, cd[3]);
    fy = std::min(fy, f.colorHeight[3]);
    fy *= std::min(dist * f.depthCue[0], 1.0f);
    for (int k = 0; k < 3; ++k) out[k] = f.colorHeight[k] * fy * (1.0f - fx) + cd[k] * fx;
    out[3] = fy * (1.0f - fx) + fx;
}

bool game_fog_linear_ramp(const GameFog& f, float& start, float& end) {
    if (!(f.param0[0] > 0) || !std::isfinite(f.param0[0]) || !std::isfinite(f.param0[1])) return false;
    const float span = 1.0f / f.param0[0];
    const float d0 = -f.param0[1] * span;
    start = d0;
    end = d0 + 2.0f * span;
    return true;
}

GameFog game_fog_for_frame(const GameFog* f, bool fogOn) {
    return f && fogOn ? *f : GameFog{};
}

float world_fog_factor(float dist, float start, float end) {
    return std::clamp((dist - start) / std::max(1.0f, end - start), 0.0f, 1.0f);
}

void world_fog_ramp_off(float& start, float& end) {
    // Past any far plane and still exact in float (the shaders subtract them).
    start = 1e30f;
    end = 2e30f;
}

int game_lod(float radiusW, float d2, int lodCount, const float* switchAt) {
    if (lodCount <= 1 || !std::isfinite(d2) || !std::isfinite(radiusW)) return 0;
    const float dist = std::sqrt(std::max(d2, 1e-4f)), sr = radiusW / dist;   // ~ tan(angular radius)
    int lod = (sr > 0.20f) ? 0 : (sr > 0.06f ? 1 : (sr > 0.02f ? 2 : 3));
    if (switchAt && sr > 0.01f) {
        const float edge = dist - radiusW;
        lod = std::min(lod, edge < switchAt[0] ? 0 : (edge < switchAt[1] ? 1 : 2));
    }
    return std::min(lod, lodCount - 1);
}

GameSkinKind game_mesh_skin_kind(bool hasSkin, uint32_t fvf) {
    if (!hasSkin) return GameSkinKind::Static;
    const uint32_t both = kGameFvfWeights | kGameFvfGroup;
    return (fvf & both) == both ? GameSkinKind::Smooth : GameSkinKind::Rigid;
}

namespace {

Mat4 mat_at(const std::vector<float>& pose, size_t b) {
    Mat4 m;
    std::copy(pose.begin() + static_cast<std::ptrdiff_t>(b * 16), pose.begin() + static_cast<std::ptrdiff_t>(b * 16 + 16),
              m.m);
    return m;
}

} // namespace

bool game_bone_palette(const std::vector<float>& pose, const Mat4& world, int maxBones, std::vector<float>& out) {
    out.clear();
    if (pose.empty() || pose.size() % 16 != 0 || maxBones <= 0) return false;
    const size_t n = std::min(pose.size() / 16, static_cast<size_t>(maxBones));
    out.resize(n * 16);
    for (size_t b = 0; b < n; ++b) {
        const Mat4 c = mul(mat_at(pose, b), world);
        float* o = &out[b * 16];
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j) o[i * 4 + j] = c.m[j * 4 + i];   // transposed: the bgfx layout
    }
    return true;
}

void game_skin_point(const std::vector<float>& palette, size_t count, const uint32_t idx[4], const float wt[4],
                     const float p[3], float out[3]) {
    out[0] = out[1] = out[2] = 0;
    const float v[4] = {p[0], p[1], p[2], 1.0f};
    for (int k = 0; k < 4; ++k) {
        if (idx[k] >= count || static_cast<size_t>(idx[k]) * 16 + 16 > palette.size()) continue;
        const float* e = &palette[static_cast<size_t>(idx[k]) * 16];
        for (int r = 0; r < 3; ++r)
            out[r] += wt[k] * (e[r * 4] * v[0] + e[r * 4 + 1] * v[1] + e[r * 4 + 2] * v[2] + e[r * 4 + 3] * v[3]);
    }
}

Mat4 game_rigid_world(const std::vector<float>& pose, int bone, const Mat4& world) {
    if (bone < 0 || static_cast<size_t>(bone) * 16 + 16 > pose.size()) return world;
    return mul(mat_at(pose, static_cast<size_t>(bone)), world);
}

std::vector<std::array<float, 6>> game_water_boxes(const GameWaterMesh& mesh) {
    constexpr float kSquare = 4096, kRoom = 256;   // map units
    std::map<std::pair<int, int>, std::array<float, 6>> squares;
    for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        const GameWaterVtx& at = mesh.verts[mesh.indices[t]];
        auto& box = squares.try_emplace({static_cast<int>(std::floor(at.px / kSquare)), static_cast<int>(std::floor(at.py / kSquare))},
                                        std::array<float, 6>{FLT_MAX, FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX, -FLT_MAX}).first->second;
        for (size_t k = 0; k < 3; ++k) {
            const GameWaterVtx& v = mesh.verts[mesh.indices[t + k]];
            const float p[3] = {v.px, v.py, v.pz};
            for (size_t c = 0; c < 3; ++c) box[c] = std::min(box[c], p[c] - kRoom), box[c + 3] = std::max(box[c + 3], p[c] + kRoom);
        }
    }
    std::vector<std::array<float, 6>> out;
    for (const auto& [at, box] : squares) out.push_back(box);
    return out;
}

bool any_box_in_view(const std::vector<std::array<float, 6>>& boxes, const float planes[6][4]) {
    return std::any_of(boxes.begin(), boxes.end(), [&](const std::array<float, 6>& b) {
        for (int p = 0; p < 6; ++p) {   // its corner farthest along the plane
            const float* n = planes[p];
            if (n[0] * b[n[0] > 0 ? 3 : 0] + n[1] * b[n[1] > 0 ? 4 : 1] + n[2] * b[n[2] > 0 ? 5 : 2] + n[3] < 0) return false;
        }
        return true;
    });
}

uint8_t game_water_depth_alpha(float depth, float depthAttenuation) {
    if (!(depthAttenuation > 0) || !std::isfinite(depthAttenuation)) return 255;
    const float t = depth / depthAttenuation;
    if (!(t > 0)) return 0;   // also NaN
    return static_cast<uint8_t>(std::lround(std::min(t, 1.0f) * 255.0f));
}

GameWaterMesh game_water_mesh(const std::vector<float>& z, int w, int h, const float origin[2], const float step[2],
                              float planeZ, float depthAttenuation, int maxCells, const float* bounds) {
    GameWaterMesh m;
    if (w < 2 || h < 2 || z.size() < static_cast<size_t>(w) * static_cast<size_t>(h) || maxCells < 1 ||
        !std::isfinite(planeZ))
        return m;
    // k fine samples per coarse cell, so ceil((side - 1) / k) <= maxCells.
    const int k = std::max({1, (w - 2) / maxCells + 1, (h - 2) / maxCells + 1});
    const int nx = (w - 2) / k + 1, ny = (h - 2) / k + 1;   // coarse cells per side
    auto fine = [&](int i, int j) { return z[static_cast<size_t>(j) * w + i]; };
    auto col = [&](int ci) { return std::min(ci * k, w - 1); };
    auto row = [&](int cj) { return std::min(cj * k, h - 1); };
    std::vector<int32_t> vid(static_cast<size_t>(nx + 1) * (ny + 1), -1);
    auto vertex = [&](int ci, int cj) -> uint32_t {
        int32_t& id = vid[static_cast<size_t>(cj) * (nx + 1) + ci];
        if (id < 0) {
            const int i = col(ci), j = row(cj);
            GameWaterVtx v{};
            v.px = origin[0] + static_cast<float>(i) * step[0];
            v.py = origin[1] - static_cast<float>(j) * step[1];
            v.pz = planeZ;
            v.nz = -1;
            const float g = fine(i, j);
            v.rgba[0] = v.rgba[1] = v.rgba[2] = 255;
            v.rgba[3] = std::isfinite(g) ? game_water_depth_alpha(g - planeZ, depthAttenuation) : 255;   // no terrain: deep
            id = static_cast<int32_t>(m.verts.size());
            m.verts.push_back(v);
        }
        return static_cast<uint32_t>(id);
    };
    for (int cj = 0; cj < ny; ++cj)
        for (int ci = 0; ci < nx; ++ci) {
            bool wet = false;
            for (int j = row(cj); j <= row(cj + 1) && !wet; ++j)
                for (int i = col(ci); i <= col(ci + 1) && !wet; ++i) {
                    const float g = fine(i, j);
                    wet = !std::isfinite(g) || g > planeZ;
                }
            if (!wet) continue;
            const uint32_t a = vertex(ci, cj), b = vertex(ci + 1, cj), c = vertex(ci, cj + 1), d = vertex(ci + 1, cj + 1);
            m.indices.insert(m.indices.end(), {a, b, c, b, d, c});
            ++m.cells;
        }
    if (bounds && !m.verts.empty()) {
        // The bounds outside the grid's rectangle [gx0, gx1] x [gy0, gy1]:
        // bands north and south of it, then west and east between them.
        const float bx0 = std::min(bounds[0], bounds[2]), bx1 = std::max(bounds[0], bounds[2]);
        const float by0 = std::min(bounds[1], bounds[3]), by1 = std::max(bounds[1], bounds[3]);
        const float gx0 = origin[0], gx1 = origin[0] + static_cast<float>(w - 1) * step[0];
        const float gy1 = origin[1], gy0 = origin[1] - static_cast<float>(h - 1) * step[1];
        auto quad = [&](float x0, float y0, float x1, float y1) {
            if (!(x1 > x0) || !(y1 > y0)) return;
            const uint32_t base = static_cast<uint32_t>(m.verts.size());
            const float xs[4] = {x0, x1, x0, x1}, ys[4] = {y1, y1, y0, y0};   // as a grid cell: rows run to -y
            for (int k = 0; k < 4; ++k) {
                GameWaterVtx v{};
                v.px = xs[k];
                v.py = ys[k];
                v.pz = planeZ;
                v.nz = -1;
                v.rgba[0] = v.rgba[1] = v.rgba[2] = v.rgba[3] = 255;
                m.verts.push_back(v);
            }
            m.indices.insert(m.indices.end(), {base, base + 1, base + 2, base + 1, base + 3, base + 2});
            ++m.cells;
        };
        quad(bx0, std::max(gy1, by0), bx1, by1);                       // past the north edge (+y)
        quad(bx0, by0, bx1, std::min(gy0, by1));                       // past the south edge
        const float y0 = std::max(gy0, by0), y1 = std::min(gy1, by1);
        quad(bx0, y0, std::min(gx0, bx1), y1);                         // west
        quad(std::max(gx1, bx0), y0, bx1, y1);                         // east
    }
    return m;
}

void add_game_water_surfaces(GameWaterMesh& m, const castlemist::world::Water& w, const castlemist::world::Terrain& ground,
                             float depthAttenuation) {
    for (const castlemist::world::WaterSurfaceShape& f : w.surfaceShapes) {
        if (!f.ok()) continue;
        const uint32_t base = static_cast<uint32_t>(m.verts.size());
        for (size_t i = 0; i + 1 < f.points.size(); i += 2) {
            GameWaterVtx v{};
            v.px = f.points[i];
            v.py = f.points[i + 1];
            v.pz = f.z;
            v.nz = -1;
            v.rgba[0] = v.rgba[1] = v.rgba[2] = v.rgba[3] = 255;
            if (f.softEdge) {
                const float g = castlemist::world::terrain_height_at(ground, v.px, v.py);
                if (std::isfinite(g)) v.rgba[3] = game_water_depth_alpha(g - f.z, depthAttenuation);
            }
            m.verts.push_back(v);
        }
        for (uint32_t i : f.indices) m.indices.push_back(base + i);
        m.cells += static_cast<int>(f.indices.size() / 6);
    }
}

void game_water_colour(const uint8_t stored[4], float out[4]) {
    for (int k = 0; k < 3; ++k) out[k] = static_cast<float>(stored[2 - k]) / 255.0f;
    out[3] = static_cast<float>(stored[3]) / 255.0f;
}

GameWaterUniforms game_water_uniforms(const castlemist::model::Extractor::MapEnvWater& w, double seconds,
                                      float tileUnit, bool angleDegrees) {
    GameWaterUniforms u;
    const double inv = tileUnit > 0 ? 1.0 / static_cast<double>(tileUnit) : 0.0;
    auto scroll = [&](float speed, float angle, float tile, float out[2]) {
        const double a = angleDegrees ? static_cast<double>(angle) * 3.14159265358979323846 / 180.0 : angle;
        const double d = static_cast<double>(speed) * kWaterSpeedUnits * static_cast<double>(tile) * inv *
                         (std::isfinite(seconds) ? seconds : 0.0);
        const double x = d * std::cos(a), y = d * std::sin(a);
        out[0] = static_cast<float>(x - std::floor(x));   // the textures wrap: frac keeps the UVs precise
        out[1] = static_cast<float>(y - std::floor(y));
    };
    u.prmv[0] = static_cast<float>(static_cast<double>(w.bumpTile[0]) * inv);
    u.prmv[1] = static_cast<float>(static_cast<double>(w.bumpTile[1]) * inv);
    scroll(w.patternSpeed, w.patternAngle, w.patternTile, &u.prmv[2]);
    scroll(w.bumpSpeed[0], w.bumpAngle[0], w.bumpTile[0], &u.prmd[0]);
    scroll(w.bumpSpeed[1], w.bumpAngle[1], w.bumpTile[1], &u.prmd[2]);
    u.prme[0] = static_cast<float>(static_cast<double>(w.patternTile) * inv);
    u.prmp[0] = w.bumpScale[0];
    u.prmp[1] = w.bumpScale[1];
    u.prmp[2] = w.bumpAmount / 1024.0f;
    u.prmp[3] = w.surfaceFresnel;
    game_water_colour(w.surfaceShallowColor, u.clrs);
    game_water_colour(w.surfaceDeepColor, u.clrd);
    game_water_colour(w.patternColor, u.clrp);
    u.clrs[3] = std::clamp(w.patternEdge, 0.0f, 1.0f);   // one zone preset stores a broken number
    u.clrd[3] = 0.0f;
    for (int k = 0; k < 3; ++k) u.clrp[k] *= 2.0f;
    return u;
}

WorldCamera game_water_mirror(const WorldCamera& c, float planeZ) {
    WorldCamera m = c;
    m.pos[2] = 2.0f * planeZ - c.pos[2];
    m.fwd[2] = -c.fwd[2];
    m.up[0] = -c.up[0];
    m.up[1] = -c.up[1];
    return m;
}

bool game_water_oblique(Mat4& vp, const WorldCamera& mirror, float aspect, float planeZ, float bias) {
    Vec3 f, r, u;
    world_camera_basis(mirror, f, r, u);
    const float farD = std::max(mirror.farDist, 1.0f);
    const float hh = farD * std::tan(mirror.fovY * 0.5f), hw = hh * aspect;
    const float lim = planeZ + bias;   // keep z < lim (up is -Z)
    float s = INFINITY;
    for (int k = 0; k < 4; ++k) {
        const float sx = (k & 1) ? 1.0f : -1.0f, sy = (k & 2) ? 1.0f : -1.0f;
        const float qz = mirror.pos[2] + f.z * farD + r.z * hw * sx + u.z * hh * sy;
        const float above = lim - qz;   // the plane (0, 0, -1, lim) at the corner
        if (above > 0) s = std::min(s, farD / above);   // the corner's clip w is its view depth, farD
    }
    if (!std::isfinite(s)) return false;
    vp.m[2] = 0;
    vp.m[6] = 0;
    vp.m[10] = -s;
    vp.m[14] = s * lim;
    return true;
}

void game_water_screen_dims(int width, int height, float farDist, float out[4]) {
    const float farZ = std::max(farDist, 1.0f);
    out[0] = 1.0f / static_cast<float>(std::max(1, width));
    out[1] = 1.0f / static_cast<float>(std::max(1, height));
    out[2] = world_camera_near(farZ);
    out[3] = farZ;
}

float game_water_linear_depth(float d, float nearZ, float farZ) {
    const float den = farZ - d * (farZ - nearZ);
    return den > 0 ? nearZ / den : 1.0f;
}

} // namespace castlemist::render
