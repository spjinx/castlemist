/// @file
/// @brief Reads the armor that lives (castlemist/ripper/worn_live.h).

#include "castlemist/ripper/worn_live.h"

#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/material_edit.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/extract/shader_recipe.h"
#include "castlemist/extract/trail.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2model.hpp"
#include "internal.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace castlemist::ripper {

namespace ex = castlemist::extract;
namespace cm = castlemist::model;
namespace gr = castlemist::granny;

const std::vector<cmap::ArmorEffect>& piece_effects(uint32_t skin_id, uint64_t token) {
    return skin_id ? cmap::armor_effects(skin_id) : cmap::armor_effects_of(token);
}

uint32_t role_file(const composite::CompositeRace& race, const composite::CompositeRace* shared, uint64_t role) {
    if (!role) return 0;
    for (const composite::CompositeRace* r : {&race, shared}) {
        if (!r) continue;
        for (const composite::AnimOverride& a : r->anim_overrides)
            if (a.anim_role == role && a.file_id) return a.file_id;
    }
    return 0;
}

std::vector<std::string> own_bones(const std::vector<std::string>& piece, const std::vector<std::string>& body) {
    const std::set<std::string> has(body.begin(), body.end());
    std::vector<std::string> out;
    for (const std::string& b : piece)
        if (!has.count(b) && std::find(out.begin(), out.end(), b) == out.end()) out.push_back(b);
    return out;
}

const WornReader::Role& WornReader::role(uint32_t file) {
    const auto [it, fresh] = roles_.try_emplace(file);
    if (!fresh) return it->second;
    const auto tpl = castlemist::tpl::get_or_auto_load();
    if (!tpl) return it->second;
    const ex::AnimReadFile read = ex::anim_file_reader(dat_);
    const std::vector<uint8_t> bytes = read(file);
    if (bytes.empty()) return it->second;
    std::vector<uint64_t> names;
    try {
        for (const cm::AnimClip& c : cm::Extractor(bytes, *tpl).extract().anim.clips) names.push_back(c.token);
    } catch (const std::exception&) {
        return it->second;
    }
    // Three hats name the body's own files besides, with 1,300 clips that move no bone of theirs: these names alone.
    const uint64_t combat = cm::tokenizeBoneName("combat");
    for (const uint64_t n : {cm::tokenizeBoneName("idle"), combat, combat | ex::kClipStart, combat | ex::kClipLoop, combat | ex::kClipEnd,
                             cm::tokenizeBoneName("zeropose")})
        if (std::find(names.begin(), names.end(), n) == names.end()) names.push_back(n);
    ModelPreview decoded;
    ex::set_preview_clips(decoded, ex::fetch_anim_clips(bytes, *tpl, read, names).clips);
    it->second = {std::move(decoded.animClips), std::move(decoded.animClipTokens)};
    return it->second;
}

ex::WornMotion WornReader::motion(const std::string& piece, uint64_t role_name, uint32_t file, std::vector<std::string> bones) {
    ex::WornMotion out;
    out.piece = piece;
    out.role = role_name;
    out.file = file;
    out.bones = std::move(bones);
    if (!file || out.bones.empty()) return out;
    const std::set<std::string> own(out.bones.begin(), out.bones.end());
    const Role& from = role(file);
    bool moves = false;
    for (size_t i = 0; i < from.clips.size() && i < from.tokens.size(); ++i) {
        gr::Anim clip = from.clips[i];
        std::erase_if(clip.tracks, [&](const gr::Track& t) { return !own.count(t.name); });
        clip.vectorTracks.clear();
        clip.shapeTracks.clear();
        clip.springTracks.clear();
        moves |= !clip.tracks.empty();
        out.clips.push_back(std::move(clip));
        out.tokens.push_back(from.tokens[i]);
    }
    if (!moves) {
        out.clips.clear();
        out.tokens.clear();
    }
    return out;
}

