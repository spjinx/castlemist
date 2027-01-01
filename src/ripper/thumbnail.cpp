#include "castlemist/ripper/thumbnail.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <string>
#include <vector>

#include "castlemist/extract/portrait_camera.h"
#include "castlemist/ripper/riders.h"

namespace castlemist::ripper {
namespace {

float dot(const std::array<float, 3>& a, float x, float y, float z) { return a[0] * x + a[1] * y + a[2] * z; }

float wrap01(float t) { return t - std::floor(t); }

std::array<float, 3> normalized(std::array<float, 3> v) {
    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-12f)
        for (float& c : v) c /= l;
    return v;
}

std::array<float, 3> cross(const std::array<float, 3>& a, const std::array<float, 3>& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

} // namespace

ThumbnailView view_along(std::array<float, 3> forward, std::array<float, 3> world_up) {
    ThumbnailView v;
    v.forward = normalized(forward);
    const float d = world_up[0] * v.forward[0] + world_up[1] * v.forward[1] + world_up[2] * v.forward[2];
    v.up = normalized({world_up[0] - d * v.forward[0], world_up[1] - d * v.forward[1], world_up[2] - d * v.forward[2]});
    v.right = cross(v.up, v.forward);
    return v;
}

ThumbnailView front_view() { return view_along({0, 1, 0}); }

ThumbnailView side_view() { return view_along({-1, 0, 0}); }

ThumbnailView three_quarter_top_view() {
    const float yaw = 0.785398f, pitch = 0.610865f;  // 45 degrees around, 35 down
    return view_along({std::cos(pitch) * std::sin(yaw), std::cos(pitch) * std::cos(yaw), std::sin(pitch)});
}

namespace {

/// A box on the image plane, in model units.
struct Frame {
    float x0 = std::numeric_limits<float>::max(), x1 = -x0, y0 = x0, y1 = -x0;
    void add(float x, float y) {
        x0 = std::min(x0, x); x1 = std::max(x1, x);
        y0 = std::min(y0, y); y1 = std::max(y1, y);
    }
    void add(const Frame& f) {
        if (f.empty()) return;
        add(f.x0, f.y0);
        add(f.x1, f.y1);
    }
    bool empty() const { return x1 < x0; }
    float span() const { return empty() ? 0 : std::max(x1 - x0, y1 - y0); }
    /// How far @p f lies outside this box, along the worse axis; 0 when it touches it.
    float gap(const Frame& f) const { return std::max({0.0f, f.x0 - x1, x0 - f.x1, f.y0 - y1, y0 - f.y1}); }
};

/// The projected bounding box of every vertex.
Frame frame_of_vertices(const ModelPreview& model, const ThumbnailView& view) {
    Frame f;
    for (const ModelMeshCPU& m : model.meshes)
        for (const GVertex& v : m.vertices)
            f.add(dot(view.right, v.px, v.py, v.pz), dot(view.up, v.px, v.py, v.pz));
    return f;
}

/// ThumbnailView::frame_drawn: the triangles' box without far-away strays. Two things
/// count as stray, both only when they are at most 1% of the model and farther from the
/// rest than twice its size: a single vertex on its own (a spike), and a separate piece.
/// A long thin part that hangs on the model (a staff's shaft) is neither.
Frame frame_of_triangles(const ModelPreview& model, const ThumbnailView& view) {
    struct Point {
        float x, y;
        uint32_t parent;
        bool spike = false;
    };
    std::vector<Point> points;                        // one per distinct position in use
    std::vector<std::array<uint32_t, 3>> triangles;
    std::map<std::array<float, 3>, uint32_t> ids;
    for (const ModelMeshCPU& m : model.meshes) {
        std::vector<uint32_t> of(m.vertices.size(), UINT32_MAX);
        for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
            std::array<uint32_t, 3> t{};
            bool ok = true;
            for (size_t k = 0; k < 3 && ok; ++k) {
                const uint32_t idx = m.indices[i + k];
                ok = idx < m.vertices.size();
                if (!ok) break;
                if (of[idx] == UINT32_MAX) {
                    const GVertex& v = m.vertices[idx];
                    ok = std::isfinite(v.px) && std::isfinite(v.py) && std::isfinite(v.pz);
                    if (!ok) break;
                    const auto next = static_cast<uint32_t>(points.size());
                    const auto [it, fresh] = ids.try_emplace({v.px, v.py, v.pz}, next);
                    if (fresh)
                        points.push_back({dot(view.right, v.px, v.py, v.pz), dot(view.up, v.px, v.py, v.pz), next});
                    of[idx] = it->second;
                }
                t[k] = of[idx];
            }
            if (ok && t[0] != t[1] && t[1] != t[2] && t[0] != t[2]) triangles.push_back(t);
        }
    }
    if (triangles.empty()) return {};

