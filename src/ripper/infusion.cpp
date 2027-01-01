#include "castlemist/ripper/infusion.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <tuple>

#include "castlemist/extract/material_edit.h"
#include "castlemist/extract/see_through.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/format/struct_template.h"
#include "internal.h"

namespace castlemist::ripper {
namespace {

using infusion::Applied;
using infusion::Op;
using Key = std::pair<const infusion::Swap*, const infusion::Tint*>;

const std::array<float, 256>& to_light() {
    static const std::array<float, 256> k = [] {
        std::array<float, 256> t{};
        for (size_t i = 0; i < 256; ++i) {
            const float v = float(i) / 255;
            t[i] = v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
        }
        return t;
    }();
    return k;
}

uint8_t byte(float v) { return static_cast<uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255)); }

/// A picture being painted: the colours and what glows.
struct Paint {
    ImageRgba base, glow;
    bool glows = false;
};

ImageRgba resized(ImageRgba im, int w, int h) {
    if (im.w == w && im.h == h) return im;
    ImageRgba out{w, h, std::vector<uint8_t>(static_cast<size_t>(w) * static_cast<size_t>(h) * 4, 0)};
    if (im.w <= 0 || im.h <= 0) return out;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t from = (static_cast<size_t>(int64_t(y) * im.h / h) * static_cast<size_t>(im.w) + static_cast<size_t>(int64_t(x) * im.w / w)) * 4;
            std::copy_n(&im.px[from], 4, &out.px[(static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4]);
        }
    return out;
}

/// @p on and up to @p times texels around it that nobody else has (@p taken): filtering at a mesh's
/// edge must read its own colour.
void grow(std::vector<uint8_t>& on, const std::vector<uint8_t>& taken, int w, int h, int times) {
    for (int step = 0; step < times; ++step) {
        const std::vector<uint8_t> was = on;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const size_t i = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
                if (was[i] || taken[i]) continue;
                on[i] = (x && was[i - 1]) || (x + 1 < w && was[i + 1]) || (y && was[i - static_cast<size_t>(w)]) ||
                        (y + 1 < h && was[i + static_cast<size_t>(w)]);
            }
    }
}

bool worn_on_body(const ModelMeshCPU& mesh) { return mesh.meshName != "Backpack" && !mesh.meshName.starts_with("Weapon"); }

/// The least alpha the game's shaders do not cut away (a quarter).
constexpr uint8_t kSolid = 66;

struct Wearer {
    ModelPreview& model;
    Gw2Dat& dat;
    const InfusionWear& wear;
    InfusionResult& done;
    std::shared_ptr<const nlohmann::json> tpl = castlemist::tpl::get_or_auto_load();
    std::map<uint32_t, ModelTextureCPU> decoded;

    bool stopped() const { return wear.stop && wear.stop(); }

    /// The swap's own material, its files' textures in @p into.
    std::optional<GameMaterial> swapped(const Key& key, uint64_t token, ModelPreview& into) {
        if (!tpl) return std::nullopt;
        castlemist::model::Material m;
        m.token = token;
        infusion::apply(m, {key.first, nullptr});   // its colour goes on after, as numbers
        GameMaterial g = castlemist::extract::rebuild_game_material(dat, *tpl, {}, &m, {},
                                                                    castlemist::extract::model_texture_lookup(dat, into, &decoded), nullptr);
        if (!g.ok) return std::nullopt;
        return g;
    }