namespace {

/// Particles whose shader takes the red of their colour for the opacity, where no law of it was measured: what the
/// sprites of both views draw as that.
void opacity_from_red(ModelPreview& m) {
    for (const ParticleCloudCPU& cloud : m.clouds) {
        if (cloud.materialIndex >= m.materials.size()) continue;
        const ModelMaterialCPU& mat = m.materials[cloud.materialIndex];
        if (mat.spriteLaw.known || !mat.recipe || !mat.recipe->alpha.redIsOpacity) continue;   // the law says it itself
        for (const uint32_t i : cloud.emitterIndices)
            if (i < m.emitters.size())
                for (auto* colours : {&m.emitters[i].colorBegin, &m.emitters[i].colorEnd})
                    for (float* c : {(*colours)[0], (*colours)[1]}) {
                        c[3] *= c[0];
                        c[0] = c[1] = c[2] = 1;
                    }
    }
}

} // namespace

std::shared_ptr<const ModelPreview> WornReader::model(uint32_t file) {
    const auto [it, fresh] = models_.try_emplace(file);
    if (!fresh) return it->second;
    if (std::optional<ModelPreview> m = detail::load_model(dat_, file)) {
        if (!game_materials_) m->gameMaterials.clear();
        opacity_from_red(*m);
        it->second = std::make_shared<const ModelPreview>(std::move(*m));
    }
    return it->second;
}

std::array<float, 4> glow_value(uint32_t argb) {
    const auto part = [&](int shift) { return static_cast<float>((argb >> shift) & 0xff) / 255.0f; };
    return {part(16), part(8), part(0), part(24)};
}

namespace {

const ModelTextureCPU* dye_mask(const ModelPreview& m, const ModelMaterialCPU& mat) {
    for (const auto& e : mat.extraTextures)
        if (e.role == "dyemask" && e.texIndex >= 0 && static_cast<size_t>(e.texIndex) < m.textures.size()) return &m.textures[static_cast<size_t>(e.texIndex)];
    return nullptr;
}

/// How much of each dye channel a picture of the mask has, where the sprite shows.
std::array<float, 4> mask_share(const ModelTextureCPU& mask, const ModelTextureCPU* sprite) {
    std::array<double, 4> sum{};
    double all = 0;
    for (int y = 0; y < mask.height; ++y)
        for (int x = 0; x < mask.width; ++x) {
            const size_t at = (static_cast<size_t>(y) * static_cast<size_t>(mask.width) + static_cast<size_t>(x)) * 4;
            if (at + 4 > mask.rgba.size()) continue;
            double seen = 1;
            if (sprite && sprite->width > 0 && sprite->height > 0) {
                const size_t sx = static_cast<size_t>(x * sprite->width / mask.width), sy = static_cast<size_t>(y * sprite->height / mask.height);
                const size_t s = (sy * static_cast<size_t>(sprite->width) + sx) * 4;
                if (s + 4 <= sprite->rgba.size()) seen = (sprite->rgba[s] + sprite->rgba[s + 1] + sprite->rgba[s + 2]) / 765.0 + 1e-4;
            }
            for (size_t c = 0; c < 4; ++c) sum[c] += seen * mask.rgba[at + c] / 255.0;
            all += seen;
        }
    std::array<float, 4> out{};
    if (all > 0)
        for (size_t c = 0; c < 4; ++c) out[c] = static_cast<float>(sum[c] / all);
    return out;
}

/// The colour @p rgb in the dyes: channels 1 and 2 dye it, 3 and 4 what those two made of it.
void dye_colour(float* rgb, const std::array<float, 4>& share, const ShaderUniforms& dyes) {
    float from[3] = {rgb[0], rgb[1], rgb[2]};
    for (size_t ch = 0; ch < 4; ++ch) {
        if (ch == 2) std::copy(rgb, rgb + 3, from);
        for (size_t i = 0; i < 3; ++i) {
            const auto row = dyes.find(kDyeUniforms[ch][i]);
            if (row == dyes.end()) continue;
            const auto& r = row->second;
            rgb[i] += (r[0] * from[0] + r[1] * from[1] + r[2] * from[2] + r[3] - rgb[i]) * share[ch];
        }
    }
    for (int i = 0; i < 3; ++i) rgb[i] = std::clamp(rgb[i], 0.0f, 1.0f);
}

const std::array<float, 4>* constant(const ModelMaterialCPU& m, const char* name) {
    for (const auto& [n, v] : m.namedConstantVectors)
        if (n == name) return &v;
    return nullptr;
}

} // namespace

