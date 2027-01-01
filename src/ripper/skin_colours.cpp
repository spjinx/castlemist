#include "castlemist/ripper/skin_colours.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <numeric>
#include <tuple>

#include "castlemist/character/resolver.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/see_through.h"
#include "castlemist/format/composite.h"
#include "castlemist/format/content_map.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/shader_dye.h"

namespace castlemist::ripper {

namespace {

constexpr int kSide = 96;          // the places looked at, as a picture of this side
constexpr size_t kMostColours = 8;
constexpr double kSame = 5, kFar = 18;   // skin_colour_distance(): the color itself, and too far to be it

auto look_key(const SkinPaint& p) { return std::tie(p.file, p.piece.token, p.piece.race); }

bool same_dyes(const std::vector<character::ManifestDye>& a, const std::vector<character::ManifestDye>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const auto& x, const auto& y) {
        return x.slot == y.slot && x.color_id == y.color_id && x.material == y.material;
    });
}

// One triangle's place among all, by its size.
struct Tri {
    const ModelMeshCPU* mesh;
    const ModelTextureCPU* texture;
    size_t first;
    bool holes;
    double end;   // the sizes up to and with this one
};

double size_of(const GVertex& a, const GVertex& b, const GVertex& c) {
    const double u[3] = {b.px - a.px, b.py - a.py, b.pz - a.pz}, v[3] = {c.px - a.px, c.py - a.py, c.pz - a.pz};
    return std::hypot(u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]) / 2;
}

double fraction(double x) { return x - std::floor(x); }

} // namespace

bool SkinPaint::same_look(const SkinPaint& o) const { return look_key(*this) == look_key(o) && same_dyes(dyes, o.dyes); }

std::vector<SkinPaint> skins_to_paint(const composite::Composite& comp) {
    std::vector<const composite::CompositeRace*> races;
    for (const composite::CompositeRace& r : comp.races)
        if (r.name == "HumanMale") races.insert(races.begin(), &r);
        else races.push_back(&r);
    const character::CmapAssetLookup assets;
    std::vector<SkinPaint> out;
    for (const auto& [id, facts] : cmap::skin_facts()) {
        SkinPaint p;
        p.skin = id;
        if (facts.type == cmap::SkinFacts::kArmor) {
            const cmap::ArmorSkinFacts* armor = cmap::armor_skin(id);
            if (!armor || !armor->token) continue;
            const composite::CompositeFileData* piece = nullptr;
            for (const composite::CompositeRace* r : races)
                if (const auto* fd = comp.piece(*r, armor->token); fd && fd->mesh_base) {
                    piece = fd;
                    p.piece = {r->name, armor->token, std::nullopt};
                    break;
                }
            if (!piece) continue;
            p.file = piece->mesh_base;
            std::array<DyeChoice, 4> own;
            for (size_t c = 0; c < 4; ++c)
                own[c] = {armor->default_dyes[c] ? armor->default_dyes[c] : kDyeRemover, static_cast<int>(piece->dye_flags >> (2 * c) & 3)};
            p.dyes = preview_dyes(own);
            std::erase_if(p.dyes, [&](const character::ManifestDye& d) { return !piece->offers_dye(static_cast<size_t>(d.slot)); });
        } else if (facts.type == cmap::SkinFacts::kBack || facts.type == cmap::SkinFacts::kWeapon) {
            if (facts.type == cmap::SkinFacts::kBack) {
                p.file = cmap::pick_back_model(cmap::back_models(id), "HumanMale");
                p.dyes = assets.back_dyes(id);
            }
            const std::vector<uint32_t>& files = cmap::resolve_all(cmap::CONTENT_TYPE_SKIN, id);
            if (!p.file && !files.empty()) p.file = files.front();
            if (!p.file) continue;
        } else {
            continue;
        }
        out.push_back(std::move(p));
    }
    const auto dyes_key = [](const SkinPaint& p) {
        std::array<uint32_t, 4> k{};
        for (const auto& d : p.dyes)
            if (d.slot >= 0 && d.slot < 4) k[static_cast<size_t>(d.slot)] = d.color_id;
        return k;
    };
    std::sort(out.begin(), out.end(), [&](const SkinPaint& a, const SkinPaint& b) {
        return std::tuple(look_key(a), dyes_key(a), a.skin) < std::tuple(look_key(b), dyes_key(b), b.skin);
    });
    return out;
}