    /// Draws the pattern of @p key over @p p where @p meshes show it.
    /// @p picture: the texture @p p was made of.
    void pattern(const Key& key, const std::vector<size_t>& meshes, int picture, int normal, uint8_t uv, Paint& p, const std::vector<uint8_t>& may) {
        ModelPreview part;
        for (size_t mi : meshes) {
            part.meshes.push_back(model.meshes[mi]);
            part.meshes.back().materialIndex = 0;
            part.meshes.back().morphs.clear();
        }
        const std::optional<GameMaterial> g = swapped(key, model.meshes[meshes.front()].materialToken, part);
        castlemist::extract::LitSurface s;
        ModelTextureCPU d;
        d.width = p.base.w;
        d.height = p.base.h;
        d.rgba = p.base.px;
        if (wear.alpha)
            if (const auto a = wear.alpha->find(picture); a != wear.alpha->end() && a->second.size() * 4 == d.rgba.size())
                for (size_t i = 0; i < a->second.size(); ++i) {
                    uint8_t& own = d.rgba[i * 4 + 3];   // no new holes: only what is cut already is
                    if (own) own = std::max(a->second[i], kSolid);
                }
        const ModelTextureCPU* n = normal >= 0 && static_cast<size_t>(normal) < model.textures.size() ? &model.textures[static_cast<size_t>(normal)] : nullptr;
        if (!g || !castlemist::extract::bake_lit(part, *g, uv, p.base.w, &d, n, wear.stop, s, !wear.preview) || s.lit.width != p.base.w || s.lit.height != p.base.h) {
            done.failed = done.failed || !stopped();
            return;
        }
        done.pattern = true;
        done.turning = done.turning || s.turns;
        const auto moves = [](const GameShaderUniform& u) { return u.name == "Time"; };
        done.moving = done.moving || std::any_of(g->psUniforms.begin(), g->psUniforms.end(), moves) ||
                      std::any_of(g->vsUniforms.begin(), g->vsUniforms.end(), moves);
        for (size_t i = 0; i < s.lit.rgba.size(); i += 4) {
            if (!may[i / 4] || !s.lit.rgba[i + 3]) continue;   // the part's own cut stays
            for (size_t c = i; c < i + 3; ++c) {
                const uint8_t lit = s.lit.rgba[c], dark = wear.preview ? uint8_t{0} : std::min(s.dark.rgba[c], lit);
                p.base.px[c] = without_glow(lit, dark);
                p.glow.px[c] = dark;
                p.glows = p.glows || dark > 2;
            }
        }
    }

    void tint(const infusion::Tint& t, Paint& p, const std::vector<uint8_t>& may) {
        if (t.op == Op::Rim) {
            done.edge_light = true;
            return;
        }
        for (size_t i = 0; i < p.base.px.size(); i += 4) {
            if (!may[i / 4]) continue;
            if (wear.preview) {   // one picture: the numbers as the shader adds them
                const std::array<float, 4> c = infusion::fxclr(t.op, t.argb);
                for (size_t k = 0; k < 3; ++k) {
                    const float b = float(p.base.px[i + k]) / 255;
                    p.base.px[i + k] = byte(t.op == Op::Mod2x ? 2 * b * c[k] : t.op == Op::Add ? b + c[k]
                                            : t.op == Op::Blend ? b + (c[k] - b) * c[3] : b);
                }
                continue;
            }
            const InfusedPixel q = infuse_pixel(&p.base.px[i], &p.glow.px[i], t.op, t.argb);
            std::copy_n(q.base, 3, &p.base.px[i]);
            std::copy_n(q.glow, 3, &p.glow.px[i]);
            p.glows = p.glows || std::max({q.glow[0], q.glow[1], q.glow[2]}) > 2;
        }
    }

    void run();
    void game_shaders(const std::map<uint32_t, Key>& key_of);
};

// The view's own shaders: the same material the client would make, on the same atlas.
void Wearer::game_shaders(const std::map<uint32_t, Key>& key_of) {
    if (!tpl) return;
    for (const auto& [index, key] : key_of) {
        if (index >= model.gameMaterials.size()) continue;
        const GameMaterial was = model.gameMaterials[index];
        if (!was.source) continue;
        castlemist::model::Material m = *was.source;
        if (const uint64_t effect = infusion::apply(m, {key.first, key.second})) m.token = effect;
        GameMaterial g = castlemist::extract::rebuild_game_material(dat, *tpl, was, &m, {},
                                                                    castlemist::extract::model_texture_lookup(dat, model, &decoded), nullptr);
        if (!g.ok) continue;
        for (GameSamplerCPU& s : g.samplers) {   // the character's atlas, where the material read it
            if (s.glowMask)
                for (const GameSamplerCPU& old : was.samplers)
                    if (old.glowMask && old.gameTex >= 0) s.gameTex = old.gameTex, s.global = 0;
            if (!s.atlas) continue;
            const char* role = s.atlas == 1 ? "diffuse" : "normal";
            for (const GameSamplerCPU& old : was.samplers)
                if (old.role == role && !old.fileId && old.gameTex >= 0) {
                    s.gameTex = old.gameTex;
                    s.global = 0;
                    s.atlas = 0;
                    break;
                }
        }
        g.source = was.source;   // the file's own, as every other's
        model.gameMaterials[index] = std::move(g);
    }
}