bool takes_dyes(const ModelPreview& effect) {
    return std::any_of(effect.materials.begin(), effect.materials.end(), [&](const ModelMaterialCPU& m) { return dye_mask(effect, m) != nullptr; });
}

uint64_t dyes_key(const ShaderUniforms& dyes) {
    uint64_t h = 1469598103934665603ull;
    for (const auto& [name, row] : dyes)
        for (const float v : row) h = (h ^ static_cast<uint64_t>(static_cast<int64_t>(std::lround(v * 4096)))) * 1099511628211ull;
    return h ? h : 1;
}

ModelPreview dyed_effect(const ModelPreview& effect, const ShaderUniforms& dyes) {
    ModelPreview out = effect;
    // Its sheets, whose shader dyes them under names of their own; the sprites below.
    static constexpr const char* kSheetDyes[4][3] = {{"hsarmra", "hsarmrb", "hsarmrc"}, {"hsarmrd", "hsarmre", "hsarmrf"},
                                                     {"hsarmrg", "hsarmrh", "hsarmri"}, {"hsarmrl", "hsarmrm", "hsarmrn"}};
    for (GameMaterial& g : out.gameMaterials)
        for (size_t ch = 0; ch < 4; ++ch)
            for (size_t row = 0; row < 3; ++row)
                if (const auto dye = dyes.find(kDyeUniforms[ch][row]); dye != dyes.end()) ex::set_material_uniform(g, kSheetDyes[ch][row], dye->second);
    for (const ParticleCloudCPU& cloud : effect.clouds) {
        if (cloud.materialIndex >= effect.materials.size()) continue;
        const ModelMaterialCPU& mat = effect.materials[cloud.materialIndex];
        const ModelTextureCPU* mask = dye_mask(effect, mat);
        if (!mask) continue;
        const bool has_sprite = mat.diffuseTex >= 0 && static_cast<size_t>(mat.diffuseTex) < effect.textures.size();
        out.materials[cloud.materialIndex].spriteLaw = {};   // measured with the mask as white: these colours are the dyed ones
        const std::array<float, 4> share = mask_share(*mask, has_sprite ? &effect.textures[static_cast<size_t>(mat.diffuseTex)] : nullptr);
        const std::array<float, 4>*start = constant(mat, "startcl"), *end = constant(mat, "endcl");
        for (const uint32_t i : cloud.emitterIndices) {
            if (i >= out.emitters.size()) continue;
            ParticleEmitterCPU& e = out.emitters[i];
            for (auto* colours : {&e.colorBegin, &e.colorEnd})
                for (float* c : {(*colours)[0], (*colours)[1]}) {
                    if (start && end)
                        for (size_t k = 0; k < 3; ++k) c[k] = 0.5f * ((*start)[k] + (*end)[k]);
                    dye_colour(c, share, dyes);
                }
        }
    }
    return out;
}

