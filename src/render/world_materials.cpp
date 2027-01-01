/// @file
/// @brief WorldView's texture cache (world_materials.h) and the scene's
///        terrain/water texture list (world_prep.h: world_texture_ids).

#include "world_materials.h"

#include "detail/backlight_hold.h"
#include "world_ingame.h"

#include "castlemist/exportgltf/blend_mode.h"
#include "castlemist/exportgltf/shader_profiles.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/world/surface_rules.h"
#include "castlemist/world/terrain.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <unordered_set>
#include <vector>

namespace castlemist::render {

bool TextureCache::Tex::make(ID3D11Device* dev, const CappedTexture& t) {
    const size_t levels = t.mips.size();
    if (levels == 0 || t.width <= 0 || t.height <= 0 || levels > D3D11_REQ_MIP_LEVELS) return false;
    std::vector<D3D11_SUBRESOURCE_DATA> init(levels);
    size_t sum = 0;
    for (size_t i = 0; i < levels; ++i) {
        const int w = std::max(1, t.width >> i), h = std::max(1, t.height >> i);
        const size_t want = static_cast<size_t>(w) * h * 4;
        if (t.mips[i].size() != want) return false;
        init[i].pSysMem = t.mips[i].data();
        init[i].SysMemPitch = static_cast<UINT>(w) * 4;
        sum += want;
    }
    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(t.width);
    td.Height = static_cast<UINT>(t.height);
    td.MipLevels = static_cast<UINT>(levels);
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_TYPELESS;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(dev->CreateTexture2D(&td, init.data(), &tex))) return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sd.Texture2D.MipLevels = static_cast<UINT>(levels);
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    if (FAILED(dev->CreateShaderResourceView(tex.Get(), &sd, &unorm))) return false;
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    if (FAILED(dev->CreateShaderResourceView(tex.Get(), &sd, &srgb))) return false;
    bytes = sum;
    return true;
}

void TextureCache::add(ID3D11Device* dev, const CappedTexture& t) {
    if (!dev || t.fileId == 0) return;
    Entry& e = map_[t.fileId];
    const bool again = e.state == State::Ready && std::max(t.width, t.height) > e.size;   // it was taken small before
    if (e.state != State::Unknown && !again) return;
    Tex made;
    if (!made.make(dev, t)) {
        if (again) return;
        touch();
        e = Entry{};
        e.state = State::Failed;
        ++failed_;
        return;
    }
    touch();
    if (again) {
        --ready_;
        bytes_ -= e.base.bytes;
    }
    e.base = std::move(made);
    e.state = State::Ready;
    e.size = std::max(t.width, t.height);
    e.info.hasCutout = t.hasCutout;
    e.info.looksLikeEffect = t.looksLikeEffect;
    e.info.darkCoverage = dark_coverage(t.mips[0]);
    e.info.solidWhite = solid_white_mask(t.mips[0], t.width, t.height);
    e.info.directions = holds_directions(t.mips[0]);
    ++ready_;
    bytes_ += e.base.bytes;
}

std::vector<uint32_t> TextureCache::plan_sharp(const std::vector<uint32_t>& want, size_t budget) {
    std::vector<uint32_t> load;
    std::unordered_set<uint32_t> keep;
    size_t use = 0, coming = 0;
    for (uint32_t id : want) {
        const auto it = map_.find(id);
        if (it == map_.end() || it->second.state != State::Ready || it->second.finest || keep.count(id)) continue;
        const Entry& e = it->second;
        const size_t need = e.sharpBytes ? e.sharpBytes : 4 * e.base.bytes;   // twice the size until it is seen
        if (use + need > budget) break;
        use += need;
        keep.insert(id);
        if (e.sharp.tex) continue;
        load.push_back(id);
        coming += need;
    }
    for (auto& [id, e] : map_) {
        if (sharpBytes_ + coming <= budget) break;
        if (!e.sharp.tex || keep.count(id)) continue;
        sharpBytes_ -= e.sharp.bytes;
        --sharp_;
        e.sharp = Tex{};
        touch();
    }
    return load;
}

void TextureCache::add_sharp(ID3D11Device* dev, const CappedTexture& t, size_t budget) {
    const auto it = map_.find(t.fileId);
    if (!dev || it == map_.end() || it->second.state != State::Ready || it->second.sharp.tex) return;
    Entry& e = it->second;
    Tex x;
    const bool larger = std::max(t.width, t.height) > e.size;
    if (larger && sharpBytes_ + t.bytes() > budget) {
        e.sharpBytes = t.bytes();
        return;
    }
    if (!larger || !x.make(dev, t)) {
        e.finest = true;
        return;
    }
    e.sharp = std::move(x);
    touch();
    e.sharpBytes = e.sharp.bytes;
    sharpBytes_ += e.sharp.bytes;
    ++sharp_;
}