    // The bulk: where 96% of the positions are, along each axis.
    Frame bulk;
    {
        std::vector<float> xs, ys;
        for (const Point& p : points) { xs.push_back(p.x); ys.push_back(p.y); }
        std::sort(xs.begin(), xs.end());
        std::sort(ys.begin(), ys.end());
        const size_t cut = points.size() / 50;
        bulk.add(xs[cut], ys[cut]);
        bulk.add(xs[xs.size() - 1 - cut], ys[ys.size() - 1 - cut]);
    }
    // Spikes: far from the bulk, and from every other position.
    std::vector<uint32_t> far;
    for (uint32_t i = 0; i < points.size(); ++i) {
        Frame p;
        p.add(points[i].x, points[i].y);
        if (bulk.gap(p) > 2 * bulk.span()) far.push_back(i);
    }
    if (far.size() * 20 <= points.size()) {
        std::vector<uint32_t> alone;
        for (const uint32_t i : far) {
            const bool company = std::any_of(points.begin(), points.end(), [&](const Point& p) {
                return &p != &points[i] && std::max(std::fabs(points[i].x - p.x), std::fabs(points[i].y - p.y)) < bulk.span();
            });
            if (!company) alone.push_back(i);
        }
        if (alone.size() * 100 <= points.size())
            for (const uint32_t i : alone) points[i].spike = true;
    }
    // The separate pieces, by shared positions.
    auto root = [&](uint32_t i) {
        while (points[i].parent != i) i = points[i].parent = points[points[i].parent].parent;
        return i;
    };
    for (const auto& t : triangles)
        for (const uint32_t other : {t[1], t[2]})
            if (!points[t[0]].spike && !points[other].spike) points[root(other)].parent = root(t[0]);
    struct Piece {
        Frame box;
        size_t triangles = 0;
    };
    std::map<uint32_t, Piece> pieces;
    for (const auto& t : triangles) {
        // The piece of the triangle's first vertex that is no spike.
        const auto anchor = std::find_if(t.begin(), t.end(), [&](uint32_t i) { return !points[i].spike; });
        if (anchor == t.end()) continue;
        Piece& piece = pieces[root(*anchor)];
        ++piece.triangles;
        for (const uint32_t i : t)
            if (!points[i].spike) piece.box.add(points[i].x, points[i].y);
    }
    Frame out;
    std::vector<Frame> small;
    for (const auto& [id, piece] : pieces) {
        if (piece.triangles * 100 > triangles.size()) out.add(piece.box);
        else small.push_back(piece.box);
    }
    if (out.empty()) out = bulk;   // all small pieces: grow from where most of them are
    // A small piece near what is framed so far belongs to it, and may bring the next one near.
    for (bool grew = true; grew;) {
        grew = false;
        for (size_t i = 0; i < small.size();) {
            if (out.gap(small[i]) > 2 * out.span()) { ++i; continue; }
            out.add(small[i]);
            small[i] = small.back();
            small.pop_back();
            grew = true;
        }
    }
    return out;
}

using Moved = std::vector<std::vector<GVertex>>;   // each mesh's vertices in a pose

/// @p moved: in place of the meshes' own.
ImageRgba render_framed(const ModelPreview& model, int size, const ThumbnailView& view, const Frame& frame,
                        const Moved* moved = nullptr) {
    ImageRgba img{size, size, std::vector<uint8_t>(static_cast<size_t>(size) * size * 4)};
    for (size_t i = 0; i < img.px.size(); i += 4)
        for (int c = 0; c < 4; ++c) img.px[i + c] = view.background[static_cast<size_t>(c)];

    float x0 = frame.x0, x1 = frame.x1, y0 = frame.y0, y1 = frame.y1;
    const bool lens = view.half_tan > 0;
    if (!lens && (x1 <= x0 || y1 <= y0)) return img;
    const float span = std::max(x1 - x0, y1 - y0);
    const float scale = size * (1 - 2 * view.margin) / span;
    const float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
    auto to_px = [&](float x, float y) {
        return std::array<float, 2>{size / 2.0f + (x - cx) * scale, size / 2.0f - (y - cy) * scale};
    };

    std::vector<float> depth(static_cast<size_t>(size) * size, std::numeric_limits<float>::max());
    // Light from the camera, a little above and to the left.
    std::array<float, 3> light{};
    for (int k = 0; k < 3; ++k) light[k] = -view.forward[k] * 0.8f + view.up[k] * 0.45f - view.right[k] * 0.3f;
    const float ll = std::sqrt(light[0] * light[0] + light[1] * light[1] + light[2] * light[2]);
    for (float& c : light) c /= ll;

    for (size_t mesh = 0; mesh < model.meshes.size(); ++mesh) {
        const ModelMeshCPU& m = model.meshes[mesh];
        const std::vector<GVertex>& vertices = moved ? (*moved)[mesh] : m.vertices;
        const ModelTextureCPU* tex = nullptr;
        std::array<float, 4> plain{200, 200, 200, 255};   // a mesh without a texture
        bool holes = view.alpha_test;
        if (m.materialIndex < model.materials.size()) {
            const ModelMaterialCPU& material = model.materials[m.materialIndex];
            holes = holes && !material.neverCut;
            for (size_t c = 0; c < 3; ++c) plain[c] *= std::clamp(material.tint[c], 0.0f, 1.0f);
            const int t = material.diffuseTex;
            if (t >= 0 && static_cast<size_t>(t) < model.textures.size() && model.textures[static_cast<size_t>(t)].width > 0)
                tex = &model.textures[static_cast<size_t>(t)];
        }
        for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
            const GVertex* v[3];
            bool ok = true;
            for (int k = 0; k < 3; ++k) {
                const uint32_t idx = m.indices[i + static_cast<size_t>(k)];
                if (idx >= vertices.size()) { ok = false; break; }
                v[k] = &vertices[idx];
            }
            if (!ok) continue;
            std::array<float, 2> p[3];
            float z[3];
            for (int k = 0; k < 3; ++k) {
                if (lens) {
                    const float x = v[k]->px - view.eye[0], y = v[k]->py - view.eye[1], away = v[k]->pz - view.eye[2];
                    z[k] = dot(view.forward, x, y, away);
                    if (!(z[k] >= castlemist::extract::kPortraitNear)) { ok = false; break; }
                    const float to = 0.5f * size / (view.half_tan * z[k]);
                    p[k] = {0.5f * size + dot(view.right, x, y, away) * to, 0.5f * size - dot(view.up, x, y, away) * to};
                    continue;
                }
                p[k] = to_px(dot(view.right, v[k]->px, v[k]->py, v[k]->pz), dot(view.up, v[k]->px, v[k]->py, v[k]->pz));
                z[k] = dot(view.forward, v[k]->px, v[k]->py, v[k]->pz);
            }
            if (!ok) continue;
            const float area = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (p[1][1] - p[0][1]);
            if (std::fabs(area) < 1e-6f) continue;
            const int bx0 = std::max(0, static_cast<int>(std::floor(std::min({p[0][0], p[1][0], p[2][0]}))));
            const int bx1 = std::min(size - 1, static_cast<int>(std::ceil(std::max({p[0][0], p[1][0], p[2][0]}))));
            const int by0 = std::max(0, static_cast<int>(std::floor(std::min({p[0][1], p[1][1], p[2][1]}))));
            const int by1 = std::min(size - 1, static_cast<int>(std::ceil(std::max({p[0][1], p[1][1], p[2][1]}))));
            for (int y = by0; y <= by1; ++y)
                for (int x = bx0; x <= bx1; ++x) {
                    const float px = x + 0.5f, py = y + 0.5f;
                    float w0 = ((p[1][0] - px) * (p[2][1] - py) - (p[2][0] - px) * (p[1][1] - py)) / area;
                    float w1 = ((p[2][0] - px) * (p[0][1] - py) - (p[0][0] - px) * (p[2][1] - py)) / area;
                    float w2 = 1 - w0 - w1;
                    if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                    float zz = w0 * z[0] + w1 * z[1] + w2 * z[2];
                    if (lens) {   // even steps across the picture are not even across the triangle
                        zz = 1 / (w0 / z[0] + w1 / z[1] + w2 / z[2]);
                        w0 *= zz / z[0];
                        w1 *= zz / z[1];
                        w2 *= zz / z[2];
                    }
                    float& zb = depth[static_cast<size_t>(y) * size + x];
                    if (zz > zb) continue;   // of two in one place the later, as in the 3D views
                    std::array<float, 4> col = plain;
                    if (tex) {
                        const float u = wrap01(w0 * v[0]->u + w1 * v[1]->u + w2 * v[2]->u);
                        const float vv = wrap01(w0 * v[0]->v + w1 * v[1]->v + w2 * v[2]->v);
                        const int tx = std::min(tex->width - 1, static_cast<int>(u * tex->width));
                        const int ty = std::min(tex->height - 1, static_cast<int>(vv * tex->height));
                        const uint8_t* t = tex->rgba.data() + (static_cast<size_t>(ty) * tex->width + tx) * 4;
                        if (holes && t[3] < 64) continue;  // the export's alpha cut-out
                        col = {float(t[0]), float(t[1]), float(t[2]), 255};
                    }
                    // Normal (two-sided), lambert + ambient.
                    float nx = w0 * v[0]->nx + w1 * v[1]->nx + w2 * v[2]->nx;
                    float ny = w0 * v[0]->ny + w1 * v[1]->ny + w2 * v[2]->ny;
                    float nz = w0 * v[0]->nz + w1 * v[1]->nz + w2 * v[2]->nz;
                    const float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
                    float shade = 0.75f;
                    if (nl > 1e-6f) {
                        nx /= nl; ny /= nl; nz /= nl;
                        shade = 0.35f + 0.75f * std::fabs(light[0] * nx + light[1] * ny + light[2] * nz);
                    }
                    zb = zz;
                    uint8_t* d = img.px.data() + (static_cast<size_t>(y) * size + x) * 4;
                    for (int c = 0; c < 3; ++c) d[c] = static_cast<uint8_t>(std::clamp(col[static_cast<size_t>(c)] * shade, 0.0f, 255.0f));
                    d[3] = 255;
                }
        }
    }
    return img;
}