void WornReader::effects(const std::string& piece, const std::vector<cmap::ArmorEffect>& effects,
                         const std::vector<std::string>& body, const ShaderUniforms& dyes, ex::WornLive& out) {
    using Rule = cmap::ArmorEffect;
    const cmap::ArmorEffect *calm = nullptr, *fight = nullptr;
    for (const cmap::ArmorEffect& e : effects) {
        if (!e.file) {
            if (!(e.when & Rule::kInCombat)) calm = &e;
            if (!(e.when & Rule::kOutOfCombat)) fight = &e;
            continue;
        }
        ex::WornEffect w;
        w.model = model(e.file);
        if (!w.model) continue;
        if (takes_dyes(*w.model)) {
            w.dyed = dyes_key(dyes);
            std::shared_ptr<const ModelPreview>& made = dyed_[{e.file, w.dyed}];
            if (!made) made = std::make_shared<const ModelPreview>(dyed_effect(*w.model, dyes));
            w.model = made;
        }
        w.piece = piece;
        w.file = e.file;
        w.at = e.at;
        w.clip = e.clip;
        w.when = e.when;
        w.scale = e.scale > 0 && std::isfinite(e.scale) ? e.scale : 1.0f;
        w.speed = e.speed > 0 && std::isfinite(e.speed) ? e.speed : 1.0f;
        if (const int bone = ex::effect_bone(body, e.at); bone >= 0) w.bone = body[static_cast<size_t>(bone)];
        w.clips = ex::clip_parts(w.model->animClipTokens, e.clip);
        for (const int c : w.clips) w.lengths.push_back(w.model->animClips[static_cast<size_t>(c)].duration);
        w.tail = ex::effect_tail(*w.model);
        out.effects.push_back(std::move(w));
    }
    if (calm || fight) {
        ex::WornGlow g;
        g.piece = piece;
        g.calm = glow_value((calm ? calm : fight)->glow);
        g.fight = glow_value((fight ? fight : calm)->glow);
        out.glows.push_back(std::move(g));
    }
}

namespace {

/// One of @p race_key ("CharrFemale") shows it.
bool shows_on(const cmap::ShownEffect& s, const std::string& race_key) {
    static const std::pair<const char*, uint8_t> kRaces[] = {{"Asura", cmap::ShownEffect::kAsura}, {"Charr", cmap::ShownEffect::kCharr},
                                                             {"Human", cmap::ShownEffect::kHuman}, {"Norn", cmap::ShownEffect::kNorn},
                                                             {"Sylvari", cmap::ShownEffect::kSylvari}};
    uint8_t race = 0x1f;
    for (const auto& [name, bit] : kRaces)
        if (race_key.starts_with(name)) race = bit;
    return (s.races & race) && (s.sexes & (race_key.ends_with("Female") ? 2 : 1));
}

}  // namespace

std::vector<ex::WornSound> WornReader::sounds(const std::vector<cmap::ShownSound>& sounds, const std::string& race_key) {
    std::vector<ex::WornSound> out;
    for (const cmap::ShownSound& s : sounds) {
        if (!shows_on(s.by, race_key)) continue;
        ex::WornSound w;
        w.script = s.script;
        w.cues = s.cues;
        w.held = !(s.by.shows.when & cmap::ArmorEffect::kOnce);
        w.length = w.held ? 0 : s.by.length_ms / 1000.0;
        w.pause = s.by.pause_ms / 1000.0;
        w.delay = s.delay_ms / 1000.0;
        w.speed = s.by.shows.speed > 0 ? s.by.shows.speed : 1.0f;
        if (const auto m = s.by.shows.file ? model(s.by.shows.file) : nullptr)
            for (const int c : ex::clip_parts(m->animClipTokens, s.by.shows.clip)) {
                w.clips.push_back(m->animClipTokens[static_cast<size_t>(c)]);
                w.lengths.push_back(m->animClips[static_cast<size_t>(c)].duration);
            }
        out.push_back(std::move(w));
    }
    return out;
}

void WornReader::shown(const std::string& piece, ex::WornEffect::By by, const std::vector<cmap::ShownEffect>& effects,
                       const std::string& race_key, const std::vector<std::string>& body, ex::WornLive& out) {
    for (const cmap::ShownEffect& s : effects) {
        if (!shows_on(s, race_key)) continue;
        const size_t before = out.effects.size();
        this->effects(piece, {s.shows}, body, {}, out);
        if (out.effects.size() == before) continue;
        ex::WornEffect& w = out.effects.back();
        w.by = by;
        w.off_hand = s.off_hand;
        // A step's starts at the place of the foot, whatever its own flag says (0x1411441e0).
        w.stays = s.stays || (by != ex::WornEffect::By::Worn && by != ex::WornEffect::By::Emote);
        w.fades = s.fades;
        w.length = s.length_ms / 1000.0;
        w.pause = s.pause_ms / 1000.0;
        w.offset = s.offset;
        if (by == ex::WornEffect::By::Emote) {   // only one that stays is moved: from the character's place, and y goes ahead (0x14113f3d0)
            if (s.stays && s.offset != std::array<float, 3>{}) w.bone.clear(), w.offset = {-s.offset[0], -s.offset[1], s.offset[2]};
            else w.offset = {};
        }
    }
}

