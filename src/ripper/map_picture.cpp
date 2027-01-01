#include "castlemist/ripper/map_picture.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <exception>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/ripper/thumbnail.h"
#include "castlemist/world/load_world.h"
#include "castlemist/world/terrain.h"
#include "castlemist/world/terrain_bake.h"
#include "castlemist/world/terrain_mesh.h"

namespace castlemist::ripper {
namespace {

namespace cw = castlemist::world;

constexpr unsigned kThreads = 6;
constexpr int kGroundPixels = 1024;           // of the whole ground's paint, about
constexpr int kGroundTexture = 256, kPropTexture = 64;
constexpr int kGroundSamples = 17;            // of a chunk's side, at most
constexpr size_t kMostVertices = 3'000'000;   // some 450 MB
constexpr float kSmallest = 2.0f;             // pixels: a smaller prop is left out
constexpr float kLargest = 0.75f;             // of the map: a larger one is a sky or a backdrop
constexpr float kDeep = 300.0f;               // map units: from there on the water hides the ground
constexpr float kWater[3] = {38, 96, 122};

/// @p fn on a few threads; the first exception is thrown again here.
void on_threads(size_t n, const std::function<void(size_t)>& fn) {
    std::atomic<size_t> next{0};
    std::exception_ptr wrong;
    std::mutex mutex;
    const auto work = [&] {
        try {
            for (size_t i; (i = next++) < n;) fn(i);
        } catch (...) {
            next = n;
            const std::lock_guard lock(mutex);
            if (!wrong) wrong = std::current_exception();
        }
    };
    {
        std::vector<std::jthread> pool;
        const size_t threads = std::min<size_t>({n, kThreads, std::max(1u, std::thread::hardware_concurrency())});
        for (size_t t = 1; t < threads; ++t) pool.emplace_back(work);
        work();
    }
    if (wrong) std::rethrow_exception(wrong);
}

int add_texture(ModelPreview& out, int w, int h, std::vector<uint8_t> rgba) {
    ModelTextureCPU t;
    t.width = w;
    t.height = h;
    t.rgba = std::move(rgba);
    out.textures.push_back(std::move(t));
    return static_cast<int>(out.textures.size()) - 1;
}
uint32_t add_material(ModelPreview& out, int texture) {
    ModelMaterialCPU m;
    m.diffuseTex = texture;
    out.materials.push_back(std::move(m));
    return static_cast<uint32_t>(out.materials.size() - 1);
}

/// The ground's paint, under water the deeper the bluer.
std::vector<uint8_t> chunk_paint(const cw::Terrain& ground, const cw::TerrainChunk& c, const cw::TextureLookup& tex, int side,
                                 const float* water) {
    std::vector<uint8_t> rgb;
    cw::BakeSettings bake;
    bake.texelsPerChunk = side;
    if (!cw::bake_chunk_albedo(c, tex, bake, rgb)) {
        rgb.clear();
        for (int i = 0; i < side * side; ++i) rgb.insert(rgb.end(), {126, 118, 100});
    }
    std::vector<uint8_t> out(static_cast<size_t>(side) * side * 4, 255);
    for (int j = 0; j < side; ++j)
        for (int i = 0; i < side; ++i) {
            const size_t at = static_cast<size_t>(j) * side + i;
            float mix = 0;
            if (water) {
                const float s = (i + 0.5f) / side, t = (j + 0.5f) / side;
                const float z = cw::terrain_height_at(ground, c.rect[0] + s * (c.rect[2] - c.rect[0]), c.rect[3] - t * (c.rect[3] - c.rect[1]));
                if (z > *water) mix = 0.55f + 0.45f * std::min(1.0f, (z - *water) / kDeep);   // up is -z
            }
            for (size_t k = 0; k < 3; ++k) out[at * 4 + k] = static_cast<uint8_t>(std::lround(rgb[at * 3 + k] * (1 - mix) + kWater[k] * mix));
        }
    return out;
}

void add_chunk(ModelPreview& out, const cw::Terrain& ground, size_t at, const float* water, uint32_t material) {
    const cw::TerrainChunk& c = ground.chunks[at];
    const std::vector<float> normals = cw::chunk_normals(ground, at);
    const int step = std::max(1, (c.samples - 2) / (kGroundSamples - 1) + 1);
    std::vector<int> picks;   // the edges always: the next chunk begins there
    for (int i = 0; i < c.samples - 1; i += step) picks.push_back(i);
    picks.push_back(c.samples - 1);
    const auto n = static_cast<uint32_t>(picks.size());
    ModelMeshCPU mesh;
    mesh.materialIndex = material;
    for (const int j : picks)
        for (const int i : picks) {
            const size_t k = static_cast<size_t>(j) * c.samples + i;
            GVertex v{};
            v.u = static_cast<float>(i) / (c.samples - 1);
            v.v = static_cast<float>(j) / (c.samples - 1);
            v.px = c.rect[0] + v.u * (c.rect[2] - c.rect[0]);
            v.py = c.rect[3] - v.v * (c.rect[3] - c.rect[1]);
            v.pz = c.heights[k];
            // The renderer repeats its textures: the last texel is not the first.
            v.u = std::clamp(v.u, 0.002f, 0.998f);
            v.v = std::clamp(v.v, 0.002f, 0.998f);
            v.nx = normals[k * 3], v.ny = normals[k * 3 + 1], v.nz = normals[k * 3 + 2];
            if (water && v.pz > *water) v.pz = *water, v.nx = v.ny = 0, v.nz = -1;
            mesh.vertices.push_back(v);
        }
    for (uint32_t j = 0; j + 1 < n; ++j)
        for (uint32_t i = 0; i + 1 < n; ++i) {
            const uint32_t a = j * n + i, b = a + 1, d = a + n, e = d + 1;
            mesh.indices.insert(mesh.indices.end(), {a, d, b, b, d, e});
        }
    out.meshes.push_back(std::move(mesh));
}

/// A prop's mesh with only the vertices its farthest look needs.
struct Part {
    std::vector<GVertex> vertices;
    std::vector<uint32_t> indices;
    uint32_t texture = 0;                 ///< 0: one colour all over
    std::array<uint8_t, 3> colour{};      ///< that one
    std::pair<uint32_t, uint32_t> look() const { return {texture, colour[0] | colour[1] << 8 | colour[2] << 16}; }
};
struct Prop {
    std::vector<Part> parts;
    size_t vertices = 0;
};

Prop simple_prop(const ModelPreview& m) {
    Prop out;
    const bool only_far = std::ranges::all_of(m.meshes, [](const ModelMeshCPU& x) { return castlemist::extract::mesh_is_lod_proxy(x); });
    for (const ModelMeshCPU& mesh : m.meshes) {
        if (!only_far && castlemist::extract::mesh_is_lod_proxy(mesh)) continue;
        const ModelMaterialCPU* mat = mesh.materialIndex < m.materials.size() ? &m.materials[mesh.materialIndex] : nullptr;
        if (!mat || mat->isEffect) continue;
        const bool painted = mat->diffuseTex >= 0 && static_cast<size_t>(mat->diffuseTex) < m.textures.size();
        // Without a picture and without a colour of its own it is glass, mist or the like.
        if (!painted && mat->tint[0] == 1 && mat->tint[1] == 1 && mat->tint[2] == 1) continue;
        const std::vector<uint32_t>* use = &mesh.indices;
        for (const auto& lod : mesh.lodIndices)
            if (!lod.empty()) use = &lod;
        Part p;
        if (painted) p.texture = m.textures[static_cast<size_t>(mat->diffuseTex)].fileId;
        for (size_t c = 0; !p.texture && c < 3; ++c) p.colour[c] = static_cast<uint8_t>(std::lround(std::clamp(mat->tint[c], 0.0f, 1.0f) * 255));
        std::unordered_map<uint32_t, uint32_t> kept;
        for (size_t i = 0; i + 2 < use->size(); i += 3) {
            if (std::max({(*use)[i], (*use)[i + 1], (*use)[i + 2]}) >= mesh.vertices.size()) continue;
            for (size_t k = 0; k < 3; ++k) {
                const auto [it, fresh] = kept.try_emplace((*use)[i + k], static_cast<uint32_t>(p.vertices.size()));
                if (fresh) {
                    GVertex v = mesh.vertices[(*use)[i + k]];
                    if (mat->diffuseUv > 0 && mat->diffuseUv <= 7) v.u = v.uv1[mat->diffuseUv - 1][0], v.v = v.uv1[mat->diffuseUv - 1][1];
                    p.vertices.push_back(v);
                }
                p.indices.push_back(it->second);
            }
        }
        out.vertices += p.vertices.size();
        if (!p.indices.empty()) out.parts.push_back(std::move(p));
    }
    return out;
}

void put(const float m[16], const float in[3], float w, float out[3]) {
    for (int r = 0; r < 3; ++r) out[r] = m[r] * in[0] + m[4 + r] * in[1] + m[8 + r] * in[2] + m[12 + r] * w;
}

/// From the south, over the map's shoulder.
ThumbnailView map_view() {
    const float yaw = 0.45f, pitch = 0.75f;
    return view_along({std::cos(pitch) * std::sin(yaw), std::cos(pitch) * std::cos(yaw), std::sin(pitch)});
}

} // namespace

ModelPreview map_model(const cw::WorldScene& scene, const MapPictureSource& from, int size, const std::function<bool()>& stop) {
    ModelPreview out;
    const auto stopped = [&] { return stop && stop(); };
    const cw::Terrain& ground = scene.terrain;
    float box[4] = {scene.bounds[0], scene.bounds[1], scene.bounds[2], scene.bounds[3]};
    bool boxed = scene.hasBounds;
    if (ground.present) {
        const float* water = scene.water.hasPlane ? &scene.water.planeZ : nullptr;
        std::set<uint32_t> files;
        for (const cw::TerrainChunk& c : ground.chunks) {
            files.insert(c.material.textureFileIds.begin(), c.material.textureFileIds.end());
            files.insert({c.material.pickerFileId, c.material.picker2FileId});
        }
        files.erase(0);
        const std::vector<uint32_t> want(files.begin(), files.end());
        std::vector<std::shared_ptr<const CappedTexture>> got(want.size());
        on_threads(want.size(), [&](size_t i) {
            if (!stopped()) got[i] = from.texture(want[i], kGroundTexture);
        });
        const cw::TextureLookup look = [&](uint32_t file) -> const CappedTexture* {
            const auto it = std::ranges::lower_bound(want, file);
            return it == want.end() || *it != file ? nullptr : got[static_cast<size_t>(it - want.begin())].get();
        };
        const int side = std::clamp(kGroundPixels / std::max({1, ground.chunksX, ground.chunksY}), 8, 256);
        std::vector<size_t> drawn;
        for (size_t i = 0; i < ground.chunks.size(); ++i) {
            const cw::TerrainChunk& c = ground.chunks[i];
            if (c.samples >= 2 && c.heights.size() == static_cast<size_t>(c.samples) * c.samples && !cw::terrain_tile_is_hole(c, 0, 0)) drawn.push_back(i);
        }
        std::vector<std::vector<uint8_t>> paint(drawn.size());
        on_threads(drawn.size(), [&](size_t i) {
            if (!stopped()) paint[i] = chunk_paint(ground, ground.chunks[drawn[i]], look, side, water);
        });
        for (size_t i = 0; i < drawn.size() && !stopped(); ++i)
            add_chunk(out, ground, drawn[i], water, add_material(out, add_texture(out, side, side, std::move(paint[i]))));
        if (!boxed && !ground.chunks.empty()) {
            for (size_t k = 0; k < 4; ++k) box[k] = ground.chunks[0].rect[k];
            for (const cw::TerrainChunk& c : ground.chunks) {
                box[0] = std::min(box[0], c.rect[0]), box[1] = std::min(box[1], c.rect[1]);
                box[2] = std::max(box[2], c.rect[2]), box[3] = std::max(box[3], c.rect[3]);
            }
            boxed = true;
        }
    }
    const float across = boxed ? std::max(box[2] - box[0], box[3] - box[1]) : 0;
    if (across <= 0 || scene.models.empty()) return out;

    // The larger props, the largest first, until there is enough.
    struct Placed {
        uint32_t prop;
        float size;
    };
    std::vector<Prop> models(scene.models.size());
    std::vector<float> radius(scene.models.size(), 0);
    std::vector<uint8_t> used(scene.models.size(), 0);
    for (const cw::PropInstance& p : scene.props)
        if (p.model < used.size()) used[p.model] = 1;
    on_threads(models.size(), [&](size_t i) {
        if (!used[i] || stopped()) return;
        const auto m = from.model(scene.models[i]);
        if (!m) return;
        models[i] = simple_prop(*m);
        for (const Part& part : models[i].parts)
            for (const GVertex& v : part.vertices) radius[i] = std::max(radius[i], std::hypot(v.px, v.py, v.pz));
    });
    std::vector<Placed> placed;
    for (uint32_t i = 0; i < scene.props.size(); ++i) {
        const cw::PropInstance& p = scene.props[i];
        if (p.model >= models.size() || models[p.model].parts.empty()) continue;
        if (p.world[12] < box[0] || p.world[12] > box[2] || p.world[13] < box[1] || p.world[13] > box[3]) continue;
        const float r = radius[p.model] * std::hypot(p.world[0], p.world[1], p.world[2]);
        if (std::isfinite(r) && 2 * r * size > kSmallest * across && 2 * r < kLargest * across) placed.push_back({i, r});
    }
    std::ranges::stable_sort(placed, std::greater{}, &Placed::size);

    std::set<std::pair<uint32_t, uint32_t>> looks;
    size_t vertices = 0;
    for (size_t i = 0; i < placed.size(); ++i) {
        const Prop& m = models[scene.props[placed[i].prop].model];
        vertices += m.vertices;
        if (vertices > kMostVertices) {
            placed.resize(i);
            break;
        }
        for (const Part& part : m.parts) looks.insert(part.look());
    }
    const std::vector<std::pair<uint32_t, uint32_t>> want(looks.begin(), looks.end());
    std::vector<std::shared_ptr<const CappedTexture>> got(want.size());
    on_threads(want.size(), [&](size_t i) {
        if (want[i].first && !stopped()) got[i] = from.texture(want[i].first, kPropTexture);
    });
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> material;
    for (size_t i = 0; i < want.size(); ++i) {
        const auto& [file, colour] = want[i];
        int tex = -1;
        if (!file) {
            tex = add_texture(out, 1, 1, {static_cast<uint8_t>(colour), static_cast<uint8_t>(colour >> 8), static_cast<uint8_t>(colour >> 16), 255});
        } else if (got[i] && !got[i]->mips.empty()) {
            std::vector<uint8_t> px = got[i]->mips[0];
            for (size_t a = 3; a < px.size() && !got[i]->hasCutout; a += 4) px[a] = 255;   // this alpha is no mask
            tex = add_texture(out, got[i]->width, got[i]->height, std::move(px));
        }
        material[want[i]] = add_material(out, tex);
    }
    for (const Placed& p : placed) {
        if (stopped()) return {};
        const cw::PropInstance& at = scene.props[p.prop];
        for (const Part& part : models[at.model].parts) {
            ModelMeshCPU mesh;
            mesh.materialIndex = material[part.look()];
            mesh.indices = part.indices;
            mesh.vertices = part.vertices;
            for (GVertex& v : mesh.vertices) {
                const float x[3] = {v.px, v.py, v.pz}, n[3] = {v.nx, v.ny, v.nz};
                float to[3], normal[3];
                put(at.world, x, 1, to);
                put(at.world, n, 0, normal);
                v.px = to[0], v.py = to[1], v.pz = to[2];
                v.nx = normal[0], v.ny = normal[1], v.nz = normal[2];
            }
            out.meshes.push_back(std::move(mesh));
        }
    }
    return out;
}

ImageRgba render_map_model(const ModelPreview& map, int size) {
    if (map.meshes.empty() || size <= 0) return {};
    ThumbnailView view = map_view();
    view.margin = 0.02f;
    const std::array<uint8_t, 4> ground = view.background;
    view.background = {0, 0, 0, 0};
    const ImageRgba big = render_thumbnail(map, 2 * size, view);
    // A map is wider than it is high from here: the empty rows go.
    int top = big.h, bottom = -1;
    for (int y = 0; y < big.h; ++y)
        for (int x = 0; x < big.w; ++x)
            if (big.px[(static_cast<size_t>(y) * big.w + x) * 4 + 3]) {
                top = std::min(top, y);
                bottom = y;
                break;
            }
    if (bottom < 0) return {};
    const int margin = static_cast<int>(view.margin * big.h);
    top = std::max(0, top - margin) / 2 * 2;
    bottom = std::min(big.h - 1, bottom + margin);
    ImageRgba out{size, (bottom - top + 1) / 2, {}};
    out.px.resize(static_cast<size_t>(out.w) * out.h * 4);
    for (int y = 0; y < out.h; ++y)
        for (int x = 0; x < out.w; ++x)
            for (size_t c = 0; c < 4; ++c) {
                int sum = 2;
                for (const int dy : {0, 1})
                    for (const int dx : {0, 1}) {
                        const uint8_t* p = &big.px[(static_cast<size_t>(top + 2 * y + dy) * big.w + 2 * x + dx) * 4];
                        sum += p[3] ? p[c] : ground[c];
                    }
                out.px[(static_cast<size_t>(y) * out.w + x) * 4 + c] = static_cast<uint8_t>(sum / 4);
            }
    return out;
}

ImageRgba render_map_picture(Gw2Dat& dat, uint32_t map_file, const nlohmann::json& tpl, int size, const std::function<bool()>& stop) {
    std::optional<cw::WorldScene> scene;
    try {
        scene = cw::load_world(dat, map_file, tpl);
    } catch (const std::exception&) {
        return {};
    }
    MapPictureSource from;
    from.model = [&dat](const cw::PropModel& m) {
        ModelLoadOptions options;
        options.wantGame = false;
        options.decodeTextures = false;
        options.resolveAnimImports = false;
        options.permutation = m.permutation;
        return std::shared_ptr<const ModelPreview>(m.fileId ? load_model_by_fileid(dat, m.fileId, options) : nullptr);
    };
    from.texture = [&dat](uint32_t file, int side) {
        auto t = std::make_shared<CappedTexture>();
        if (!decode_texture_capped(dat, file, side, *t) || t->mips.empty()) t.reset();
        return std::shared_ptr<const CappedTexture>(t);
    };
    const ModelPreview model = map_model(*scene, from, size, stop);
    return stop && stop() ? ImageRgba{} : render_map_model(model, size);
}

} // namespace castlemist::ripper