/// The model's vertices at the start of @p clip.
Moved posed(const ModelPreview& model, const std::vector<castlemist::granny::PoseXform>& pose) {
    Moved out;
    out.reserve(model.meshes.size());
    for (const ModelMeshCPU& mesh : model.meshes) {
        out.push_back(mesh.vertices);
        if (!mesh.hasSkin) continue;
        for (GVertex& v : out.back()) {
            const float at[3] = {v.px, v.py, v.pz}, n[3] = {v.nx, v.ny, v.nz};
            float p[3] = {0, 0, 0}, normal[3] = {0, 0, 0}, total = 0;
            for (int k = 0; k < 4; ++k) {
                if (!(v.bwt[k] > 0) || v.bidx[k] >= pose.size()) continue;
                const float* inv = model.joints[v.bidx[k]].invWorld;
                const castlemist::granny::PoseXform& to = pose[v.bidx[k]];
                float a[3], b[3];
                for (int c = 0; c < 3; ++c) {
                    a[c] = at[0] * inv[c] + at[1] * inv[4 + c] + at[2] * inv[8 + c] + inv[12 + c];
                    b[c] = n[0] * inv[c] + n[1] * inv[4 + c] + n[2] * inv[8 + c];
                }
                for (int c = 0; c < 3; ++c) {
                    p[c] += v.bwt[k] * (to.lin[c * 3] * a[0] + to.lin[c * 3 + 1] * a[1] + to.lin[c * 3 + 2] * a[2] + to.pos[c]);
                    normal[c] += v.bwt[k] * (to.lin[c * 3] * b[0] + to.lin[c * 3 + 1] * b[1] + to.lin[c * 3 + 2] * b[2]);
                }
                total += v.bwt[k];
            }
            if (!(total > 0)) continue;
            v.px = p[0] / total; v.py = p[1] / total; v.pz = p[2] / total;
            v.nx = normal[0]; v.ny = normal[1]; v.nz = normal[2];
        }
    }
    return out;
}