void WornReader::weapon(const std::string& piece, uint32_t skin_id, bool off_hand, bool in_hand, const std::string& race_key,
                        const std::vector<std::string>& body, ex::WornLive& out) {
    if (!skin_id) return;
    std::vector<cmap::ShownEffect> around;
    for (const cmap::ShownEffect& s : cmap::weapon_effects(skin_id))
        if (s.off_hand == off_hand && (in_hand || !(s.shows.when & cmap::ArmorEffect::kInCombat))) around.push_back(s);
    shown(piece, ex::WornEffect::By::Worn, around, race_key, body, out);
    std::vector<cmap::ShownEffect> steps = cmap::weapon_steps(skin_id);
    for (cmap::ShownEffect& s : steps) s.off_hand = off_hand;
    shown(piece, ex::WornEffect::By::Step, steps, race_key, body, out);
}

int add_print_picture(Gw2Dat& dat, uint32_t file, ModelPreview& to) {
    ModelTextureCPU t;
    if (!decode_texture_full(dat, file, t) || t.width <= 0 || t.height <= 0) return -1;
    for (size_t i = 0; i + 4 <= t.rgba.size(); i += 4) {
        const float x = t.rgba[i] / 127.5f - 1, y = t.rgba[i + 1] / 127.5f - 1;
        const float light = -0.6f * x + 0.8f * y;   // from the toes' side, a little to the left
        const uint8_t tone = light < 0 ? 0 : 255;
        t.rgba[i] = t.rgba[i + 1] = t.rgba[i + 2] = tone;
        t.rgba[i + 3] = static_cast<uint8_t>(std::clamp(std::fabs(light) * (light < 0 ? 420.0f : 200.0f) - 12.0f, 0.0f, 200.0f));
    }
    ModelMaterialCPU& m = to.materials.emplace_back();
    m.diffuseTex = static_cast<int>(to.textures.size());
    m.hasRenderState = true;
    m.renderState = 0x06565000;   // bgfx: source alpha over what is there
    to.textures.push_back(std::move(t));
    return static_cast<int>(to.materials.size()) - 1;
}

namespace {

/// The race's footprint, 0x141143580.
std::shared_ptr<const ex::WornPrints> read_prints(Gw2Dat& dat, const std::string& race_key) {
    static constexpr struct {
        const char* race;
        uint32_t picture;
        float half;
    } kPrints[] = {{"Asura", 157422, 8}, {"Charr", 157424, 9}, {"Human", 157426, 6}, {"Norn", 157428, 9}, {"Sylvari", 157430, 6}};
    const auto p = std::find_if(std::begin(kPrints), std::end(kPrints), [&](const auto& r) { return race_key.starts_with(r.race); });
    if (p == std::end(kPrints)) return nullptr;
    auto model = std::make_shared<ModelPreview>();
    if (add_print_picture(dat, p->picture, *model) < 0) return nullptr;
    auto out = std::make_shared<ex::WornPrints>();
    out->picture = std::move(model);
    out->half = p->half;
    out->paws = std::string_view(p->race) == "Charr";
    return out;
}

} // namespace

