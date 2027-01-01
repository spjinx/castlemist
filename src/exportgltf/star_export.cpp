/// @file
/// @brief Star field -> .glb, and the world export's live star files (star_export.h).

#include "castlemist/exportgltf/star_export.h"

#include "castlemist/core/write_atomic.h"
#include "internal.h"
#include "long_path.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <system_error>
#include <utility>

namespace castlemist::exportgltf {

namespace fs = std::filesystem;
using nlohmann::json;
using castlemist::format::Star;
using castlemist::format::StarQuad;

namespace {

fs::path path_of(const std::string& utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }

/// Map axes -> glTF (right-handed, +Y up, -Z north): map_to_gltf_root(1) as a point.
void map_to_gltf(const float in[3], float out[3]) {
    out[0] = in[0];
    out[1] = -in[2];
    out[2] = -in[1];
}

float to_linear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
float to_srgb(float c) { return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1 / 2.4f) - 0.055f; }
uint8_t byte_of(float c) { return static_cast<uint8_t>(std::lround(std::clamp(c, 0.0f, 1.0f) * 255)); }

/// The light the game adds, 2 T.rgb^2 (§8.4 without twinkle), as colour and alpha:
/// linear(colour) x alpha = linear(light). The alpha is the light's own strongest
/// channel, so a dim star keeps all its steps.
std::vector<uint8_t> light_picture(const StarAtlas& atlas) {
    std::vector<uint8_t> out(atlas.rgba.size());
    for (size_t i = 0; i < out.size(); i += 4) {
        float light[3];
        for (size_t c = 0; c < 3; ++c) {
            const float t = atlas.rgba[i + c] / 255.0f;
            light[c] = std::min(1.0f, 2 * t * t);
        }
        const float alpha = std::max({light[0], light[1], light[2]});
        for (size_t c = 0; c < 3; ++c) out[i + c] = alpha > 0 ? byte_of(to_srgb(to_linear(light[c]) / alpha)) : 0;
        out[i + 3] = byte_of(alpha);
    }
    return out;
}

Star star_of(const castlemist::model::Extractor::MapStar& s) { return {s.e0, s.e1, s.u0, s.u1, s.v0, s.v1}; }

} // namespace

StarDomeReport write_star_dome_glb(const castlemist::format::StarField& field, const StarAtlas& atlas,
                                   const std::string& glbPathUtf8) {
    StarDomeReport rep;
    if (!field.ok()) {
        rep.error = "the star field could not be read";
        return rep;
    }
    std::vector<float> pos, nrm, uv;
    std::vector<uint32_t> idx;
    float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
    for (const Star& s : field.stars) {
        const StarQuad q = castlemist::format::star_quad(s, field.scale);
        if (!(q.au > 0) || !(q.av > 0)) continue;
        const uint32_t base = static_cast<uint32_t>(pos.size() / 3);
        const float inward[3] = {-q.c[0], -q.c[1], -q.c[2]};
        float n[3];
        map_to_gltf(inward, n);
        for (int k = 0; k < 4; ++k) {
            const float a = k < 2 ? 1.0f : -1.0f, b = k % 2 ? 1.0f : -1.0f;   // +a the u0 side, +b the v1 side
            float p[3], g[3];
            for (int i = 0; i < 3; ++i) p[i] = q.c[i] + a * q.au * q.eL[i] + b * q.av * q.eD[i];
            const float fit = kStarModelRadius / std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
            for (float& f : p) f *= fit;
            map_to_gltf(p, g);
            for (int i = 0; i < 3; ++i) {
                lo[i] = pos.empty() ? g[i] : std::min(lo[i], g[i]);
                hi[i] = pos.empty() ? g[i] : std::max(hi[i], g[i]);
            }
            pos.insert(pos.end(), g, g + 3);
            nrm.insert(nrm.end(), n, n + 3);
            uv.insert(uv.end(), {a > 0 ? s.u0 : s.u1, b > 0 ? s.v1 : s.v0});
        }
        // Counter-clockwise from the middle: 0 upper left, 1 lower left, 2 upper right, 3 lower right.
        idx.insert(idx.end(), {base, base + 1, base + 2, base + 2, base + 1, base + 3});
        ++rep.stars;
    }
    if (!rep.stars) {
        rep.error = "the star field has no stars to draw";
        return rep;
    }

    GltfWriter w;
    // The base is black: without the specular extension its 4 % shine would show a lit scene's lamps.
    w.use_extension("KHR_materials_specular");
    json material = {{"name", "GW2 Stars"},
                     {"doubleSided", true},
                     {"alphaMode", "BLEND"},
                     {"emissiveFactor", {1.0, 1.0, 1.0}},
                     {"pbrMetallicRoughness",
                      {{"baseColorFactor", {0.0, 0.0, 0.0, 1.0}}, {"metallicFactor", 0.0}, {"roughnessFactor", 1.0}}},
                     {"extensions", {{"KHR_materials_specular", {{"specularFactor", 0.0}}}}}};
    if (atlas.ok()) {
        const std::vector<uint8_t> png = encode_png_pixels(atlas.width, atlas.height, 4, light_picture(atlas));
        const int tex = png.empty() ? -1 : w.add_or_reuse_texture(field.atlas, png, "GW2 Stars " + std::to_string(field.atlas));
        if (tex < 0) {
            rep.error = "the stars' picture could not be encoded";
            return rep;
        }
        material["emissiveTexture"] = {{"index", tex}};
        material["pbrMetallicRoughness"]["baseColorTexture"] = {{"index", tex}};
    }
    const int mat = w.add_material(material);
    const json mn = {lo[0], lo[1], lo[2]}, mx = {hi[0], hi[1], hi[2]};
    const size_t verts = pos.size() / 3;
    const int aPos = w.add_accessor(pos.data(), pos.size() * sizeof(float), 5126, "VEC3", verts, 34962, &mn, &mx);
    const int aNrm = w.add_accessor(nrm.data(), nrm.size() * sizeof(float), 5126, "VEC3", verts, 34962);
    const int aUv = w.add_accessor(uv.data(), uv.size() * sizeof(float), 5126, "VEC2", verts, 34962);
    const int aIdx = w.add_accessor(idx.data(), idx.size() * sizeof(uint32_t), 5125, "SCALAR", idx.size(), 34963);
    const int mesh = w.add_mesh(json{
        {"name", "GW2 Stars"},
        {"primitives", json::array({json{{"attributes", {{"POSITION", aPos}, {"NORMAL", aNrm}, {"TEXCOORD_0", aUv}}},
                                         {"indices", aIdx},
                                         {"material", mat}}})},
    });
    w.add_scene_root(w.add_node(json{{"name", "GW2 Stars"}, {"mesh", mesh}}));

    const std::vector<uint8_t> glb = w.finish();
    std::string why;
    if (!castlemist::core::write_atomic(path_of(glbPathUtf8), glb.data(), glb.size(), why))
        rep.error = why.empty() ? "the file could not be written" : why;
    return rep;
}