void TextureCache::touch() {
    static std::atomic<uint64_t> last{0};
    changed_ = ++last;
}

ID3D11ShaderResourceView* TextureCache::srv(uint32_t fileId, bool srgb) const {
    const auto it = map_.find(fileId);
    if (it == map_.end() || it->second.state != State::Ready) return nullptr;
    const Tex& t = it->second.sharp.tex ? it->second.sharp : it->second.base;
    return srgb ? t.srgb.Get() : t.unorm.Get();
}

TextureCache::Info TextureCache::info(uint32_t fileId) const {
    const auto it = map_.find(fileId);
    return (it == map_.end() || it->second.state != State::Ready) ? Info{} : it->second.info;
}

TextureCache::State TextureCache::state(uint32_t fileId) const {
    const auto it = map_.find(fileId);
    return it == map_.end() ? State::Unknown : it->second.state;
}

void TextureCache::drop(uint32_t from, uint32_t to) {
    std::erase_if(map_, [&](const auto& kv) {
        if (kv.first < from || kv.first >= to) return false;
        const Entry& e = kv.second;
        if (e.state == State::Ready) --ready_, bytes_ -= e.base.bytes;
        if (e.state == State::Failed) --failed_;
        if (e.sharp.tex) --sharp_, sharpBytes_ -= e.sharp.bytes;
        return true;
    });
    touch();
}

void TextureCache::clear() {
    touch();
    map_.clear();
    ready_ = failed_ = sharp_ = 0;
    bytes_ = sharpBytes_ = 0;
}

bool holds_directions(const std::vector<uint8_t>& rgba) {
    double sum[3] = {0, 0, 0};
    const size_t n = rgba.size() / 4;
    for (size_t i = 0; i < n; ++i)
        for (size_t c = 0; c < 3; ++c) sum[c] += rgba[4 * i + c];
    const double full = 255.0 * static_cast<double>(n);
    return n && sum[2] > 0.88 * full && std::abs(sum[0] / full - 0.5) < 0.06 && std::abs(sum[1] / full - 0.5) < 0.06;
}

std::vector<uint32_t> world_texture_ids(const castlemist::world::WorldScene& s, const WorldMaterialSettings& cfg) {
    std::vector<uint32_t> out = castlemist::world::terrain_texture_ids(s.terrain);
    std::unordered_set<uint32_t> seen(out.begin(), out.end());
    auto take = [&](uint32_t id) {
        if (id != 0 && seen.insert(id).second) out.push_back(id);
    };
    const int pi = s.environment.light.presetIndex;
    const int ti = cfg.waterBumpTextureIndex;
    if (pi >= 0 && static_cast<size_t>(pi) < s.environment.water.size() && ti >= 0) {
        const std::vector<uint32_t>& tex = s.environment.water[static_cast<size_t>(pi)].textureFileIds;
        if (static_cast<size_t>(ti) < tex.size()) take(tex[static_cast<size_t>(ti)]);
    }
    for (uint32_t id : world_river_texture_ids(s)) take(id);
    for (const auto& l : s.environment.lights.lights) take(l.textureFile);   // the pictures in the spots' light
    return out;
}

std::vector<uint32_t> world_terrain_game_texture_ids(const castlemist::world::WorldScene& s) {
    std::vector<uint32_t> out;
    std::unordered_set<uint32_t> seen;
    for (const castlemist::world::TerrainChunk& c : s.terrain.chunks) {
        if (!c.material.resolved) continue;
        for (uint32_t id : c.material.texIndexFileIds)
            if (id && seen.insert(id).second) out.push_back(id);
    }
    return out;
}

std::vector<std::pair<uint32_t, size_t>> world_terrain_amats(const castlemist::world::WorldScene& s) {
    std::map<uint32_t, size_t> amats;
    for (const castlemist::world::TerrainChunk& c : s.terrain.chunks) {
        const castlemist::world::TerrainMaterial& m = c.material;
        if (!m.resolved || m.materialFileId == 0 || m.texIndexFileIds.empty()) continue;
        size_t& n = amats[m.materialFileId];
        n = std::max(n, m.texIndexFileIds.size());
    }
    return {amats.begin(), amats.end()};
}