/// Every 2 x 2 pixels to one.
ImageRgba half(const ImageRgba& big) {
    ImageRgba out{big.w / 2, big.h / 2, std::vector<uint8_t>(static_cast<size_t>(big.w / 2) * (big.h / 2) * 4)};
    for (int y = 0; y < out.h; ++y)
        for (int x = 0; x < out.w; ++x)
            for (size_t c = 0; c < 4; ++c) {
                const auto at = [&](int dx, int dy) {
                    return int(big.px[(static_cast<size_t>(2 * y + dy) * big.w + 2 * x + dx) * 4 + c]);
                };
                out.px[(static_cast<size_t>(y) * out.w + x) * 4 + c] =
                    static_cast<uint8_t>((at(0, 0) + at(1, 0) + at(0, 1) + at(1, 1) + 2) / 4);
            }
    return out;
}

} // namespace

ImageRgba render_portrait(const ModelPreview& model, int size, int index, ThumbnailView view) {
    namespace ex = castlemist::extract;
    const ex::PortraitBones bones = ex::portrait_bones(model);
    if (bones.spots.empty() || size <= 0) return {};
    const auto pose = ex::pose_of(model, ex::portrait_clip(model, false));
    const auto camera = ex::portrait_camera(bones, std::min(index, bones.count() - 1), pose, 0, model.center);
    if (!camera) return {};
    std::copy_n(camera->right, 3, view.right.begin());
    std::copy_n(camera->up, 3, view.up.begin());
    std::copy_n(camera->look, 3, view.forward.begin());
    std::copy_n(camera->eye, 3, view.eye.begin());
    view.half_tan = ex::portrait_half_tan();
    const Moved moved = posed(model, pose);
    return half(render_framed(model, 2 * size, view, {}, &moved));
}