void Wearer::run() {
    std::vector<Key> keys(model.meshes.size());
    std::map<uint32_t, Key> key_of;   // preview: each material is one token's
    for (size_t mi = 0; mi < model.meshes.size(); ++mi) {
        const ModelMeshCPU& mesh = model.meshes[mi];
        if (!worn_on_body(mesh) || mesh.materialIndex >= model.materials.size()) continue;
        const Applied a = infusion::applied_to(*wear.effects, mesh.materialToken);
        if (!a) continue;
        keys[mi] = {a.swap, a.tint};
        key_of[mesh.materialIndex] = keys[mi];
        ++done.meshes;
    }
    if (!done.meshes) return;

    // The meshes by the picture they show, and there by what happens to them.
    using Picture = std::pair<int, uint8_t>;
    std::map<Picture, std::map<Key, std::vector<size_t>>> pictures;
    for (size_t mi = 0; mi < model.meshes.size(); ++mi) {
        if (model.meshes[mi].materialIndex >= model.materials.size()) continue;
        const ModelMaterialCPU& mat = model.materials[model.meshes[mi].materialIndex];
        if (mat.diffuseTex >= 0 && static_cast<size_t>(mat.diffuseTex) < model.textures.size())
            pictures[{mat.diffuseTex, mat.diffuseUv}][keys[mi]].push_back(mi);
    }
    std::map<uint32_t, std::set<Key>> uses;   // material -> what happens to its meshes
    for (size_t mi = 0; mi < model.meshes.size(); ++mi) uses[model.meshes[mi].materialIndex].insert(keys[mi]);
    const Key plain{};
    for (const auto& [picture, groups] : pictures) {
        if (stopped()) return;
        if (groups.size() == 1 && groups.begin()->first == plain) continue;
        const ImageRgba from = detail::to_image(model.textures[static_cast<size_t>(picture.first)]);
        const size_t texels = static_cast<size_t>(from.w) * static_cast<size_t>(from.h);
        if (!texels || from.px.size() < texels * 4) continue;

        // Do two groups show the same texel? Then each gets a picture of its own.
        std::map<Key, std::vector<uint8_t>> covers;
        std::vector<uint8_t> times(texels, 0);
        bool apart = picture.second == 0;
        for (const auto& [key, meshes] : groups) {
            ModelPreview shown;
            if (picture.second == 0)
                for (size_t mi : meshes) shown.meshes.push_back(model.meshes[mi]);
            std::vector<uint8_t>& on = covers[key];
            on = detail::uv_coverage(shown, from.w, from.h, true);
            size_t shared = 0, mine = 0;
            for (size_t i = 0; i < texels; ++i) {
                mine += on[i] != 0;
                shared += on[i] && times[i];
                times[i] = times[i] || on[i];
            }
            if (shared * 50 > mine) apart = false;   // more than the seams
        }
        if (groups.size() == 1) apart = true;

        // The materials on this picture, by the glow they have.
        std::map<Key, std::map<uint32_t, uint32_t>> own;   // not apart: a group's copy of a material
        std::map<std::tuple<int, Key>, std::pair<int, int>> made;   // glow, group -> the new pictures
        std::set<uint32_t> finished;
        const size_t before = model.materials.size();
        for (const auto& [key, meshes] : groups) {
            if (!apart && key == plain) continue;
            for (size_t mi : meshes) {
                uint32_t& use = model.meshes[mi].materialIndex;
                if (use >= before || finished.count(use)) continue;
                const uint32_t was = use;
                const ModelMaterialCPU mat = model.materials[was];
                const bool split = !apart && uses[was].size() > 1;
                if (split) {
                    const auto [it, fresh] = own[key].try_emplace(was, 0);
                    if (fresh) {
                        ModelMaterialCPU copy = mat;
                        it->second = copy.index = static_cast<uint32_t>(model.materials.size());
                        copy.materialName += "Infusion" + std::to_string(own.size());
                        model.materials.push_back(std::move(copy));
                        if (!model.gameMaterials.empty() && was < model.gameMaterials.size()) {
                            GameMaterial g = model.gameMaterials[was];
                            g.index = it->second;
                            model.gameMaterials.resize(model.materials.size());
                            model.gameMaterials.back() = std::move(g);
                            key_of[it->second] = key;
                        }
                    }
                    use = it->second;
                    if (!fresh) continue;
                }
                const auto [slot, fresh] = made.try_emplace({mat.emissiveTex, apart ? plain : key}, std::pair{-1, -1});
                if (fresh) {
                    Paint p{from, ImageRgba{from.w, from.h, std::vector<uint8_t>(texels * 4, 0)}, false};
                    const bool lit = mat.emissiveTex >= 0 && static_cast<size_t>(mat.emissiveTex) < model.textures.size();
                    if (lit && !wear.preview) p.glow = resized(detail::to_image(model.textures[static_cast<size_t>(mat.emissiveTex)]), from.w, from.h);
                    for (const auto& [k, with] : groups) {
                        if (k == plain || (!apart && k != key)) continue;
                        std::vector<uint8_t> may(texels, 1);
                        if (groups.size() > 1 && apart) {
                            may = covers[k];
                            std::vector<uint8_t> taken(texels, 0);
                            for (const auto& [other, on] : covers)
                                if (other != k)
                                    for (size_t i = 0; i < texels; ++i) taken[i] = taken[i] || on[i];
                            grow(may, taken, from.w, from.h, 6);
                        }
                        if (k.first) pattern(k, with, picture.first, mat.normalTex, picture.second, p, may);
                        if (k.second) tint(*k.second, p, may);
                    }
                    for (size_t i = 3; i < p.glow.px.size(); i += 4) p.glow.px[i] = 255;
                    slot->second.first = detail::add_texture(model, p.base, 0, false);
                    slot->second.second = lit && wear.preview ? mat.emissiveTex
                                          : lit || p.glows    ? detail::add_texture(model, p.glow, 0, false)
                                                              : -1;
                }
                ModelMaterialCPU& to = model.materials[use];
                to.diffuseTex = slot->second.first;
                to.emissiveTex = slot->second.second;
                if (key.second && key.second->op != Op::Rim && to.surfaceTex >= 0 && static_cast<size_t>(to.surfaceTex) < model.textures.size()) {
                    Paint veil{detail::to_image(model.textures[static_cast<size_t>(to.surfaceTex)]), {}, false};
                    veil.glow = ImageRgba{veil.base.w, veil.base.h, std::vector<uint8_t>(veil.base.px.size(), 0)};
                    const std::vector<uint8_t> all(veil.base.px.size() / 4, 1);
                    tint(*key.second, veil, all);
                    to.surfaceTex = detail::add_texture(model, veil.base, 0, false);
                }
                if (!split) finished.insert(was);
            }
        }
    }
    if (wear.preview) game_shaders(key_of);
}