const castlemist::model::Extractor::MapEnvWater* world_water_preset(const castlemist::world::WorldScene& s) {
    const int pi = s.environment.light.presetIndex;
    const auto& f = s.water.surfaceShapes;
    const bool extra = std::any_of(f.begin(), f.end(), [](const auto& x) { return x.ok(); });
    if ((!extra && (!s.water.hasPlane || !std::isfinite(s.water.planeZ))) || pi < 0 ||
        static_cast<size_t>(pi) >= s.environment.water.size())
        return nullptr;
    const auto& w = s.environment.water[static_cast<size_t>(pi)];
    return w.materialFileId ? &w : nullptr;
}

std::vector<uint32_t> world_water_game_texture_ids(const castlemist::world::WorldScene& s) {
    std::vector<uint32_t> out;
    if (const auto* w = world_water_preset(s))
        for (uint32_t id : w->textureFileIds)
            if (id && std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
    return out;
}

std::vector<std::string> material_setting_warnings(const WorldMaterialSettings& s) {
    std::vector<std::string> out;
    char b[320];
    auto line = [&](const char* fmt, auto... v) {
        std::snprintf(b, sizeof b, fmt, v...);
        out.emplace_back(b);
    };
    const char* on = "on";
    const char* off = "off";
    line("groundRepeatsPerChunk = %g: only for a chunk that stores no ground repeat; every other chunk uses its "
         "stored number (note \xc2\xa7" "1.6)",
         static_cast<double>(s.groundRepeatsPerChunk));
    line("uvScrollUnitSeconds = %g: the game's, a scroll of 1 is one texture length a second (gw2-proofs-maps.md \xc2\xa7" "3)",
         static_cast<double>(s.uvScrollUnitSeconds));
    line("terrainNormalMaps = %s: UNPROVEN sign, tangent +X east, bitangent -Y (increasing t, south) "
         "(note \xc2\xa7" "1.2)",
         s.terrainNormalMaps ? on : off);
    line("terrainSpecPower = %g: castlemist's choice, forward stand-in for the light buffer's L.a "
         "(note \xc2\xa7" "1.4)",
         static_cast<double>(s.terrainSpecPower));
    out.emplace_back("terrain shSunColor.w = 1: UNPROVEN, the rim term's sun weight (note \xc2\xa7" "1.2)");
    line("maxTextureSize = %d: castlemist's choice, a memory bound (spec, not in the note)", s.maxTextureSize);
    line("waterBumpTextureIndex = %d: UNPROVEN beyond AMAT 187551 (note \xc2\xa7" "6)", s.waterBumpTextureIndex);
    line("waterTileUnit = %g: the game's, bumpTile repeats per 3072 units (a chunk), moving 32 * bumpSpeed units a "
         "second toward bumpAngle (gw2-proofs-maps.md \xc2\xa7" "1)",
         static_cast<double>(s.waterTileUnit));
    out.emplace_back("water bump: castlemist's choice, textureFileIds[waterBumpTextureIndex] read as UNORM xy*2-1, "
                     "N = normalize((n0.xy + n1.xy) * bumpAmount * waterBumpStrengthScale, -1); no scene depth, "
                     "colour copy or reflection; normal xy sign and sun-direction convention sign UNPROVEN (note \xc2\xa7" "6)");
    line("waterSpecPower = %g: castlemist's choice (note \xc2\xa7" "6)", static_cast<double>(s.waterSpecPower));
    if (!s.waterBumpAngleDegrees) line("waterBumpAngleDegrees = %s: the game reads degrees (gw2-proofs-maps.md \xc2\xa7" "1)", off);
    line("waterBumpStrengthScale = %g: castlemist's choice, bump normal xy gain = bumpAmount * scale (stored "
         "bumpAmount 23.7 -> ~18 degree rms tilt); in the game bumpAmount bends the picture behind the water instead "
         "(note \xc2\xa7" "6)",
         static_cast<double>(s.waterBumpStrengthScale));
    line("srgbColourTextures = %s: castlemist's choice, colour textures decode sRGB to linear before the "
         "blend (spec, not in the note)",
         s.srgbColourTextures ? on : off);
    out.emplace_back("dark decals: castlemist's choice, a Clip texture whose visible texels (alpha >= 64) are all black "
                     "(<= 16) blends on its alpha instead; castlemist's own rule, measured on AMAT 58246's decals in "
                     "sub-project 3, not from the research note or the game's shader");
    out.emplace_back("water alpha: castlemist's choice, alpha = lerp(0.45, 1, fresnel) on the preset-driven water "
                     "(flat water uses 0.45); not in the dat (note \xc2\xa7" "6)");
    return out;
}

namespace eg = castlemist::exportgltf;

namespace {
/// Multiplies what is there by twice a normal map's light (profile fx-multiply-bump).
bool is_relief(const ModelMaterialCPU& mat) {
    const uint64_t state = mat.hasRenderState ? mat.renderState : mat.blendWord.value_or(0);
    return (mat.hasRenderState || mat.blendWord) &&
           eg::decode_blend(state, true, false, false).preset == eg::BlendPreset::Multiplicative2x &&
           eg::profile_for(mat, state).diffuseUse == "normal-map";
}
constexpr uint32_t kReliefWithColour = 3718974;   // its light also takes a second texture and a fade: not drawn
}  // namespace

int drawn_texture(const ModelMaterialCPU& mat, uint8_t& uv) {
    if (is_relief(mat)) {
        if (mat.materialFile == kReliefWithColour) return -1;
        if (mat.diffuseTex < 0) { uv = mat.normalUv; return mat.normalTex; }
    }
    uv = mat.diffuseUv;
    return mat.diffuseTex;
}

WorldAlpha world_alpha_mode(const ModelMaterialCPU& mat, bool diffuseHasCutout, bool diffuseLooksLikeEffect,
                            bool diffuseDarkCoverage) {
    if (is_relief(mat)) return WorldAlpha::Relief;
    const bool isEffect = mat.isEffect || (!mat.hasRenderState && diffuseLooksLikeEffect);
    const eg::BlendInfo b = eg::decode_blend(mat.renderState, mat.hasRenderState, isEffect,
                                             eg::alpha_tested(eg::profile_for(mat, mat.renderState)));
    if (!mat.hasRenderState) {   // material_export.cpp: cutout first, then effect
        // The state word alone settles the two cases the pixels get wrong: a coloured glow
        // on black (it only adds light), and a dark grey rock (solid, not a glow).
        bool solid = false;
        if (mat.blendWord) {
            const eg::BlendPreset p = eg::decode_blend(*mat.blendWord, true, false, false).preset;
            if (p == eg::BlendPreset::Additive || p == eg::BlendPreset::SoftAdditive) return WorldAlpha::Additive;
            if (p == eg::BlendPreset::Multiplicative) return WorldAlpha::Multiply;   // DstColor / Zero
            if (p == eg::BlendPreset::Multiplicative2x) return WorldAlpha::Multiply2x;
            // SrcAlpha or One / InvSrcAlpha over a texture with holes: a fire or a decal with soft
            // edges. Cut at 0.25 it was hard white shreds. The textures drawn with One hold their
            // colour times their alpha already (AMAT 977200, 19116): once more made dark rims.
            if (diffuseHasCutout && p == eg::BlendPreset::Fade) return WorldAlpha::Blend;
            if (diffuseHasCutout && p == eg::BlendPreset::Transparent) return WorldAlpha::Premultiplied;
            solid = p == eg::BlendPreset::Opaque;
        }
        // Holes in the alpha of a solid material whose shaders never cut: a mask, not holes.
        if (solid && mat.neverCut) return WorldAlpha::Opaque;
        // A clip that keeps only black texels can only be a darkening decal
        // (ruling P7: Queensdale's AMAT 58246 decals, rgb 0 under soft alpha,
        // drew as solid black splats): blend it on its alpha instead.
        if (diffuseHasCutout) return diffuseDarkCoverage ? WorldAlpha::Blend : WorldAlpha::Clip;
        return !solid && b.preset == eg::BlendPreset::Additive ? WorldAlpha::Additive : WorldAlpha::Opaque;
    }
    // Each mode below is the preset's exact bgfx factors (decode_blend's
    // table); a blend with no preset (Custom) or one whose factors vary
    // (SoftAdditive: One/InvSrcColor or InvDstColor/One) is not guessed.
    switch (b.preset) {
    case eg::BlendPreset::Opaque: return WorldAlpha::Opaque;
    case eg::BlendPreset::Cutout: return WorldAlpha::Clip;
    case eg::BlendPreset::Fade:
    case eg::BlendPreset::TransClipping: return WorldAlpha::Blend;          // SrcAlpha / InvSrcAlpha
    case eg::BlendPreset::Additive:                                         // SrcAlpha or One / One
        return b.srcRgb == 2 ? WorldAlpha::AdditiveOne : WorldAlpha::Additive;
    case eg::BlendPreset::Transparent: return WorldAlpha::Premultiplied;    // One / InvSrcAlpha
    case eg::BlendPreset::Multiplicative: return WorldAlpha::Multiply;      // DstColor / Zero
    case eg::BlendPreset::Multiplicative2x: return WorldAlpha::Multiply2x;  // DstColor / SrcColor
    default: return WorldAlpha::Unmapped;
    }
}

bool word_blends(const ModelMaterialCPU& mat) {
    return mat.blendWord && eg::decode_blend(*mat.blendWord, true, false, false).preset != eg::BlendPreset::Opaque;
}

void uv_scroll_offset(const ModelTexTransformCPU& t, double seconds, float unitSeconds, float out[2]) {
    out[0] = out[1] = 0;
    if (!(unitSeconds > 0)) return;
    for (int k = 0; k < 2; ++k) {
        const double x = static_cast<double>(t.scroll[k]) * seconds / static_cast<double>(unitSeconds);
        out[k] = static_cast<float>(x - std::floor(x));
    }
}

std::vector<PropMaterial> prop_materials(const ModelPreview& m) {
    std::vector<PropMaterial> out(m.materials.size());
    for (size_t i = 0; i < m.materials.size(); ++i) {
        const ModelMaterialCPU& mat = m.materials[i];
        uint8_t uv = 0;
        const int tex = drawn_texture(mat, uv);
        if (tex < 0 || static_cast<size_t>(tex) >= m.textures.size() || uv > 1) continue;
        out[i].diffuseFileId = m.textures[static_cast<size_t>(tex)].fileId;
        out[i].uvSet = uv;
        out[i].textured = true;
        for (size_t k = 0; k < mat.texTransforms.size(); ++k) {   // the diffuse's own UV set only
            const ModelTexTransformCPU& t = mat.texTransforms[k];
            if (t.uvIndex != uv || !tex_transform_moves(t)) continue;
            out[i].scroll = static_cast<int>(k);
            out[i].motion = t;
            break;
        }
    }
    return out;
}

std::vector<size_t> blend_back_to_front(const std::vector<float>& nearestDistance) {
    std::vector<size_t> order(nearestDistance.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(),
                     [&](size_t a, size_t b) { return nearestDistance[a] > nearestDistance[b]; });
    return order;
}

void water_bump_uv(float x, float y, float tile, float speed, float angle, double seconds, float tileUnit,
                   float uv[2]) {
    const double c = std::cos(static_cast<double>(angle)), s = std::sin(static_cast<double>(angle));
    const double k = tileUnit > 0 ? static_cast<double>(tile) / static_cast<double>(tileUnit) : 0.0;
    const double d = static_cast<double>(speed) * kWaterSpeedUnits * seconds;
    uv[0] = static_cast<float>((x + c * d) * k);
    uv[1] = static_cast<float>((y + s * d) * k);
}

float water_bump_angle(float stored, bool degrees) {
    return degrees ? static_cast<float>(static_cast<double>(stored) * 3.14159265358979323846 / 180.0) : stored;
}

float water_bump_strength(float bumpAmount, float scale) {
    const float g = bumpAmount * scale;
    return (std::isfinite(g) && g > 0) ? g : 0.0f;
}

double clip_time(double seconds, float duration) {
    if (!(duration > 1e-6f) || !std::isfinite(seconds) || !std::isfinite(duration)) return 0.0;
    // gw2bgfx_view.cpp's wrap: loop rather than clamp (the sampler does not loop).
    const double d = duration;
    double t = std::fmod(seconds, d);
    if (t < 0.0) t += d;
    return t < d ? t : 0.0;   // -tiny + d can round to d
}

void pose_rig(const PoseRig& rig, double seconds, std::vector<castlemist::granny::PoseXform>& world) {
    const float t = static_cast<float>(clip_time(seconds, rig.clip ? rig.clip->duration : 0.0f));
    castlemist::granny::composePose(rig.bones, rig.clip, t, world, rig.clip ? &rig.trackByName : nullptr);
}

void skin_matrix(const castlemist::granny::PoseBone& bone, const castlemist::granny::PoseXform& world, float m[16]) {
    static const float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    castlemist::granny::skinMatrix(bone, world, m);
    bool finite = true;
    for (int k = 0; k < 16; ++k) finite = finite && std::isfinite(m[k]);
    if (!finite) std::copy(kIdentity, kIdentity + 16, m);
}

void pose_palette(const PoseRig& rig, double seconds, std::vector<float>& palette) {
    const size_t n = rig.bones.size();
    palette.resize(n * 16);
    std::vector<castlemist::granny::PoseXform> world;
    pose_rig(rig, seconds, world);
    for (size_t b = 0; b < n; ++b) skin_matrix(rig.bones[b], world[b], palette.data() + b * 16);
}

} // namespace castlemist::render