std::shared_ptr<const ex::WornMore> worn_more(std::shared_ptr<Gw2Dat> dat, const std::string& race_key, std::vector<std::string> body,
                                              bool game_materials) {
    using By = ex::WornEffect::By;
    struct Kept {
        std::shared_ptr<Gw2Dat> dat;
        std::string race_key;
        std::vector<std::string> body;
        WornReader reader;
        std::map<uint64_t, std::shared_ptr<const ex::WornLive>> emotes;
        std::shared_ptr<const ex::WornLive> steps;
        bool read_steps = false;
        Kept(std::shared_ptr<Gw2Dat> d, std::string race, std::vector<std::string> bones, bool game)
            : dat(std::move(d)), race_key(std::move(race)), body(std::move(bones)), reader(*dat, game) {}
    };
    const auto kept = std::make_shared<Kept>(std::move(dat), race_key, std::move(body), game_materials);
    auto more = std::make_shared<ex::WornMore>();
    more->emote = [kept](uint64_t clip) -> std::shared_ptr<const ex::WornLive> {
        const std::vector<cmap::ShownEffect>& effects = cmap::emote_effects(clip);
        const std::vector<cmap::ShownSound>& sounds = cmap::emote_sounds(clip);
        if (effects.empty() && sounds.empty()) return nullptr;
        const auto [it, fresh] = kept->emotes.try_emplace(clip);
        if (!fresh) return it->second;
        try {
            auto live = std::make_shared<ex::WornLive>();
            kept->reader.shown({}, By::Emote, effects, kept->race_key, kept->body, *live);
            for (ex::WornEffect& e : live->effects) e.emote = clip;
            live->sounds = kept->reader.sounds(sounds, kept->race_key);
            if (!live->empty() || !live->sounds.empty()) it->second = std::move(live);
        } catch (const std::exception&) {
        }
        return it->second;
    };
    more->steps = [kept]() -> std::shared_ptr<const ex::WornLive> {
        if (std::exchange(kept->read_steps, true)) return kept->steps;
        try {
            auto live = std::make_shared<ex::WornLive>();
            const auto dust = [&](cmap::FixedEffect which, By by, ex::StepGround ground) {
                const size_t before = live->effects.size();
                kept->reader.shown({}, by, cmap::fixed_effect(which), kept->race_key, kept->body, *live);
                for (size_t i = before; i < live->effects.size(); ++i) live->effects[i].ground = static_cast<uint8_t>(ground);
            };
            dust(cmap::FixedEffect::DustDirt, By::Dust, ex::StepGround::Dirt);
            dust(cmap::FixedEffect::DustMud, By::Dust, ex::StepGround::Mud);
            dust(cmap::FixedEffect::DustSand, By::Dust, ex::StepGround::Sand);
            dust(cmap::FixedEffect::DustSnow, By::Dust, ex::StepGround::Snow);
            dust(cmap::FixedEffect::StepInWater, By::Dust, ex::StepGround::Water);
            dust(cmap::FixedEffect::StepWading, By::Dust, ex::StepGround::Wading);
            dust(cmap::FixedEffect::HandSplash, By::Splash, ex::StepGround::Other);
            live->prints = read_prints(*kept->dat, kept->race_key);
            if (!live->empty()) kept->steps = std::move(live);
        } catch (const std::exception&) {
        }
        return kept->steps;
    };
    return more;
}

std::shared_ptr<const ex::WornLive> WornReader::piece(const std::string& slot, const composite::CompositeRace& race,
                                                      const composite::CompositeRace* shared, const composite::CompositeFileData& entry,
                                                      uint32_t skin_id, const std::vector<std::string>& body, const ShaderUniforms& dyes) {
    ex::WornLive live;
    const uint32_t file = role_file(race, shared, entry.anim_role_override), mesh = entry.mesh_base ? entry.mesh_base : entry.mesh_overlap;
    if (file && mesh)
        if (const std::optional<ModelPreview> m = detail::load_model(dat_, mesh, false)) {
            std::vector<std::string> bones;
            for (const ModelJoint& j : m->joints) bones.push_back(j.name);
            if (ex::WornMotion moves = motion(slot, entry.anim_role_override, file, own_bones(bones, body)); !moves.clips.empty())
                live.motions.push_back(std::move(moves));
        }
    effects(slot, piece_effects(skin_id, entry.token), body, dyes, live);
    return live.empty() ? nullptr : std::make_shared<const ex::WornLive>(std::move(live));
}

