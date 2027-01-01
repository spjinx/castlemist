/// @file
/// @brief The Skill preview's 3D view without its window (castlemist/ui/skill_stage.h): the threads and the loading.
///        What a moment looks like is worked out in detail/skill_poses.h.

#include "castlemist/ui/skill_stage.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>

#include "castlemist/extract/anim_docs.h"
#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/body_scale.h"
#include "castlemist/extract/character_sound.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/render/cine_view.h"
#include "castlemist/render/world_foliage_grid.h"
#include "castlemist/ripper/animator.h"
#include "castlemist/ripper/thumbnail.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/world/world_scene.h"

#include "detail/cinematic_scene.h"
#include "detail/model_textures.h"
#include "detail/skill_poses.h"

namespace castlemist::ui::shell {
namespace {

namespace ch = castlemist::character;
namespace ex = castlemist::extract;
namespace fx = castlemist::skillfx;
namespace rn = castlemist::render;
namespace rp = castlemist::ripper;

constexpr uint32_t kAnimations = 184788;   ///< the game's one file of sequences and stand-ins
constexpr uint32_t kDummy = 515284;        ///< the training golem of the Special Forces Training Area
constexpr float kFinisherTall = 200, kFinisherReach = 105;   // most finishers fit in this
constexpr float kDummyHeight = 100.f;   // inches
constexpr double kStand = 5.0;              ///< seconds somebody just stands there, at least
constexpr double kLongestTurn = 4.0;        ///< seconds of a skill when several that are no chain play in a row
constexpr int kBodyTexture = 2048;         ///< a character's painted skin and armor, at most
constexpr int kEffectTexture = 1024;

std::atomic<int> g_threads{0};
struct LiveThread {
    LiveThread() { ++g_threads; }
    ~LiveThread() { --g_threads; }
};

/// The sequences and stand-ins of the game's animation file, read once for an archive.
struct Moves {
    std::vector<castlemist::model::AnimSequence> sequences;
    std::vector<castlemist::model::AnimFallback> fallbacks;
};
std::shared_ptr<const Moves> read_moves(Gw2Dat& dat, const std::string& path) {
    static std::mutex m;
    static std::string of;
    static std::shared_ptr<const Moves> last;
    std::lock_guard<std::mutex> lock(m);
    if (last && of == path) return last;
    const auto tpl = castlemist::tpl::get_or_auto_load();
    if (!tpl) throw std::runtime_error("no struct template (gw2_packfile.json) is loaded");
    auto moves = std::make_shared<Moves>();
    if (const uint32_t base = get_by_base_id(dat, kAnimations)) moves->sequences = ex::read_anim_sequences(ex::anim_read_base(dat, base), *tpl).sequences;
    moves->fallbacks = rp::read_clip_fallbacks(dat);
    if (moves->sequences.empty()) throw std::runtime_error("the file with the skills' animations did not read");
    last = moves;
    of = path;
    return last;
}

/// The bodies that are built again and again: one at a time.
struct Composer {
    std::mutex m;
    rp::CharacterComposer composer;
};

float height_of(const ModelPreview& m) {
    float top = 0;
    for (const ModelMeshCPU& mesh : m.meshes)
        if (!ex::mesh_is_lod_proxy(mesh))
            for (const GVertex& v : mesh.vertices) top = std::min(top, v.pz);
    return std::clamp(-top, 10.0f, 2000.0f);
}

/// How far it goes from its middle to any side: a wyvern is much longer than it is tall.
float reach_of(const ModelPreview& m) {
    float far_out = 0;
    for (const ModelMeshCPU& mesh : m.meshes)
        if (!ex::mesh_is_lod_proxy(mesh))
            for (const GVertex& v : mesh.vertices) far_out = std::max({far_out, std::abs(v.px), std::abs(v.py)});
    return std::isfinite(far_out) ? std::min(far_out, 2000.0f) : 0.f;
}

/// The colour of a texture from far away, by its alpha.
std::array<float, 3> mean_colour(const CappedTexture* t) {
    std::array<float, 3> sum{};
    float all = 0;
    if (t && !t->mips.empty())
        for (size_t i = 0; i + 4 <= t->mips[0].size(); i += 4) {
            const float a = t->mips[0][i + 3] / 255.f;
            for (size_t k = 0; k < 3; ++k) sum[k] += t->mips[0][i + k] / 255.f * a;
            all += a;
        }
    if (all <= 0) return {1, 1, 1};
    for (float& v : sum) v /= all;
    return sum;
}

using Textures = ModelTextures;

} // namespace

std::vector<uint64_t> stage_clip_names(uint64_t name, char stance, const std::vector<castlemist::model::AnimFallback>& fallbacks) {
    constexpr uint64_t kName = 0x0FFFFFFFFFFFFFFFull;
    std::vector<uint64_t> names, out;
    if (!(name & kName)) return out;
    const auto add = [&](uint64_t n) {
        n = rp::fill_stance(n, stance) & kName;
        if (n && std::find(names.begin(), names.end(), n) == names.end()) names.push_back(n);
    };
    add(name);
    const uint64_t own = names.front();
    for (const auto& f : fallbacks)
        if ((f.source & kName) == own || (f.source & kName) == (name & kName))
            for (const uint64_t t : f.targets) add(t);
    for (const uint64_t n : names)
        for (const uint64_t part : {4ull, 8ull, 12ull, 0ull}) out.push_back(n | part << 60);
    return out;
}

namespace {
/// The clips a body plays for an emote or a finisher, a group of names for each: of a group the ones it has.
std::vector<std::pair<fx::ActClip::Kind, std::vector<uint64_t>>> act_names(const fx::ActOrder& act, const std::vector<castlemist::model::AnimFallback>& fallbacks) {
    if (act.finisher) {
        const uint64_t lies = castlemist::model::tokenizeBoneName("udmalert");
        return {{fx::ActClip::Lies, {lies | 8ull << 60}}, {fx::ActClip::Lies, {lies}}, {fx::ActClip::Lies, {lies | 4ull << 60}},
                {fx::ActClip::Dies, stage_clip_names(castlemist::model::tokenizeBoneName("udtdead"), 'u', {})}};
    }
    // A name with a part's number is that clip and no other.
    std::vector<std::pair<fx::ActClip::Kind, std::vector<uint64_t>>> out;
    if (act.emote.clip >> 60) out.push_back({fx::ActClip::Whole, {act.emote.clip}});
    out.push_back({fx::ActClip::Whole, stage_clip_names(act.emote.clip, 'u', fallbacks)});
    return out;
}
struct ActFound {
    std::vector<int> at;               ///< into the body's clips
    std::vector<fx::ActClip> clips;
};
ActFound act_find(const fx::ActOrder& act, const std::vector<castlemist::model::AnimFallback>& fallbacks, const ModelPreview& body) {
    ActFound out;
    for (const auto& [kind, names] : act_names(act, fallbacks)) {
        if (std::ranges::find(out.clips, kind, &fx::ActClip::kind) != out.clips.end() || (kind == fx::ActClip::Whole && !out.at.empty())) continue;
        std::vector<int> found;
        for (const uint64_t n : names.size() == 1 ? names : std::vector<uint64_t>())
            if (const auto at = std::ranges::find(body.animClipTokens, n); at != body.animClipTokens.end()) found.push_back(static_cast<int>(at - body.animClipTokens.begin()));
        if (names.size() > 1) found = stage_find_clips(names, body.animClipTokens);
        for (const int i : found) {
            const uint64_t name = body.animClipTokens[static_cast<size_t>(i)];
            out.at.push_back(i);
            const auto& clip = body.animClips[static_cast<size_t>(i)];
            out.clips.push_back({kind != fx::ActClip::Whole ? kind : fx::act_clip_kind(name), name, std::max(0.0, static_cast<double>(clip.duration))});
        }
    }
    return out;
}
} // namespace

std::vector<int> stage_find_clips(const std::vector<uint64_t>& names, const std::vector<uint64_t>& have) {
    std::vector<int> parts;
    for (size_t i = 0; i < names.size(); ++i) {
        const auto at = std::find(have.begin(), have.end(), names[i]);
        const bool whole = names[i] >> 60 == 0;
        // In parts when the clip has them; the whole one else.
        if (at != have.end() && (!whole || parts.empty())) parts.push_back(static_cast<int>(at - have.begin()));
        if (whole && !parts.empty()) return parts;
    }
    return parts;
}

namespace {
constexpr float kFovY = 0.7f;
/// From the scene to the camera: at yaw 0 from -X, so that the way to the dummy (-Y) runs to the right.
std::array<float, 3> stage_back(float yaw, float pitch) {
    const float level = std::cos(pitch);
    return {-std::cos(yaw) * level, std::sin(yaw) * level, -std::sin(pitch)};
}
} // namespace

float stage_first_yaw(float distance) { return std::clamp((distance - 100) / 400, 0.12f, 0.85f); }

StageView stage_view(float yaw, float pitch, float distance, float caster_height, float dummy_height, float aspect, float caster_reach) {
    StageView v;
    const std::array<float, 3> back = stage_back(yaw, pitch);
    const float ty = std::tan(kFovY / 2) * 0.94f, tx = ty * std::max(aspect, 0.3f);
    const std::array<float, 3> r{-std::sin(yaw), -std::cos(yaw), 0};   // to the right in the picture
    const std::array<float, 3> f{-back[0], -back[1], -back[2]};
    const std::array<float, 3> u{r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
    const auto dot = [](const std::array<float, 3>& a, const std::array<float, 3>& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    // Each side of the picture is a plane through the corners of both bodies' boxes.
    float side[4] = {-1e9f, -1e9f, -1e9f, -1e9f}, near_most = 1e9f, far_most = -1e9f;
    struct Box { float at, tall, wide; };
    for (const auto& [at, tall, wide] : {Box{0.f, caster_height, std::max(caster_height * 0.45f, caster_reach)}, Box{-distance, dummy_height, dummy_height * 0.45f}})
        for (int n = 0; n < 8; ++n) {
            const std::array<float, 3> p{n & 1 ? wide : -wide, at + (n & 2 ? wide : -wide), n & 4 ? -tall * 1.2f : tall * 0.12f};
            const float x = dot(p, r), y = dot(p, u), z = dot(p, f);
            side[0] = std::max(side[0], x - tx * z), side[1] = std::max(side[1], -x - tx * z);
            side[2] = std::max(side[2], y - ty * z), side[3] = std::max(side[3], -y - ty * z);
            near_most = std::min(near_most, z), far_most = std::max(far_most, z);
        }
    const float z = std::min(-(side[0] + side[1]) / (2 * tx), -(side[2] + side[3]) / (2 * ty));
    const float x = (side[0] - side[1]) / 2, y = (side[2] - side[3]) / 2, middle = (near_most + far_most) / 2;
    v.away = std::max(middle - z, 60.f);
    for (size_t k = 0; k < 3; ++k) v.aim[k] = r[k] * x + u[k] * y + f[k] * middle;
    return v;
}

StageView stage_view_of_rings(const StageView& view, float radius) {
    StageView v = view;
    if (radius <= 0) return v;
    v.aim = {0, 0, 0};
    v.away = std::max(view.away, radius * 1.25f / std::tan(kFovY / 2));
    return v;
}

rn::WorldCamera stage_camera(float yaw, float pitch, const StageView& view, float zoom) {
    rn::WorldCamera c;
    pitch = std::clamp(pitch, -0.1f, 1.45f);
    const float away = std::clamp(std::isfinite(view.away * zoom) ? view.away * zoom : 300.0f, 30.0f, 20000.0f);
    const std::array<float, 3> back = stage_back(yaw, pitch);
    for (size_t k = 0; k < 3; ++k) {
        c.pos[k] = view.aim[k] + back[k] * away;
        c.fwd[k] = -back[k];
    }
    c.pos[2] = std::min(c.pos[2], -4.0f);   // over the floor
    c.up[0] = c.up[1] = 0, c.up[2] = -1;
    c.fovY = kFovY;
    c.farDist = std::max(8000.0f, away * 6);
    return c;
}

rn::WorldCamera stage_shaken(rn::WorldCamera c, const std::array<float, 2>& by, float away) {
    if (by[0] == 0 && by[1] == 0) return c;
    const auto cross = [](const std::array<float, 3>& a, const std::array<float, 3>& b) {
        return std::array{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    };
    const std::array<float, 3> f{c.fwd[0], c.fwd[1], c.fwd[2]};
    std::array<float, 3> r = cross(f, {c.up[0], c.up[1], c.up[2]});
    const float length = std::hypot(r[0], r[1], r[2]);
    if (!(length > 1e-4f) || !(away > 0)) return c;
    for (float& v : r) v /= length;
    const std::array<float, 3> u = cross(r, f);
    // The eye moves, what it looks at stays.
    std::array<float, 3> to{};
    for (size_t k = 0; k < 3; ++k) {
        const float move = r[k] * by[0] + u[k] * by[1];
        c.pos[k] += move, to[k] = f[k] * away - move;
    }
    c.pos[2] = std::min(c.pos[2], -4.0f);   // over the floor
    const float way = std::hypot(to[0], to[1], to[2]);
    if (way > 1e-3f) for (size_t k = 0; k < 3; ++k) c.fwd[k] = to[k] / way;
    return c;
}

// ------------------------------------------------------------------ the scene --

struct SkillStage::Scene {
    std::atomic<bool> stop{false};
    StageOrder order;
    std::string dat_path;
    std::shared_ptr<Composer> composer;
    std::shared_ptr<void> map;   ///< the content map stays until the body is there
    std::function<void(std::function<void(SkillStage&)>)> post;

    std::mutex m;
    std::condition_variable cv;
    std::vector<std::function<void()>> todo;   ///< for the drawing thread
    bool has_shot = false;
    StageShot shot;
    std::atomic<rn::WorldShading> look{rn::WorldShading::InGame};

    // The drawing thread's.
    rn::CineView view;
    std::unique_ptr<StagePlay> play;
    bool game_ready = false;
    std::vector<fx::ActClip> act_clips;   ///< of StageOrder::act, once it is loaded

    bool exports = false;                        ///< the body is for a file, not for the picture
    const std::atomic<bool>* cancel = nullptr;   ///< of an export, in place of `stop`
    std::shared_ptr<Gw2Dat> dat;
    std::string left_out;

    void draw_later(std::function<void()> f) {
        {
            std::lock_guard<std::mutex> lock(m);
            todo.push_back(std::move(f));
        }
        cv.notify_one();
    }
    void fail(const std::string& why) {
        post([why](SkillStage& s) {
            s.state_.error = why;
            s.state_.loading = false;
            s.state_.phase.clear();
        });
    }
    void phase(const std::string& text) {
        post([text](SkillStage& s) { s.state_.phase = text; });
    }
    const fx::BookSkill* find(uint32_t id) const {
        const auto own = std::ranges::find(order.own, id, &fx::BookSkill::id);
        return own != order.own.end() ? &*own : order.book->find(id);
    }
    /// The show of StageOrder::act with @p of's effects; null: their lengths are not known yet.
    fx::ActShow act_show(const StagePlay* of, int rounds) const {
        fx::ActOrder act = *order.act;
        act.rounds = rounds;
        fx::TimelineOptions t;
        if (of) {
            t.length = [of](const fx::SkillPart& p) { return of->length_of(p); };
            t.after = [of](const fx::SkillPart& p, const fx::SkillItem& i) { return of->after_of(p, i); };
        }
        fx::ActShow out = fx::act_show(act, act_clips, t);
        if (of) out.effect_clips = of->clips_heard(out.show);
        return out;
    }
    void missing(const std::string& what) { left_out += (left_out.empty() ? "" : " ") + what; }

    void draw_loop();
    void take_shot(const StageShot& s);
    void load();
    std::shared_ptr<ModelPreview> load_body(const Moves& moves, const std::vector<const castlemist::model::AnimSequenceData*>& data,
                                            uint32_t& rig);
    WeaponPoints weapon_points(const ch::ManifestPiece& piece, bool off, const ModelPreview& body);
};

void SkillStage::Scene::take_shot(const StageShot& s) {
    StagePicture pic;
    pic.time = s.time;
    pic.width = s.width;
    pic.height = s.height;
    if (play) {
        play->look_from({s.camera.pos[0], s.camera.pos[1], s.camera.pos[2]});
        rn::CineFrame f = play->frame(s.time, s.effects);
        if (s.rings) {
            const std::vector<rn::StageRing> aim = play->rings(s.time);
            f.rings.insert(f.rings.begin(), aim.begin(), aim.end());
        }
        const std::vector<rn::StageRing> home = StagePlay::home_rings(s.sees, s.home);
        f.rings.insert(f.rings.begin(), home.begin(), home.end());
        f.camera = s.shake > 0 ? stage_shaken(s.camera, play->shake(s.time, s.shake), s.shake) : s.camera;
        f.time = s.clock;
        f.floor = true;
        f.floor_cell = 100.0f;
        f.light = {1, 1, 1};
        const rn::WorldShading want = look;
        view.set_look(rn::world_shading_uses_game(want) && !game_ready ? rn::WorldShading::Materials : want);
        if (!view.render(f, s.width, s.height, pic.rgba)) pic.rgba.clear();
    }
    post([pic = std::make_shared<StagePicture>(std::move(pic))](SkillStage& stage) {
        if (stage.env_.picture) stage.env_.picture(std::move(*pic));
    });
    if (!view.lost()) return;
    stop = true;
    view.close();
    post([](SkillStage& stage) {
        if (stage.lost_++ < 2) return stage.open(StageOrder(stage.order_));
        stage.state_.loading = false;
        stage.state_.error = "The graphics card was reset. Pick the skill again to start over.";
    });
}

void SkillStage::Scene::draw_loop() {
    if (!view.create()) {
        stop = true;
        return fail("Direct3D 11 did not start, so there is no 3D view.");
    }
    while (!stop) {
        std::vector<std::function<void()>> jobs;
        StageShot s;
        bool draw = false;
        {
            std::unique_lock<std::mutex> lock(m);
            cv.wait(lock, [&] { return stop || !todo.empty() || has_shot; });
            if (stop) break;
            jobs.swap(todo);
            if (jobs.empty()) s = shot, draw = true, has_shot = false;
        }
        for (auto& job : jobs)
            if (!stop) job();
        if (draw) take_shot(s);
    }
}

std::shared_ptr<ModelPreview> SkillStage::Scene::load_body(const Moves& moves,
                                                           const std::vector<const castlemist::model::AnimSequenceData*>& data, uint32_t& rig) {
    if (order.caster.creature) return order.caster.creature(*dat, rig);
    if (const ex::CharacterBody* b = ex::character_body(order.caster.manifest.race, order.caster.manifest.gender)) rig = b->model;
    ch::CharacterManifest manifest = order.caster.manifest;
    std::erase_if(manifest.pieces, [](const ch::ManifestPiece& p) { return p.slot.starts_with("Weapon"); });
    for (const auto& [piece, slot] : {std::pair(&order.main, order.main_left ? "WeaponA2" : "WeaponA1"), std::pair(&order.off, order.main_left ? "WeaponA1" : "WeaponA2")})
        if (*piece) {
            manifest.pieces.push_back(**piece);
            manifest.pieces.back().slot = slot;
        }
    rp::AssemblyOptions opt = order.caster.look;
    opt.cancel = cancel ? cancel : &stop;
    opt.weapons = rp::WeaponPlacement::Hands;
    opt.hide_covered_body = true;
    opt.keep_covered_body = false;
    opt.game_materials = !order.plain_only;
    opt.face_morphs = true;
    opt.animations = true;
    opt.clip_prefixes.clear();
    opt.clip_select.clear();
    opt.only_clips.clear();
    std::vector<uint64_t> names;
    for (size_t i = 0; i < order.skills.size(); ++i)
        if (const fx::BookSkill* s = find(order.skills[i]); s && data[i])
            for (const uint64_t n : stage_clip_names(s->sequence[s->way()], order.stance, moves.fallbacks)) names.push_back(n);
    if (order.act)
        for (const auto& [kind, group] : act_names(*order.act, moves.fallbacks)) names.insert(names.end(), group.begin(), group.end());
    for (const uint64_t n : stage_idle_names(order.stance)) names.push_back(n);
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    opt.only_clips = names;
    auto body = std::make_shared<ModelPreview>();
    std::lock_guard<std::mutex> lock(composer->m);
    if (stop) return nullptr;
    const rp::AssemblyReport rep = composer->composer.compose(manifest, dat_path, *body, opt);
    if (!rep.ok) throw std::runtime_error(rep.error.empty() ? "the character did not build" : rep.error);
    for (const rp::AssemblyPart& p : rep.parts)
        if (p.status == "dropped" && p.name.starts_with("Weapon")) missing("The weapon is not in the hand: " + p.reason + ".");
    if (!exports) rp::glow_into_diffuse(*body);
    fit_model_bounds(*body);
    return body;
}

WeaponPoints SkillStage::Scene::weapon_points(const ch::ManifestPiece& piece, bool off, const ModelPreview& body) {
    if (piece.file_ids.empty()) return {};
    ModelLoadOptions o{/*wantGame=*/false, /*decodeTextures=*/false};
    o.resolveAnimImports = false;
    o.bakeSurfaces = false;
    const auto weapon = load_model_by_fileid(*dat, piece.file_ids.front(), o);
    return weapon ? points_in_hand(*weapon, off, body) : WeaponPoints{};
}

void SkillStage::Scene::load() {
    phase("Opening the archive");
    dat = std::make_shared<Gw2Dat>();
    load_dat_file(*dat, dat_path);
    const std::shared_ptr<const Moves> moves = read_moves(*dat, dat_path);
    if (stop) return;

    std::vector<const fx::BookSkill*> skills;
    std::vector<const castlemist::model::AnimSequenceData*> data;
    for (const uint32_t id : order.skills)
        if (const fx::BookSkill* s = find(id)) {
            skills.push_back(s);
            data.push_back(fx::find_sequence(moves->sequences, s->sequence[s->way()], s->variant[s->way()]));
        }
    order.skills.clear();
    for (const fx::BookSkill* s : skills) order.skills.push_back(s->id);
    if (skills.empty()) return fail("This skill is not in the archive.");

    phase(order.caster.creature ? "Loading the creature" : "Dressing the character");
    auto next = std::make_unique<StagePlay>();
    uint32_t rig = 0;
    next->caster.model = load_body(*moves, data, rig);
    next->caster.effects = ex::body_scale(*dat, rig);
    map.reset();
    if (stop) return;
    if (!next->caster.model || next->caster.model->meshes.empty()) return fail("The body did not load.");
    const ModelPreview& body = *next->caster.model;
    if (order.caster.creature && order.caster.size > 0) next->caster.scale = std::clamp(order.caster.size, 0.05f, 20.f);
    next->caster.effects *= next->caster.scale;   // likely: an effect that grows with its body grows with this too
    next->caster.height = height_of(body) * next->caster.scale;
    float reach = order.caster.creature ? reach_of(body) * next->caster.scale : 0.f;
    next->idle = stage_find_clips(stage_idle_names(order.stance), body.animClipTokens);
    if (order.act) {   // it just stands there, not ready for a fight
        std::vector<uint64_t> calm = stage_idle_names(order.stance);
        std::ranges::reverse(calm);
        if (auto stands = stage_find_clips(calm, body.animClipTokens); !stands.empty()) next->idle = std::move(stands);
    }
    if (order.main) next->points[0] = weapon_points(*order.main, order.main_left, body);
    if (order.off) next->points[1] = weapon_points(*order.off, true, body);
    if (order.fight)
        for (size_t g = 0; g < next->gaits.size(); ++g) next->gaits[g] = stage_find_clips(stage_gait_names(static_cast<StageGait>(g)), body.animClipTokens);
    std::vector<bool> stands;
    for (size_t i = 0; i < skills.size(); ++i) {
        next->clips.push_back(data[i] ? stage_find_clips(stage_clip_names(skills[i]->sequence[skills[i]->way()], order.stance, moves->fallbacks), body.animClipTokens)
                                      : std::vector<int>{});
        next->blend.push_back(data[i] && data[i]->blendInTime > 0 ? std::clamp(data[i]->blendInTime, 0.02f, 0.5f) : 0.15f);
        next->skills.push_back(skills[i]);
        stands.push_back(data[i] && next->clips.back().empty());
    }
    if (!order.fight && std::ranges::find(stands, true) != stands.end()) missing("This body has no animation for it, so it stands still.");
    if (order.act) {
        ActFound found = act_find(*order.act, moves->fallbacks, body);
        next->clips.front() = std::move(found.at);
        act_clips = std::move(found.clips);
        if (act_clips.empty()) missing("This body has no animation for it, so it stands still.");
    }

    if (!order.act) {
        phase("Loading the dummy");
        ModelLoadOptions o{/*wantGame=*/!order.plain_only, /*decodeTextures=*/false};
        o.resolveAnimImports = false;
        next->dummy.model = load_model_by_fileid(*dat, kDummy, o);
        if (next->dummy.model) {
            cine_drop_standins(*next->dummy.model);
            // The golem is a giant: it is as tall as a big fighter here, and the effects on it are as on a person.
            const float tall = height_of(*next->dummy.model);
            next->dummy.scale = std::min(1.f, kDummyHeight / std::max(tall, 1.f));
            next->dummy.height = tall * next->dummy.scale;
        }
    }

    // The parts are the same with and without the effects' own lengths; which effects play is known now.
    const auto skin_of = [&](size_t n) {
        const uint32_t id = n < order.skins.size() ? order.skins[n] : order.skins.empty() ? order.skin : 0;
        return id ? order.book->skin(id) : nullptr;
    };
    const auto line = [&](size_t n, float distance, const std::function<double(const fx::SkillPart&)>& length) {
        fx::TimelineOptions t;
        t.speed = order.speed;
        t.distance = distance;
        t.foe = order.foe;
        t.critical = order.critical;
        t.length = length;
        if (length) t.loops = [&](const fx::SkillPart& p) { return next->loops(p); };
        if (length) t.after = [&](const fx::SkillPart& p, const fx::SkillItem& i) { return next->after_of(p, i); };
        return fx::make_timeline(*skills[n], data[n], next->clip_of(n), skin_of(n), t);
    };
    std::vector<const fx::BookSkill*> can(skills.size());   // of a fight: those with something to show
    for (size_t i = 0; i < skills.size(); ++i)
        if (data[i] || !skills[i]->parts.empty()) can[i] = skills[i];
    std::vector<size_t> fought;   // by cast: which skill
    const auto played = [&](const std::function<double(const fx::SkillPart&)>& length) {
        if (order.act) return act_show(length ? next.get() : nullptr, order.act->rounds).show;
        const auto make = [&](size_t n, float d) { return line(n, d, length); };
        if (!order.own.empty()) {   // it hides or appears where it is, with nobody to aim at
            fx::SkillShow s = fx::make_show(skills.size(), make);
            for (auto& c : s.casts) c.line.path.clear();
            s.distance = 0;
            s.total = std::min(s.total, fx::kLongestCast);
            if (order.stands) {   // whole rounds of its stand, so that it goes on without a jump
                const double round = next->idle.empty() ? 0.0 : body.animClips[static_cast<size_t>(next->idle.front())].duration;
                s.total = s.casts.front().end = round > 0.1 ? round * std::ceil(kStand / round) : kStand;
                s.notes.clear();
            }
            s.marks.clear();
            std::erase_if(s.notes, [](fx::SkillNote n) { return n == fx::SkillNote::Distance || n == fx::SkillNote::PlainHit; });
            return s;
        }
        if (!order.fight) return fx::make_show(skills.size(), make, order.cut_waits ? kLongestTurn : 0.0);
        fx::Fight f = fx::make_fight(*order.fight, can, make);
        fought = std::move(f.skill);
        return std::move(f.show);
    };
    const auto whole_show = [&](const std::function<double(const fx::SkillPart&)>& length) {
        fx::SkillShow s = played(length);
        for (const uint32_t id : order.worn)
            if (const fx::BookSkill* boon = order.book->find(id)) stage_wear(s, *boon, order.foe);
        return s;
    };
    const fx::SkillShow first = whole_show({});
    if (first.casts.empty()) return fail("None of its skills can be shown.");
    std::vector<uint32_t> models;
    for (const auto& cast : first.casts)
        for (const fx::SkillItem& i : cast.line.items) {
            const fx::SkillPart& p = cast.line.parts[static_cast<size_t>(i.part)];
            if (stage_draws(p) && std::find(models.begin(), models.end(), p.model) == models.end()) models.push_back(p.model);
        }
    std::vector<std::shared_ptr<ModelPreview>> loaded(models.size());
    std::vector<Textures> pictures(models.size() + 2);
    std::set<uint32_t> claims;
    std::mutex claims_m;
    const auto textures_of = [&](const ModelPreview& model, Textures& out, int most) {
        for (const uint32_t id : model_texture_files(model)) {
            if (stop || id >= kOwnTexture) continue;
            {
                std::lock_guard<std::mutex> lock(claims_m);
                if (!claims.insert(id).second) continue;
            }
            out.push_back(cine_decode(*dat, id, most));
        }
    };
    std::atomic<size_t> turn{0}, done{0};
    MaterialBlendWords words;
    phase("Loading the effects");
    cine_share_work([&] {
        for (size_t i = turn++; i < models.size() + 2 && !stop; i = turn++) {
            if (i >= models.size()) {
                if (const auto& m = i == models.size() ? next->dummy.model : next->caster.model) textures_of(*m, pictures[i], kBodyTexture);
                continue;
            }
            try {
                ModelLoadOptions o{/*wantGame=*/!order.plain_only, /*decodeTextures=*/false};
                o.blendWords = &words;
                loaded[i] = load_model_by_fileid(*dat, models[i], o);
                if (loaded[i]) {
                    cine_drop_standins(*loaded[i]);
                    textures_of(*loaded[i], pictures[i], kEffectTexture);
                }
            } catch (...) {
                loaded[i].reset();
            }
            const size_t n = ++done;
            phase("Loading the effects: " + std::to_string(n) + " of " + std::to_string(models.size()));
        }
    });
    if (stop) return;
    // The pictures on the ground, the circles you aim with too. Such a circle that does not read is a line.
    std::vector<uint32_t> no_ring;
    std::set<uint32_t> flat;
    for (const auto& cast : first.casts) {
        if (cast.line.aim.any) flat.insert(cast.line.aim.picture);
        for (const fx::SkillItem& i : cast.line.items) {
            const fx::SkillPart& p = cast.line.parts[static_cast<size_t>(i.part)];
            flat.insert(p.picture);
            if (p.picture && p.picture_material)
                if (const auto state = words.get(*dat, p.picture_material, 0).state) next->mixes[p.picture_material] = *state;
        }
    }
    flat.erase(0);
    for (const uint32_t id : flat) {
        auto made = cine_decode(*dat, id, kEffectTexture);
        if (made) pictures.front().push_back(std::move(made));
        else no_ring.push_back(id);
    }
    next->no_ring = std::move(no_ring);
    next->foe = order.foe;
    uint32_t number = kOwnTexture;
    for (Textures& t : pictures)
        if (&t == &pictures.back())
            for (auto& made : own_model_textures(*next->caster.model, number, kBodyTexture)) t.push_back(std::move(made));

    size_t lost = 0;
    for (size_t i = 0; i < models.size(); ++i) {
        if (!loaded[i]) ++lost;
        else {
            next->add_effect(models[i], loaded[i]);
            next->colour_balls(models[i], [&](uint32_t file) { return mean_colour(cine_decode(*dat, file, 64).get()); });
        }
    }
    if (lost) missing(std::to_string(lost) + (lost == 1 ? " effect" : " effects") + " did not load.");
    std::shared_ptr<const fx::ActShow> act;
    if (order.act) act = std::make_shared<const fx::ActShow>(act_show(next.get(), order.act->rounds));
    const auto show = act ? std::shared_ptr<const fx::SkillShow>(act, &act->show)
                          : std::make_shared<const fx::SkillShow>(whole_show([&](const fx::SkillPart& p) { return next->length_of(p); }));
    if (order.fight) {
        // From here on by cast.
        const auto by_cast = [&](auto& of) {
            std::remove_reference_t<decltype(of)> out;
            for (const size_t n : fought) out.push_back(of[n]);
            of = std::move(out);
        };
        if (std::ranges::any_of(fought, [&](size_t n) { return stands[n]; })) missing("This body has no animation for some of its skills. It stands still then.");
        by_cast(next->clips), by_cast(next->blend), by_cast(next->skills);
    }
    next->alone = !order.own.empty();
    next->set_show(show);
    float tall = next->caster.height + (order.caster.creature ? next->lifted() : 0.f);
    if (order.act && order.act->finisher) {   // the body lies there: the picture is for what comes down on it
        tall = std::max(tall, kFinisherTall), reach = std::max(reach, kFinisherReach);
    }

    // The meshes, and the game's shaders over them.
    struct Upload {
        std::shared_ptr<const ModelPreview> model;
        std::shared_ptr<const rn::PreparedModel> prep;
        std::shared_ptr<const std::vector<rn::ActorPart>> parts;
        int* gpu = nullptr;
    };
    std::vector<Upload> up;
    next->for_bodies([&](StageBody& b) { up.push_back({b.model, nullptr, nullptr, &b.gpu}); });
    std::atomic<size_t> which{0};
    cine_share_work([&] {
        for (size_t i = which++; i < up.size() && !stop; i = which++) {
            if (!up[i].model || up[i].model->meshes.empty()) continue;
            up[i].prep = rn::prepare_world_model_shared(*up[i].model, true);
            if (!order.plain_only) up[i].parts = rn::cut_actor_shared(*up[i].model);
        }
    });
    if (stop) return;
    if (!order.plain_only) rn::WorldView::prepare_offscreen();
    draw_later([this, up, pictures, held = std::make_shared<std::unique_ptr<StagePlay>>(std::move(next)), show, act, reach, tall]() mutable {
        for (const Textures& t : pictures) view.add_textures(t);
        for (const Upload& u : up)
            if (u.prep) *u.gpu = view.add_actor_model(*u.model, *u.prep);
        play = std::move(*held);
        if (!order.plain_only)
            if (rn::WorldView* game = view.open_game(castlemist::world::WorldScene{})) {
                for (const Upload& u : up)
                    if (u.gpu && *u.gpu >= 0 && u.parts && !u.model->gameMaterials.empty()) game->add_actor(*u.gpu, *u.parts, u.model);
                game_ready = true;
            }
        post([show, act, clips = act ? std::vector<fx::EffectClip>() : play->clips_heard(*show), ready = game_ready, out = left_out, tall, dummy = play->alone ? 1.f : play->dummy.height, reach, inside = play->inside()](SkillStage& s) {
            s.show_ = show;
            s.act_ = act;
            s.effect_clips_ = clips;
            s.state_.ready = true;
            s.state_.loading = false;
            s.state_.look_ready = ready;
            s.state_.left_out = out;
            s.state_.height = tall;
            s.state_.dummy_height = dummy;
            s.state_.reach = reach;
            s.state_.inside = inside;
            s.state_.phase.clear();
            ++s.state_.content;
        });
    });
}

// ----------------------------------------------------------------- the stage --

namespace {
/// Kept from one skill to the next: the parts of the body stay in memory.
std::shared_ptr<Composer> shared_composer() {
    static std::weak_ptr<Composer> last;
    static std::mutex m;
    std::lock_guard<std::mutex> lock(m);
    auto c = last.lock();
    if (!c) last = c = std::make_shared<Composer>();
    return c;
}
} // namespace

SkillStage::SkillStage(Env env) : env_(std::move(env)), alive_(std::make_shared<bool>(true)) {}

SkillStage::~SkillStage() {
    env_.changed = nullptr;
    close();
    alive_.reset();
}

bool SkillStage::idle() { return g_threads.load() == 0; }

bool SkillStage::start(std::shared_ptr<Scene> scene, void (Scene::*run)()) {
    try {
        std::thread([s = std::move(scene), run]() mutable {
            LiveThread live;
            try {
                (s.get()->*run)();
            } catch (const std::exception& e) {
                if (!s->stop) s->fail(std::string("The skill did not load: ") + e.what());
            } catch (...) {
                if (!s->stop) s->fail("The skill did not load.");
            }
            s->cv.notify_all();
            s.reset();
        }).detach();
    } catch (const std::system_error&) {
        return false;
    }
    return true;
}

void SkillStage::set_rounds(int rounds) {
    if (!scene_ || !act_) return;
    // The scene's own thread has the effects' models.
    scene_->draw_later([scene = scene_.get(), rounds] {
        if (!scene->play) return;
        const auto act = std::make_shared<const fx::ActShow>(scene->act_show(scene->play.get(), rounds));
        const std::shared_ptr<const fx::SkillShow> show(act, &act->show);
        scene->play->set_show(show);
        scene->post([act, show](SkillStage& s) {
            s.act_ = act;
            s.show_ = show;
            ++s.state_.content;
        });
    });
}

std::shared_ptr<ModelPreview> stage_act_body(const std::string& dat_path, StageOrder order, const std::atomic<bool>* cancel, std::string& why) {
    if (!order.act) return nullptr;
    order.skills.clear();
    order.main.reset(), order.off.reset();
    order.plain_only = false;
    try {
        SkillStage::Scene scene;
        scene.order = std::move(order);
        scene.dat_path = dat_path;
        scene.composer = shared_composer();
        scene.exports = true;
        scene.cancel = cancel;
        scene.dat = std::make_shared<Gw2Dat>();
        load_dat_file(*scene.dat, dat_path);
        const std::shared_ptr<const Moves> moves = read_moves(*scene.dat, dat_path);
        uint32_t rig = 0;
        auto body = scene.load_body(*moves, {}, rig);
        if (!body || body->meshes.empty()) {
            why = "the body did not load";
            return nullptr;
        }
        const ActFound found = act_find(*scene.order.act, moves->fallbacks, *body);
        if (found.at.empty()) {
            why = "this body does not have the move";
            return nullptr;
        }
        // A creature comes with all it can do.
        std::vector<char> keep(body->animClips.size(), 0);
        for (const int i : found.at) keep[static_cast<size_t>(i)] = 1;
        rp::keep_clips(*body, keep);
        return body;
    } catch (const std::exception& e) {
        why = e.what();
        return nullptr;
    }
}

void SkillStage::open(StageOrder order) {
    if (order.act) {   // one body that does it, as a skill without a number
        order.book = std::make_shared<const fx::SkillBook>();
        order.own = {fx::BookSkill{}};
        order.skills = {0};
        order.fight.reset();
    }
    const auto composer = scene_ ? scene_->composer : shared_composer();
    const rn::WorldShading look = state_.look;
    close();
    state_.look = look;
    order_ = std::move(order);
    state_.open = state_.loading = true;
    state_.phase = "Opening the archive";
    scene_ = std::make_shared<Scene>();
    scene_->order = order_;
    scene_->look = look;
    scene_->dat_path = env_.dat_path;
    scene_->composer = composer;
    if (env_.hold_map) scene_->map = env_.hold_map();
    scene_->post = [post = env_.post, alive = std::weak_ptr<bool>(alive_), scene = std::weak_ptr<Scene>(scene_), this](std::function<void(SkillStage&)> f) {
        post([this, alive, scene, f = std::move(f)] {
            if (alive.expired()) return;
            const auto s = scene.lock();
            if (!s || s != scene_) return;
            f(*this);
            if (env_.changed) env_.changed();
        });
    };
    if (!order_.book || !env_.post || !start(scene_, &Scene::draw_loop) || !start(scene_, &Scene::load)) {
        close();
        state_.open = true;
        state_.error = "The 3D view did not start.";
    }
    if (env_.changed) env_.changed();
}

void SkillStage::close() {
    if (scene_) {
        {
            std::lock_guard<std::mutex> lock(scene_->m);
            scene_->stop = true;
        }
        scene_->cv.notify_all();
        scene_.reset();
    }
    show_.reset();
    act_.reset();
    effect_clips_.clear();
    const rn::WorldShading look = state_.look;
    state_ = {};
    state_.look = look;
}

void SkillStage::want(const StageShot& shot) {
    if (!scene_ || !state_.ready) return;
    {
        std::lock_guard<std::mutex> lock(scene_->m);
        scene_->shot = shot;
        scene_->has_shot = true;
    }
    scene_->cv.notify_one();
}

void SkillStage::set_look(rn::WorldShading look) {
    state_.look = look;
    if (scene_) scene_->look = look;
    ++state_.content;
    if (env_.changed) env_.changed();
}

} // namespace castlemist::ui::shell