ImageRgba render_list_picture(const ModelPreview& model, int size, ListHead head) {
    ThumbnailView view = three_quarter_top_view();
    view.frame_drawn = true;
    const auto seat = [&] {
        std::vector<std::string> bones;
        for (const ModelJoint& j : model.joints) bones.push_back(j.name);
        return may_have_seat(bones);
    };
    if (size > 0 && (head == ListHead::All || (head == ListHead::NotMounts && !seat()))) {
        ImageRgba img = render_portrait(model, size, 0, view);
        size_t drawn = 0, all = 0;   // in the middle half, where the head is
        for (int y = img.h / 4; y < img.h - img.h / 4; ++y)
            for (int x = img.w / 4; x < img.w - img.w / 4; ++x, ++all)
                drawn += !std::equal(view.background.begin(), view.background.end(), img.px.begin() + (static_cast<ptrdiff_t>(y) * img.w + x) * 4);
        if (drawn * 3 > all) return img;
    }
    return render_thumbnail(model, size, view);
}

ImageRgba render_thumbnail(const ModelPreview& model, int size, const ThumbnailView& view) {
    if (!view.frame_drawn) return render_framed(model, size, view, frame_of_vertices(model, view));
    const Frame frame = frame_of_triangles(model, view);
    // Cut-out texels draw nothing: close in on the pixels that did get drawn.
    ThumbnailView clear = view;
    clear.background = {0, 0, 0, 0};
    const ImageRgba first = render_framed(model, size, clear, frame);
    int px0 = size, px1 = -1, py0 = size, py1 = -1;
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x)
            if (first.px[(static_cast<size_t>(y) * size + x) * 4 + 3]) {
                px0 = std::min(px0, x); px1 = std::max(px1, x);
                py0 = std::min(py0, y); py1 = std::max(py1, y);
            }
    if (px1 < 0) return render_framed(model, size, view, frame);
    const float per_px = frame.span() / (size * (1 - 2 * view.margin));
    const float cx = (frame.x0 + frame.x1) / 2, cy = (frame.y0 + frame.y1) / 2, half = size / 2.0f;
    Frame drawn;
    drawn.add(cx + (px0 - half) * per_px, cy - (py0 - half) * per_px);
    drawn.add(cx + (px1 + 1 - half) * per_px, cy - (py1 + 1 - half) * per_px);
    // A spike left out of the frame may still cross the margin.
    drawn.x0 = std::max(drawn.x0, frame.x0); drawn.x1 = std::min(drawn.x1, frame.x1);
    drawn.y0 = std::max(drawn.y0, frame.y0); drawn.y1 = std::min(drawn.y1, frame.y1);
    return render_framed(model, size, view, drawn);
}