void WornReader::keep_only(const ex::WornLive& live) {
    std::erase_if(roles_, [&](const auto& r) {
        return std::none_of(live.motions.begin(), live.motions.end(), [&](const ex::WornMotion& m) { return m.file == r.first; });
    });
    std::erase_if(models_, [&](const auto& m) {
        return std::none_of(live.effects.begin(), live.effects.end(), [&](const ex::WornEffect& e) { return e.file == m.first; });
    });
    std::erase_if(dyed_, [&](const auto& m) {
        return std::none_of(live.effects.begin(), live.effects.end(),
                            [&](const ex::WornEffect& e) { return e.file == m.first.first && e.dyed == m.first.second; });
    });
}

namespace {

using Matrix = std::array<double, 16>;   // row vectors, as ModelJoint::invWorld

Matrix times(const Matrix& a, const Matrix& b) {
    Matrix o{};
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            for (int k = 0; k < 4; ++k) o[static_cast<size_t>(r * 4 + c)] += a[static_cast<size_t>(r * 4 + k)] * b[static_cast<size_t>(k * 4 + c)];
    return o;
}

Matrix local_of(const ModelJoint& j) {
    float turn[9], own[9];
    gr::detail::poseQuatToM3(j.localQuat, turn);
    gr::detail::poseM3Mul(turn, j.localScale, own);
    Matrix m{};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) m[static_cast<size_t>(c * 4 + r)] = own[r * 3 + c];
    for (int k = 0; k < 3; ++k) m[static_cast<size_t>(12 + k)] = j.localPos[k];
    m[15] = 1;
    return m;
}

/// The inverse of a matrix without a projection; nothing when it has none.
bool invert(const Matrix& m, Matrix& o) {
    const double a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], i = m[10];
    const double det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (!(std::fabs(det) > 1e-12)) return false;
    o = {(e * i - f * h) / det, (c * h - b * i) / det, (b * f - c * e) / det, 0,
         (f * g - d * i) / det, (a * i - c * g) / det, (c * d - a * f) / det, 0,
         (d * h - e * g) / det, (b * g - a * h) / det, (a * e - b * d) / det, 0, 0, 0, 0, 1};
    for (int k = 0; k < 3; ++k)
        o[static_cast<size_t>(12 + k)] = -(m[12] * o[static_cast<size_t>(k)] + m[13] * o[static_cast<size_t>(4 + k)] + m[14] * o[static_cast<size_t>(8 + k)]);
    return true;
}

/// The turn of a matrix whose rows are the axes, each of the length in @p size.
std::array<float, 4> turn_of(const Matrix& m, const double size[3]) {
    double r[3][3];   // column vectors
    for (int c = 0; c < 3; ++c)
        for (int k = 0; k < 3; ++k) r[k][c] = m[static_cast<size_t>(c * 4 + k)] / size[c];
    const double t = r[0][0] + r[1][1] + r[2][2];
    double q[4];
    if (t > 0) {
        const double s = std::sqrt(t + 1) * 2;
        q[3] = s / 4, q[0] = (r[2][1] - r[1][2]) / s, q[1] = (r[0][2] - r[2][0]) / s, q[2] = (r[1][0] - r[0][1]) / s;
    } else {
        const int i = r[0][0] > r[1][1] && r[0][0] > r[2][2] ? 0 : r[1][1] > r[2][2] ? 1 : 2, j = (i + 1) % 3, k = (i + 2) % 3;
        const double s = std::sqrt(std::max(1 + r[i][i] - r[j][j] - r[k][k], 1e-12)) * 2;
        q[i] = s / 4, q[3] = (r[k][j] - r[j][k]) / s, q[j] = (r[j][i] + r[i][j]) / s, q[k] = (r[k][i] + r[i][k]) / s;
    }
    return {static_cast<float>(q[0]), static_cast<float>(q[1]), static_cast<float>(q[2]), static_cast<float>(q[3])};
}

constexpr float kSame = 1e-3f;
constexpr double kFps = 30;

} // namespace