std::vector<SkinColour> surface_colours(const ModelPreview& model) {
    std::vector<Tri> all;
    double sum = 0;
    const bool only_effects = std::all_of(model.materials.begin(), model.materials.end(), [](const ModelMaterialCPU& m) { return m.isEffect; });
    for (const ModelMeshCPU& mesh : model.meshes) {
        if (mesh.uvDiscarded || mesh.materialIndex >= model.materials.size()) continue;
        const ModelMaterialCPU& material = model.materials[mesh.materialIndex];
        if (material.overlay || (material.isEffect && !only_effects) || material.diffuseTex < 0 || static_cast<size_t>(material.diffuseTex) >= model.textures.size()) continue;
        const ModelTextureCPU& t = model.textures[static_cast<size_t>(material.diffuseTex)];
        if (t.width <= 0 || t.height <= 0 || t.rgba.size() < static_cast<size_t>(t.width) * static_cast<size_t>(t.height) * 4) continue;
        // On the armor atlas a clear place shows the body's skin.
        const bool holes = t.fmt == "baked diffuse" || (t.hasCutout && !material.neverCut);
        for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            const uint32_t* id = &mesh.indices[i];
            if (std::max({id[0], id[1], id[2]}) >= mesh.vertices.size()) continue;
            const double size = size_of(mesh.vertices[id[0]], mesh.vertices[id[1]], mesh.vertices[id[2]]);
            if (!(size > 0) || !std::isfinite(size)) continue;
            all.push_back({&mesh, &t, i, holes, sum += size});
        }
    }
    if (all.empty()) return {};
    // Places spread evenly over the surface; the same ones each time.
    std::vector<uint8_t> px(static_cast<size_t>(kSide) * kSide * 4, 0);
    auto tri = all.begin();
    for (int n = 0; n < kSide * kSide; ++n) {
        const double at = (n + 0.5) / (kSide * kSide) * sum;
        while (tri + 1 != all.end() && tri->end < at) ++tri;
        double a = fraction(0.5 + n * 0.7548776662466927), b = fraction(0.5 + n * 0.5698402909980532);
        if (a + b > 1) a = 1 - a, b = 1 - b;
        const uint32_t* id = &tri->mesh->indices[tri->first];
        const GVertex &p = tri->mesh->vertices[id[0]], &q = tri->mesh->vertices[id[1]], &r = tri->mesh->vertices[id[2]];
        const double u = p.u + a * (q.u - p.u) + b * (r.u - p.u), v = p.v + a * (q.v - p.v) + b * (r.v - p.v);
        if (!std::isfinite(u) || !std::isfinite(v)) continue;
        const ModelTextureCPU& t = *tri->texture;
        const int x = std::min(static_cast<int>(fraction(u) * t.width), t.width - 1), y = std::min(static_cast<int>(fraction(v) * t.height), t.height - 1);
        const uint8_t* from = &t.rgba[(static_cast<size_t>(y) * static_cast<size_t>(t.width) + static_cast<size_t>(x)) * 4];
        if (tri->holes && from[3] < 128) continue;
        uint8_t* to = &px[static_cast<size_t>(n) * 4];
        std::memcpy(to, from, 3);
        to[3] = 255;
    }
    std::vector<SkinColour> out;
    for (const colour::MainColour& c : colour::main_colours(px.data(), kSide, kSide, kMostColours))
        if (const auto share = static_cast<uint8_t>(std::lround(std::clamp(c.share, 0.0f, 1.0f) * 255)); share) out.push_back({c.rgb, share});
    std::stable_sort(out.begin(), out.end(), [](const SkinColour& x, const SkinColour& y) { return x.share > y.share; });
    return out;
}

// What the game's own shaders draw of the model in a plain light, as its pictures: on many weapons the picture itself is
// only a mask, and the shader has the colors. A material the CPU cannot run keeps its picture.
static void light_up(ModelPreview& model) {
    constexpr int kLitSide = 32;
    constexpr float kGain = 1.4f;   // a character's light is dimmer than the light of the game's icons
    const size_t n = std::min(model.materials.size(), model.gameMaterials.size());
    std::vector<ModelTextureCPU> lit(n);
    for (size_t i = 0; i < n; ++i) {
        ModelPreview part;
        for (const ModelMeshCPU& mesh : model.meshes)
            if (mesh.materialIndex == i && !mesh.uvDiscarded) {
                part.meshes.push_back(mesh);
                part.meshes.back().materialIndex = 0;
                part.meshes.back().morphs.clear();
            }
        if (part.meshes.empty()) continue;
        part.textures.swap(model.textures);
        castlemist::extract::LitSurface s;
        const bool ok = castlemist::extract::bake_lit(part, model.gameMaterials[i], 0, kLitSide, nullptr, nullptr, {}, s, false);
        part.textures.swap(model.textures);
        if (ok) lit[i] = std::move(s.lit);
    }
    for (size_t i = 0; i < n; ++i) {
        if (lit[i].width <= 0) continue;
        for (size_t p = 0; p < lit[i].rgba.size(); ++p)
            if (p % 4 != 3) lit[i].rgba[p] = static_cast<uint8_t>(std::min(255.0f, static_cast<float>(lit[i].rgba[p]) * kGain));
        lit[i].hasCutout = true;   // clear where the shader cuts
        model.materials[i].neverCut = false;
        model.materials[i].diffuseTex = static_cast<int>(model.textures.size());
        model.textures.push_back(std::move(lit[i]));
    }
}