StarAtlas load_star_atlas(Gw2Dat& dat, uint32_t atlasFileId) {
    // The sky export's own reader, asked for this one picture: a game texture, else a plain DDS.
    sky::SkyInputs in;
    in.sky.present = true;
    in.sky.modes.emplace_back();
    in.sky.modes.back().top = atlasFileId;
    sky::load_sky_textures(dat, json::object(), in);
    const auto it = in.textures.find(atlasFileId);
    if (it == in.textures.end()) return {};
    return {it->second.width, it->second.height, std::move(it->second.rgba)};
}

bool can_export_live_stars(const sky::SkyInputs& in) {
    if (!in.sky.present || !in.sky.starFile || !in.stars.present || !in.stars.error.empty()) return false;
    const auto& p = in.sky.params;
    if (!std::isfinite(p.dayStarDensity) || !std::isfinite(p.nightStarDensity) || !(in.sky.skyDistance > 0) || !std::isfinite(in.sky.skyDistance) ||
        (p.dayStarDensity == 0 && p.nightStarDensity == 0))
        return false;
    const auto it = in.textures.find(in.stars.atlas);
    if (it == in.textures.end() || !StarAtlas{it->second.width, it->second.height, it->second.rgba}.ok()) return false;
    return std::any_of(in.sky.modes.begin(), in.sky.modes.end(), [](const auto& m) { return m.hasPanorama() || m.hasCube(); }) &&
           std::any_of(in.stars.stars.begin(), in.stars.stars.end(),
                       [&](const auto& s) { return castlemist::format::star_quad(star_of(s), in.stars.scale).au > 0; });
}

json write_live_stars(const sky::SkyInputs& in, const std::string& dirUtf8, std::string& error) {
    const fs::path dir = path_of(dirUtf8);
    std::error_code ec;
    make_dirs(dir / "environment", ec);
    const std::string texture = "environment/stars_" + std::to_string(in.stars.atlas) + ".png";
    const std::string file = "environment/stars_" + std::to_string(in.sky.starFile) + ".json";

    json rows = json::array();
    for (const auto& s : in.stars.stars)
        if (castlemist::format::star_quad(star_of(s), in.stars.scale).au > 0)
            rows.push_back(json{s.e0, s.e1, s.u0, s.u1, s.v0, s.v1});
    const size_t count = rows.size();
    const json doc = {{"format", "castlemist-stars"}, {"version", 1}, {"scale", in.stars.scale}, {"stars", std::move(rows)}};
    const std::string text = doc.dump() + "\n";

    const auto& picture = in.textures.at(in.stars.atlas);
    const std::vector<uint8_t> png = encode_png_pixels(picture.width, picture.height, 4, picture.rgba);
    std::string why;
    if (ec || png.empty() || !castlemist::core::write_atomic(dir / texture, png.data(), png.size(), why)) {
        error = "cannot write " + texture + (why.empty() ? "" : ": " + why);
        return nullptr;
    }
    if (!castlemist::core::write_atomic(dir / file, text, why)) {
        error = "cannot write " + file + (why.empty() ? "" : ": " + why);
        return nullptr;
    }
    const auto& p = in.sky.params;
    return json{{"starFileId", in.sky.starFile},
                {"atlasFileId", in.stars.atlas},
                {"file", file},
                {"texture", texture},
                {"count", count},
                {"radius", 0.5f * in.sky.skyDistance},
                {"density", {p.dayStarDensity, p.nightStarDensity}}};
}

} // namespace castlemist::exportgltf