size_t fit_motion(ex::WornMotion& motion, const std::vector<ModelJoint>& from, const std::vector<ModelJoint>& to) {
    const auto find = [](const std::vector<ModelJoint>& in, const std::string& name) -> const ModelJoint* {
        const auto it = std::find_if(in.begin(), in.end(), [&](const ModelJoint& j) { return j.name == name; });
        return it == in.end() ? nullptr : &*it;
    };
    size_t moved = 0;
    for (const std::string& name : motion.bones) {
        const ModelJoint *was = find(from, name), *is = find(to, name);
        if (!was || !is) continue;
        const Matrix a = local_of(*was), b = local_of(*is);
        bool same = true;
        for (size_t k = 0; k < 16; ++k) same &= std::fabs(a[k] - b[k]) <= kSame * (k >= 12 ? 10 : 1);
        Matrix back;
        if (same || !invert(a, back)) continue;
        const Matrix after = times(back, b);   // from the parent the clip was made on to the one it has here
        ++moved;
        for (gr::Anim& clip : motion.clips)
            for (gr::Track& track : clip.tracks) {
                if (track.name != name) continue;
                gr::Track made;
                made.name = name;
                const int keys = std::max(2, static_cast<int>(std::ceil(clip.duration * kFps)) + 1);
                for (int k = 0; k < keys; ++k) {
                    const float t = clip.duration * static_cast<float>(k) / static_cast<float>(keys - 1);
                    ModelJoint now = *was;
                    gr::sample(track.pos, t, now.localPos, 3);
                    gr::sample(track.ori, t, now.localQuat, 4);
                    gr::sample(track.sca, t, now.localScale, 9);
                    const Matrix m = times(local_of(now), after);
                    double size[3];
                    for (int r = 0; r < 3; ++r) {
                        const size_t at = static_cast<size_t>(r * 4);
                        size[r] = std::max(std::sqrt(m[at] * m[at] + m[at + 1] * m[at + 1] + m[at + 2] * m[at + 2]), 1e-9);
                    }
                    for (gr::Curve* c : {&made.pos, &made.ori, &made.sca}) c->knots.push_back(t);
                    for (int r = 0; r < 3; ++r) made.pos.controls.push_back(static_cast<float>(m[static_cast<size_t>(12 + r)]));
                    std::array<float, 4> q = turn_of(m, size);
                    if (k > 0) {   // the near one of the two that mean the same turn
                        const float* last = &made.ori.controls[made.ori.controls.size() - 4];
                        if (q[0] * last[0] + q[1] * last[1] + q[2] * last[2] + q[3] * last[3] < 0)
                            for (float& v : q) v = -v;
                    }
                    made.ori.controls.insert(made.ori.controls.end(), q.begin(), q.end());
                    for (int r = 0; r < 9; ++r) made.sca.controls.push_back(r % 4 == 0 ? static_cast<float>(size[r / 4]) : 0.0f);
                }
                made.pos.dim = 3, made.ori.dim = 4, made.sca.dim = 9;
                for (gr::Curve* c : {&made.pos, &made.ori, &made.sca}) {
                    c->fmt = gr::F_K32fC32f;
                    c->degree = 1;
                }
                track = std::move(made);
            }
    }
    return moved;
}

ClipsAlong::ClipsAlong(ModelPreview& model, ex::WornLive* live) : model_(model), live_(live), first_(model.animClips.size()) {
    if (!live_) return;
    for (ex::WornMotion& m : live_->motions)
        for (gr::Anim& c : m.clips) model_.animClips.push_back(std::move(c));
}

ClipsAlong::~ClipsAlong() {
    if (!live_) return;
    size_t at = first_;
    for (ex::WornMotion& m : live_->motions) {
        const std::set<std::string> own(m.bones.begin(), m.bones.end());
        for (gr::Anim& c : m.clips) {
            c = std::move(model_.animClips[at++]);
            std::erase_if(c.tracks, [&](const gr::Track& t) { return !own.count(t.name); });   // what holds the body's bones in place
        }
    }
    model_.animClips.resize(first_);
}

} // namespace castlemist::ripper