ImageRgba missing_thumbnail(int size, const ThumbnailView& view) {
    ImageRgba img{size, size, std::vector<uint8_t>(static_cast<size_t>(size) * size * 4)};
    for (size_t i = 0; i < img.px.size(); i += 4)
        for (int c = 0; c < 4; ++c) img.px[i + c] = view.background[static_cast<size_t>(c)];
    const int m = static_cast<int>(size * 0.3f);
    for (int t = m; t < size - m; ++t)
        for (int w = -1; w <= 1; ++w)
            for (const int x : {t + w, size - 1 - t + w}) {
                if (x < 0 || x >= size) continue;
                uint8_t* d = img.px.data() + (static_cast<size_t>(t) * size + x) * 4;
                for (int c = 0; c < 3; ++c) d[c] = static_cast<uint8_t>(view.background[static_cast<size_t>(c)] * 0.6f);
            }
    return img;
}

bool is_missing_thumbnail(const ImageRgba& tile) {
    return tile.w > 0 && tile.w == tile.h && tile.px == missing_thumbnail(tile.w).px;
}

int glow_into_diffuse(ModelPreview& model) {
    int changed = 0;
    // One lit copy per (diffuse, emissive) pair: several materials can share them.
    std::vector<std::array<int, 3>> made;  // diffuse, emissive, lit
    for (ModelMaterialCPU& mat : model.materials) {
        const int d = mat.diffuseTex, e = mat.emissiveTex;
        const int n = static_cast<int>(model.textures.size());
        if (d < 0 || e < 0 || d >= n || e >= n) continue;
        int lit = -1;
        for (const auto& m : made)
            if (m[0] == d && m[1] == e) lit = m[2];
        if (lit < 0) {
            ModelTextureCPU t = model.textures[static_cast<size_t>(d)];
            const ModelTextureCPU& g = model.textures[static_cast<size_t>(e)];
            if (t.width <= 0 || t.height <= 0 || g.width <= 0 || g.height <= 0) continue;
            const ImageRgba glow = g.width == t.width && g.height == t.height
                                       ? ImageRgba{g.width, g.height, g.rgba}
                                       : resize_bilinear(ImageRgba{g.width, g.height, g.rgba}, t.width, t.height);
            for (size_t i = 0; i + 3 < t.rgba.size() && i + 3 < glow.px.size(); i += 4)
                for (int c = 0; c < 3; ++c)
                    t.rgba[i + c] = static_cast<uint8_t>(std::min(255, t.rgba[i + c] + glow.px[i + c]));
            t.fmt = "baked diffuse + glow";
            model.textures.push_back(std::move(t));
            lit = static_cast<int>(model.textures.size()) - 1;
            made.push_back({d, e, lit});
        }
        mat.diffuseTex = lit;
        ++changed;
    }
    return changed;
}

} // namespace castlemist::ripper