std::string quoted(const std::string& name) { return name.empty() ? std::string("The infusion") : name; }

}  // namespace

uint8_t without_glow(uint8_t lit, uint8_t glow) {
    const auto& light = to_light();
    const float v = std::max(light[lit] - light[glow], 0.0f);
    return byte(v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - 0.055f);
}

InfusedPixel infuse_pixel(const uint8_t base[3], const uint8_t glow[3], Op op, uint32_t argb) {
    const std::array<float, 4> c = infusion::fxclr(op, argb);
    InfusedPixel out{};
    for (size_t k = 0; k < 3; ++k) {
        const float b = float(base[k]) / 255, g = float(glow[k]) / 255;
        switch (op) {
        case Op::Mod2x:
            out.base[k] = byte(2 * b * c[k]);
            out.glow[k] = byte(2 * g * c[k]);
            break;
        case Op::Blend: {
            const uint8_t dark = byte(g + (c[k] - g) * c[3]);
            out.glow[k] = dark;
            out.base[k] = without_glow(std::max(byte(b + (c[k] - b) * c[3]), dark), dark);
            break;
        }
        case Op::Add: {
            const uint8_t dark = byte(g + c[k]);
            out.glow[k] = dark;
            out.base[k] = without_glow(std::max(byte(b + c[k]), dark), dark);
            break;
        }
        default:
            out.base[k] = base[k];
            out.glow[k] = glow[k];
        }
    }
    return out;
}