SkinColours read_skin_colours(Gw2Dat& dat, const SkinPaint& what, MaterialBlendWords& words) {
    SkinColours out{what.skin, what.file, !what.dyes.empty(), {}};
    const bool armor = what.piece.token != 0;
    ModelLoadOptions opts;
    opts.resolveAnimImports = false;
    opts.bakeSurfaces = false;
    opts.clothMeshes = true;
    opts.wantGame = !armor;
    opts.blendWords = &words;
    opts.reducedTextures = true;
    const std::shared_ptr<ModelPreview> model = load_model_by_fileid(dat, what.file, opts);
    if (!model) return out;
    if (armor) {
        const uint32_t base = get_by_base_id(dat, what.file);
        if (!base) return out;
        PieceOf piece = what.piece;
        piece.colours_only = true;
        const auto atlas = build_part_preview(dat, base - 1, *model, what.dyes, std::nullopt, 0, piece);
        std::vector<uint32_t> later;
        if (atlas) apply_armor_preview(*model, *atlas, &later);
    } else {
        apply_manifest_dyes(*model, what.dyes);
        const std::vector<ModelMaterialCPU> plain = model->materials;
        light_up(*model);
        out.main = surface_colours(*model);
        if (!out.main.empty()) return out;
        model->materials = plain;   // nothing but glow: its pictures, then
    }
    out.main = surface_colours(*model);
    return out;
}

// ---- the file ------------------------------------------------------------------------------

namespace {
constexpr char kMagic[8] = {'C', 'M', 'S', 'K', 'I', 'N', 'C', '1'};
}

std::vector<uint8_t> pack_skin_colours(const std::vector<SkinColours>& all, const std::string& archive) {
    std::vector<uint8_t> out(kMagic, kMagic + sizeof kMagic);
    const auto put = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
    };
    put(static_cast<uint32_t>(archive.size()));
    out.insert(out.end(), archive.begin(), archive.end());
    put(static_cast<uint32_t>(all.size()));
    for (const SkinColours& s : all) {
        put(s.skin);
        put(s.file);
        const size_t n = std::min<size_t>(s.main.size(), 127);
        out.push_back(static_cast<uint8_t>(n | (s.dyed ? 128 : 0)));
        for (size_t i = 0; i < n; ++i) out.insert(out.end(), {s.main[i].rgb[0], s.main[i].rgb[1], s.main[i].rgb[2], s.main[i].share});
    }
    return out;
}

std::optional<std::vector<SkinColours>> unpack_skin_colours(std::span<const uint8_t> file, const std::string& archive) {
    size_t at = sizeof kMagic;
    if (file.size() < at || std::memcmp(file.data(), kMagic, at) != 0) return std::nullopt;
    const auto left = [&] { return file.size() - at; };
    const auto number = [&](uint32_t& v) {
        if (left() < 4) return false;
        v = file[at] | uint32_t{file[at + 1]} << 8 | uint32_t{file[at + 2]} << 16 | uint32_t{file[at + 3]} << 24;
        at += 4;
        return true;
    };
    uint32_t n = 0;
    if (!number(n) || n != archive.size() || left() < n || std::memcmp(&file[at], archive.data(), n) != 0) return std::nullopt;
    at += n;
    if (!number(n) || left() / 9 < n) return std::nullopt;
    std::vector<SkinColours> out(n);
    for (SkinColours& s : out) {
        if (!number(s.skin) || !number(s.file) || !left()) return std::nullopt;
        const size_t colours = file[at] & 127;
        s.dyed = (file[at++] & 128) != 0;
        if (left() < colours * 4) return std::nullopt;
        for (size_t i = 0; i < colours; ++i, at += 4) s.main.push_back({{file[at], file[at + 1], file[at + 2]}, file[at + 3]});
    }
    return left() ? std::nullopt : std::optional(std::move(out));
}

// ---- finding -------------------------------------------------------------------------------

double skin_colour_distance(const colour::Lab& x, const colour::Lab& y) {
    const double off = (x.l - y.l) / 4;
    return colour::difference({(x.l + y.l) / 2 + off, x.a, x.b}, {(x.l + y.l) / 2 - off, y.a, y.b});
}

std::vector<SkinMatch> skins_in_colour(const std::vector<SkinColours>& all, colour::Rgb8 want) {
    const colour::Lab to = colour::to_lab(want);
    std::vector<SkinMatch> out;
    for (size_t i = 0; i < all.size(); ++i) {
        SkinMatch m{i, 0, 1e9};
        for (const SkinColour& c : all[i].main) {
            const double apart = skin_colour_distance(colour::to_lab(c.rgb), to);
            m.apart = std::min(m.apart, apart);
            m.share += c.share / 255.0 * std::clamp((kFar - apart) / (kFar - kSame), 0.0, 1.0);
        }
        if (m.share >= 0.05) out.push_back(m);
    }
    std::stable_sort(out.begin(), out.end(), [](const SkinMatch& a, const SkinMatch& b) { return a.share > b.share; });
    return out;
}

} // namespace castlemist::ripper