GameAlpha::mapped_type alpha_of(const ImageRgba& image) {
    GameAlpha::mapped_type out(image.px.size() / 4);
    for (size_t i = 0; i < out.size(); ++i) out[i] = image.px[i * 4 + 3];
    return out;
}

InfusionResult wear_infusion(ModelPreview& model, Gw2Dat& dat, const InfusionWear& wear) {
    InfusionResult done;
    if (!wear.effects || !wear.effects->on_surface()) return done;
    Wearer w{model, dat, wear, done};
    w.run();
    return done;
}

void show_worn_infusion(character::CharacterManifest& m, const std::vector<uint32_t>& worn, Gw2Dat& dat) {
    if (worn.empty()) return;
    const auto table = infusion::table_of(dat);
    const infusion::Infusion* i = table ? table->shown(worn, infusion::race_index(m.race), m.gender == "Male") : nullptr;
    if (!i) return;
    m.infusion = i->item;
    if (const auto names = cmap::text_names())
        m.infusion_name = infusion::shared_name(*i, [&](uint32_t id) { return names->name(cmap::CONTENT_TYPE_ITEM, id); });
}

std::string show_worn_infusion(character::CharacterManifest& m, const std::vector<uint32_t>& worn, const std::string& dat_path) {
    if (worn.empty() || dat_path.empty()) return {};
    try {
        Gw2Dat dat;
        load_dat_file(dat, dat_path);
        show_worn_infusion(m, worn, dat);
    } catch (const std::exception& e) {
        return e.what();
    }
    return {};
}

std::vector<std::string> infusion_notes(const std::string& name, const infusion::Effects& e, const InfusionResult& done) {
    static const uint64_t kEyes[] = {castlemist::model::tokenizeBoneName("eyel"), castlemist::model::tokenizeBoneName("eyer")};
    std::vector<std::string> out;
    const std::string who = quoted(name);
    if (e.empty()) {
        out.push_back(who + " does not change this race.");
        return out;
    }
    bool eyes = false, around = false;
    for (const infusion::Attached& a : e.attached)
        (std::find(std::begin(kEyes), std::end(kEyes), a.at) != std::end(kEyes) ? eyes : around) = true;
    if (!e.on_surface()) {
        out.push_back(who + " only adds " + (around ? "an effect around the body" : "glowing eyes") +
                      ". That cannot be put in the file, so the character looks as it does without it.");
        return out;
    }
    if (done.failed) out.push_back(who + ": its pattern could not be drawn, so it is not in the file.");
    if (done.pattern && done.moving) out.push_back(who + ": its pattern moves in the game. In the file it stands still.");
    if (done.pattern && done.turning)
        out.push_back(who + ": its glow changes with where you look from. In the file it is the same from every side.");
    if (done.edge_light)
        out.push_back(who + ": the light along the edges is not in the file. In the game it depends on where you look from.");
    if (around && eyes) out.push_back(who + ": the effect around the body and the glow of the eyes are not in the file.");
    else if (around) out.push_back(who + ": the effect around the body is not in the file.");
    else if (eyes) out.push_back(who + ": the glow of the eyes is not in the file.");
    return out;
}

} // namespace castlemist::ripper
