/// @file
/// @brief The cinematic viewer's 3D view without its window (castlemist/ui/cinematic_player.h).

#include "castlemist/ui/cinematic_player.h"
#include "castlemist/ui/shell_map_names.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>

#include "castlemist/core/env.h"
#include "castlemist/exportgltf/sky_export.h"
#include "castlemist/exportgltf/world_lods.h"
#include "castlemist/extract/cloth_mesh.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/render/cine_view.h"
#include "castlemist/render/world_sky.h"
#include "castlemist/world/anim.h"
#include "castlemist/world/load_world.h"
#include "castlemist/world/map_states.h"
#include "castlemist/world/prop_swaps.h"
#include "castlemist/world/zone_tint.h"

#include "detail/app_state.h"
#include "detail/cinematic_scene.h"
#include "detail/map_window.h"

namespace castlemist::ui::shell {
namespace {

namespace ex = castlemist::extract;
namespace rn = castlemist::render;
namespace wd = castlemist::world;
using Clock = std::chrono::steady_clock;

constexpr size_t kMostProps = 2500;            ///< map models loaded, the nearest to the scene first
constexpr float kMapFar = 60000.0f;

std::atomic<int> g_live{0};  ///< the players' threads

std::string plural(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

std::string narrow(const std::wstring& s) {
    std::string out;
    for (const wchar_t c : s) out += c < 128 ? static_cast<char>(c) : '?';
    return out;
}

template <class T>
void keep(std::vector<T>& v, const std::vector<int>& which) {
    if (v.empty()) return;
    std::vector<T> out;
    for (int i : which) out.push_back(static_cast<size_t>(i) < v.size() ? std::move(v[static_cast<size_t>(i)]) : T{});
    v = std::move(out);
}

/// Takes out the cloth no one of @p clips ever shows, such as the other looks of a banner.
void drop_unseen_cloth(ModelPreview& m, std::vector<uint64_t> clips) {
    if (clips.empty()) clips.push_back(0);   // at rest
    const auto unseen = [&](const ModelMeshCPU& mesh) {
        return ex::is_cloth_mesh(mesh) && std::all_of(clips.begin(), clips.end(), [&](uint64_t c) {
                   const std::vector<int> h = castlemist::exportgltf::placed_hidden_parts(m, c);
                   return std::binary_search(h.begin(), h.end(), mesh.sourceIndex);
               });
    };
    std::vector<int> gone;
    for (const ModelMeshCPU& mesh : m.meshes)
        if (unseen(mesh)) gone.push_back(mesh.sourceIndex);
    std::erase_if(m.meshes, [&](const ModelMeshCPU& mesh) { return std::count(gone.begin(), gone.end(), mesh.sourceIndex) != 0; });
}

std::vector<uint64_t> clips_of(const ex::CinematicPlay& p, const ActorKey& key) {
    std::set<uint64_t> out;
    for (const ex::CinePlayActor& a : p.actors)
        if (a.fileId == key.first && a.animFileId == key.second && p.plays(a))
            for (const ex::CinePlayClip& c : a.clips)
                if (c.clip) out.insert(c.clip);
    return {out.begin(), out.end()};
}

/// @p from's clips after @p m's own.
void add_clips(ModelPreview& m, const ModelPreview& from) {
    const size_t own = std::min(m.animClips.size(), m.animClipTokens.size());
    m.animClips.resize(own);
    m.animClipTokens.resize(own);
    m.animClipVis.resize(own);
    for (size_t i = 0; i < std::min(from.animClips.size(), from.animClipTokens.size()); ++i) {
        m.animClips.push_back(from.animClips[i]);
        m.animClipTokens.push_back(from.animClipTokens[i]);
        m.animClipVis.push_back(i < from.animClipVis.size() ? from.animClipVis[i] : ex::ClipVisTracks{});
    }
    m.animClipEffectTracks.resize(m.animClips.size());   // another file's name bones of its own
}

} // namespace

/// The far stand-ins lie over the real meshes: not drawn beside them. A mesh with no material is an editor helper
/// (`actionpoint`, `scaleref`): no other view draws it, and one of them put the whole model into plain materials.
void cine_drop_standins(ModelPreview& m) {
    if (!m.materials.empty())
        std::erase_if(m.meshes, [&](const ModelMeshCPU& x) { return x.materialIndex >= m.materials.size(); });
    const auto standin = [](const ModelMeshCPU& x) { return ex::mesh_is_lod_proxy(x); };
    if (!std::all_of(m.meshes.begin(), m.meshes.end(), standin)) std::erase_if(m.meshes, standin);
}

/// The model's diffuse textures, each once.
std::vector<uint32_t> cine_diffuse_files(const ModelPreview& m) {
    std::vector<uint32_t> out;
    for (const ModelMaterialCPU& mat : m.materials) {
        if (mat.diffuseTex < 0 || mat.diffuseUv > 1 || static_cast<size_t>(mat.diffuseTex) >= m.textures.size()) continue;
        const uint32_t id = m.textures[static_cast<size_t>(mat.diffuseTex)].fileId;
        if (id && std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
    }
    return out;
}

std::shared_ptr<const CappedTexture> cine_decode(Gw2Dat& dat, uint32_t id, int most) {
    auto t = std::make_shared<CappedTexture>();
    decode_texture_capped(dat, id, most, *t);
    return t;
}

CineClipPose cine_clip_pose(const std::vector<double>& durations, double time, bool once) {
    if (durations.empty()) return {};
    double t = std::isfinite(time) ? std::max(time, 0.0) : 0.0;
    const auto length = [&](size_t i) { return std::isfinite(durations[i]) ? std::max(durations[i], 0.0) : 0.0; };
    const size_t last = durations.size() - 1;
    for (size_t i = 0; i < last; ++i) {
        if (t < length(i)) return {static_cast<int>(i), t};
        t -= length(i);
    }
    const double d = length(last);
    if (once) t = std::min(t, d);
    else t = d > 0.0 ? std::fmod(t, d) : 0.0;
    return {static_cast<int>(last), t};
}

std::vector<int> cine_find_clips(const std::vector<uint64_t>& names, size_t own, uint64_t token) {
    const auto split = names.begin() + static_cast<std::ptrdiff_t>(std::min(own, names.size()));
    std::vector<int> found = wd::resolve_prop_sequence({names.begin(), split}, token);
    if (!found.empty()) return found;
    found = wd::resolve_prop_sequence({split, names.end()}, token);
    for (int& k : found) k += static_cast<int>(split - names.begin());
    return found;
}

std::string cine_missing(const ex::CinematicPlay& play, const CineLoadFacts& f) {
    std::vector<std::string> parts;
    int nobody = 0, elsewhere = 0, follows = 0;
    for (const ex::CinePlayActor& a : play.actors) {
        if (!a.fileId) ++nobody;
        else if (!play.plays(a)) ++elsewhere;
    }
    for (const ex::CinePlayCamera& c : play.cameras) follows += c.follows;
    if (nobody) parts.push_back(plural(nobody, "actor", "actors") + " (your character, or one the game picks)");
    if (f.models_failed) parts.push_back(plural(f.models_failed, "actor model", "actor models") + " that did not load");
    if (f.models_empty) parts.push_back(plural(f.models_empty, "actor model", "actor models") + " made of effects only");
    if (f.clips_missing) parts.push_back(plural(f.clips_missing, "animation", "animations") + " the models do not have");
    if (elsewhere)
        parts.push_back(plural(elsewhere, "model", "models") + (play.in_map() ? " drawn flat over the screen" : " out in the map"));
    if (play.images) parts.push_back(plural(play.images, "picture", "pictures") + " laid over the screen");
    if (play.videos) parts.push_back(plural(play.videos, "movie", "movies") + " laid over the screen");
    if (f.map_wanted && !f.map_loaded && !f.map_why.empty()) parts.push_back("the map (" + f.map_why + "; a plain floor stands in)");
    if (f.props_failed) parts.push_back(plural(f.props_failed, "map model", "map models") + " that did not load");
    if (f.props_left)
        parts.push_back(plural(f.props_left, "map model", "map models") + (f.cancelled ? " (you stopped the loading)" : " far away"));
    std::string out;
    for (const std::string& p : parts) out += (out.empty() ? "Not shown: " : "; ") + p;
    if (!out.empty()) out += ".";
    const auto also = [&](const std::string& s) { out += (out.empty() ? "" : " ") + s; };
    if (play.cameras.empty()) also("The file has no camera for this scene: you look at it from the front.");
    if (follows) also(plural(follows, "camera follows", "cameras follow") + std::string(" a target in the game; here it only moves along its path."));
    return out;
}

std::string cine_nothing_to_show(const ex::CinematicPlay& play, const std::string& map_why) {
    if (!play.ok) return play.why.empty() ? "This scene did not read." : play.why;
    for (const ex::CinePlayActor& a : play.actors)
        if (a.fileId && play.plays(a)) return {};
    if (!play.in_map() || play.cameras.empty()) return "This scene has no camera and no models to show in 3D.";
    if (play.map.empty()) return "This scene names no map and no models, so there is nothing to show in 3D.";
    if (!map_why.empty()) return "This scene shows only its map, and the map is missing: " + map_why + ".";
    return {};
}

namespace {
/// Numbers a picture can be drawn with, whatever a damaged file says.
void tame(rn::WorldCamera& c) {
    constexpr float kFar = 1e7f;  // far past any map
    const auto unit = [](float (&v)[3], float x, float y, float z) {
        const float n = std::hypot(v[0], v[1], v[2]);
        if (std::isfinite(n) && n > 1e-6f) return;
        v[0] = x, v[1] = y, v[2] = z;
    };
    for (float& p : c.pos) p = std::isfinite(p) ? std::clamp(p, -kFar, kFar) : 0.0f;
    unit(c.fwd, 1, 0, 0);
    unit(c.up, 0, 0, -1);
    c.fovY = std::isfinite(c.fovY) ? std::clamp(c.fovY, 0.01f, 3.0f) : 1.15f;
    c.farDist = std::isfinite(c.farDist) ? std::clamp(c.farDist, 1.0f, kFar) : 40000.0f;
}
} // namespace

bool cine_scene_camera(const ex::CinematicPlay& play, double time, rn::WorldCamera& out) {
    const int c = play.camera_at(time);
    if (c < 0 || static_cast<size_t>(c) >= play.cameras.size()) return false;
    const ex::CineCameraPose p = play.cameras[static_cast<size_t>(c)].at(time);
    for (size_t k = 0; k < 3; ++k) {
        out.pos[k] = p.pos[k];
        out.fwd[k] = p.forward[k];
        out.up[k] = p.up[k];
    }
    out.fovY = p.fovY;
    tame(out);
    return true;
}

bool cine_jumps(const ex::CinematicPlay& play, double before, double now) {
    constexpr double kLongest = 1.0;     // seconds between two pictures of one run, on a slow computer
    constexpr double kStep = 1.0 / 30;
    constexpr double kBeside = 0.1;      // seconds from a step to the ones it is held against
    constexpr float kFast = 9000.0f;     // units a second. A few flights are faster (up to 33,000), but they gather speed
    constexpr float kSudden = 4.0f;      // ... and a cut is this much faster than what is beside it
    if (!(now >= before) || now - before > kLongest) return true;
    if (now == before) return false;
    const int camera = play.camera_at(now);
    if (play.camera_at(before) != camera) return true;
    const auto speed = [&](double from, double to) {
        rn::WorldCamera a, b;
        if (play.camera_at(from) != camera || play.camera_at(to) != camera || !cine_scene_camera(play, from, a) || !cine_scene_camera(play, to, b)) return 0.0f;
        return std::hypot(b.pos[0] - a.pos[0], b.pos[1] - a.pos[1], b.pos[2] - a.pos[2]) / static_cast<float>(to - from);
    };
    // Whole steps, so that the answer does not hang on how many pictures a second there are.
    for (double t = std::floor(before / kStep) * kStep; t < now; t += kStep) {
        const double from = std::max(0.0, t), to = t + kStep;
        if (to <= before) continue;
        const float here = speed(from, to);
        if (here > kFast && here > kSudden * std::min(speed(std::max(0.0, from - kBeside - kStep), std::max(kStep / 2, from - kBeside)), speed(to + kBeside, to + kBeside + kStep))) return true;
    }
    return false;
}

// ------------------------------------------------------------------ the scene --

void cine_share_work(const std::function<void()>& work) {
    // Half the processor at most: the picture and the rest of the computer go on.
    const int helpers = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) / 2, 1, 12);
    std::vector<std::thread> pool;
    for (int i = 1; i < helpers; ++i) {
        try {
            pool.emplace_back([&] {
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                try {
                    work();
                } catch (...) {
                }
            });
        } catch (const std::system_error&) {
            break;
        }
    }
    try {
        work();
    } catch (...) {
    }
    for (std::thread& t : pool) t.join();
}

void CinematicPlayer::Scene::draw_later(std::function<void()> f, size_t bytes) {
    std::unique_lock<std::mutex> lock(m);
    if (bytes) room.wait(lock, [&] { return stop || pending == 0 || pending + bytes <= kPendingBytes; });
    if (stop) return;
    pending += bytes;
    todo.push_back([this, f = std::move(f), bytes] {
        f();
        if (!bytes) return;
        {
            std::lock_guard<std::mutex> l(m);
            pending -= bytes;
        }
        room.notify_all();
    });
    lock.unlock();
    cv.notify_one();
}

void CinematicPlayer::Scene::fail(const std::string& why) {
    post([why](CinematicPlayer& p) {
        p.state_.error = why;
        p.state_.loading = false;
    });
}

void CinematicPlayer::Scene::phase(const std::string& text) {
    post([text](CinematicPlayer& p) { p.state_.phase = text; });
}

std::shared_ptr<const CappedTexture> CinematicPlayer::Scene::decode_actor(uint32_t id) { return cine_decode(*dat, id, kActorTexture); }

std::shared_ptr<const CappedTexture> CinematicPlayer::Scene::decode_map(uint32_t id) {
    int cap = rn::WorldMaterialSettings{}.maxTextureSize;
    {
        std::lock_guard<std::mutex> lock(claims_m);
        if (spent > kTextureBudget) cap /= 4;
    }
    auto t = cine_decode(*dat, id, cap);
    std::lock_guard<std::mutex> lock(claims_m);
    spent += t->bytes();
    return t;
}

std::vector<uint32_t> CinematicPlayer::Scene::files_of(uint32_t model, const wd::BlitSlots& slots, uint32_t own) const {
    std::vector<uint32_t> out{own};
    if (model < swaps.ofModel.size() && !slots.empty())
        for (uint32_t k : swaps.ofModel[model]) out.push_back(wd::swapped_texture(slots, own, swaps.sets[k].blit));
    return out;
}

void cine_add_lamps(const ModelPreview& m, int clip, double seconds, const std::vector<float>& palette,
                    const std::array<float, 16>& world, float opacity, std::vector<rn::CineLamp>& out) {
    if (m.effectLights.empty()) return;
    const auto moved = [](const std::array<float, 3>& p, const float* by) {
        std::array<float, 3> o{};
        for (size_t k = 0; k < 3; ++k) o[k] = p[0] * by[k] + p[1] * by[4 + k] + p[2] * by[8 + k] + by[12 + k];
        return o;
    };
    for (const EffectLightCPU& l : rn::clip_lights(m, clip, static_cast<float>(seconds))) {
        rn::CineLamp lamp;
        std::array<float, 3> at{l.pos[0], l.pos[1], l.pos[2]};
        if (const size_t bone = static_cast<size_t>(l.boneJoint) * 16; l.boneJoint >= 0 && bone + 16 <= palette.size()) at = moved(at, &palette[bone]);
        lamp.pos = moved(at, world.data());
        for (size_t k = 0; k < 3; ++k) lamp.color[k] = l.color[k] * l.intensity * std::clamp(opacity, 0.0f, 1.0f);
        lamp.full = l.nearDistance;
        lamp.reach = l.farDistance;
        out.push_back(lamp);
    }
}

rn::PictureLook CinematicPlayer::Scene::picture() const {
    if (look != rn::WorldShading::InGame || !play.in_map()) return rn::PictureLook::Low;
    return finish ? finish() : rn::PictureLook::Medium;
}

void CinematicPlayer::Scene::take_shot(const CineShot& s) {
    rn::CineFrame f;
    f.camera = s.camera;
    tame(f.camera);
    f.time = s.time;
    f.jump = cine_jumps(play, last_time, s.time);
    f.floor = floor;
    f.floor_at = floor_at;
    f.floor_cell = floor_cell;
    f.picture = picture();
    if (!play.adjusts_light(s.time)) f.steps_off = rn::kStepEye;
    if (s.fades) f.curtain = play.fade_at(s.time);
    if (!play.lights.empty()) {
        std::array<float, 3> sum{};
        for (const ex::CinePlayLight& l : play.lights) {
            const auto c = l.at(s.time);
            for (size_t k = 0; k < 3; ++k) sum[k] += c[k];
        }
        // Never quite dark: the lights' directions are not known, so they cannot be placed.
        for (size_t k = 0; k < 3; ++k) f.light[k] = std::clamp(sum[k], 0.15f, 1.5f);
    }
    for (const ex::CinePlayActor& a : play.actors) {
        if (!a.fileId || !play.plays(a) || !a.visible(s.time)) continue;
        const auto it = models.find({a.fileId, a.animFileId});
        if (it == models.end() || it->second.gpu < 0) continue;
        ActorModel& am = it->second;
        rn::CineActorDraw d;
        d.model = am.gpu;
        d.world = a.matrix(s.time);
        d.opacity = a.opacity_at(s.time);
        d.casts = !a.screen;
        if (d.opacity <= 0.0f) continue;
        const auto pose = [&](int command, double t) -> CineClipPose {
            if (command < 0 || static_cast<size_t>(command) >= a.clips.size()) return {};
            const ex::CinePlayClip& c = a.clips[static_cast<size_t>(command)];
            const auto found = am.clips.find(c.clip);
            if (found == am.clips.end()) return {};
            std::vector<double> lengths;
            for (int k : found->second) lengths.push_back(am.model->animClips[static_cast<size_t>(k)].duration);
            CineClipPose p = cine_clip_pose(lengths, t, c.once);
            if (p.clip >= 0) p.clip = found->second[static_cast<size_t>(p.clip)];
            return p;
        };
        const ex::CineClipAt at = a.clip_at(s.time);
        const CineClipPose now = pose(at.command, at.time);
        const CineClipPose old = at.weight < 1.0f ? pose(at.command - 1, at.before) : CineClipPose{};
        d.palette = rn::actor_palette(*am.model, now.clip, now.seconds, at.weight, old.clip, old.seconds);
        if (f.picture != rn::PictureLook::Low) cine_add_lamps(*am.model, now.clip, now.seconds, d.palette, d.world, d.opacity, f.lamps);
        std::vector<ex::ClipShare> plays = {{now.clip, static_cast<float>(now.seconds), at.weight}};
        if (now.clip >= 0 && old.clip >= 0) plays.push_back({old.clip, static_cast<float>(old.seconds), 1.0f - at.weight});
        am.parts.update(plays);
        for (size_t i = 0; i < am.parts.size(); ++i)
            if (!am.parts.shown(i)) d.hidden.push_back(static_cast<int>(am.parts.slot(i)));
        std::sort(d.hidden.begin(), d.hidden.end());
        f.actors.push_back(std::move(d));
    }
    CinePicture pic;
    pic.time = s.time;
    pic.width = s.width;
    pic.height = s.height;
    const rn::WorldShading want = look;
    view.set_look(rn::world_shading_uses_game(want) && !game_ready ? rn::WorldShading::Materials : want);
    if (!view.render(f, s.width, s.height, pic.rgba)) pic.rgba.clear();
    last = f.camera;
    last_time = s.time;
    if (view.changing()) post([](CinematicPlayer& p) { ++p.state_.content; });   // also while it is paused
    if (view.game() && rn::world_shading_uses_game(view.look())) {
        shown = built();
        building = true;   // the camera may see something new
    }
    // Always an answer: who asked waits for it.
    post([pic = std::make_shared<CinePicture>(std::move(pic))](CinematicPlayer& p) {
        if (p.env_.picture) p.env_.picture(std::move(*pic));
    });
    if (!view.lost()) return;
    stop = true;
    view.close();  // a new device may need the old one gone
    post([](CinematicPlayer& p) { p.card_lost(); });
}

void CinematicPlayer::Scene::draw_loop() {
    if (!view.create()) {
        stop = true;
        room.notify_all();
        fail("Direct3D 11 did not start, so there is no 3D view.");
        return;
    }
    while (!stop) {
        std::function<void()> job;
        CineShot s;
        bool draw = false, build = false;
        {
            std::unique_lock<std::mutex> lock(m);
            if (!building) cv.wait(lock, [&] { return stop || !todo.empty() || has_shot; });
            if (stop) break;
            // Loading goes on between pictures: a slice of it, then the picture asked for.
            if (has_shot && todo.empty()) {
                s = shot;
                has_shot = false;
                draw = true;
            } else if (todo.empty()) {
                build = true;
            }
        }
        if (build) {
            building = build_some();
            continue;
        }
        if (!draw) {
            const auto until = Clock::now() + std::chrono::milliseconds(25);
            do {
                {
                    std::lock_guard<std::mutex> lock(m);
                    if (todo.empty()) break;
                    job = std::move(todo.front());
                    todo.pop_front();
                }
                job();
            } while (!stop && Clock::now() < until);
            std::lock_guard<std::mutex> lock(m);
            if (has_shot) {
                s = shot;
                has_shot = false;
                draw = true;
            }
        }
        if (draw && !stop) take_shot(s);
    }
    room.notify_all();
    // What was queued holds this scene's data only: dropped with it.
    std::deque<std::function<void()>> rest;
    std::lock_guard<std::mutex> lock(m);
    rest.swap(todo);
}

void CinematicPlayer::Scene::load_actors(CineLoadFacts& facts) {
    std::vector<ActorKey> files;
    std::map<ActorKey, int> uses;
    std::map<uint32_t, std::shared_ptr<const ModelPreview>> banks;   // the files of further clips
    for (const ex::CinePlayActor& a : play.actors)
        if (a.fileId && play.plays(a) && !uses[{a.fileId, a.animFileId}]++) files.emplace_back(a.fileId, a.animFileId);
    struct Size {
        std::array<float, 3> center{};
        float radius = 0.0f;
    };
    std::map<ActorKey, Size> sizes;
    MaterialBlendWords words;
    for (size_t i = 0; i < files.size() && !quit(); ++i) {
        phase("Loading the actors: " + std::to_string(i + 1) + " of " + std::to_string(files.size()));
        const ActorKey key = files[i];
        const uint32_t id = key.first;
        ActorModel am;
        std::shared_ptr<const rn::PreparedModel> prep;
        std::vector<std::shared_ptr<const CappedTexture>> textures;
        size_t bytes = 0;
        try {
            ModelLoadOptions opts{/*wantGame=*/false, /*decodeTextures=*/false};
            opts.blendWords = &words;
            opts.parallel = true;  // a character has up to some 70 animation files
            opts.clothMeshes = true;
            am.model = load_model_by_fileid(*dat, id, opts);
            if (am.model) cine_drop_standins(*am.model);
            if (am.model && am.model->meshes.empty()) {
                ++facts.models_empty;
                continue;
            }
            if (am.model) {
                ModelPreview& m = *am.model;
                add_clips(m, {});
                const size_t own = m.animClips.size();
                if (key.second && key.second != id) {
                    if (!banks.count(key.second)) {
                        try {
                            opts.clothMeshes = false;
                            banks[key.second] = load_model_by_fileid(*dat, key.second, opts);
                        } catch (...) {
                            banks[key.second] = nullptr;
                        }
                    }
                    if (banks[key.second]) add_clips(m, *banks[key.second]);
                }
                const std::vector<uint64_t> tokens = clips_of(play, key);
                const int at_rest = ex::rest_visibility_clip(m.animClips.size(), [&](size_t c) { return m.animClips[c].name; });
                std::vector<int> used;
                for (const uint64_t token : tokens) {
                    std::vector<int> found = cine_find_clips(m.animClipTokens, own, token);
                    if (found.empty()) {
                        ++facts.clips_missing;
                        continue;
                    }
                    for (int& k : found) {
                        const auto at = std::find(used.begin(), used.end(), k);
                        const int slot = static_cast<int>(at - used.begin());
                        if (at == used.end()) used.push_back(k);
                        k = slot;
                    }
                    am.clips.emplace(token, std::move(found));
                }
                drop_unseen_cloth(m, tokens);
                int rest_slot = -1;
                if (at_rest >= 0) {
                    const auto at = std::find(used.begin(), used.end(), at_rest);
                    rest_slot = static_cast<int>(at - used.begin());
                    if (at == used.end()) used.push_back(at_rest);
                }
                keep(m.animClips, used);
                keep(m.animClipTokens, used);
                keep(m.animClipVis, used);
                keep(m.animClipEffectTracks, used);
                m.animClipMoveSpeed.clear();
                m.animClipConsts.clear();
                m.animClipUvs.clear();
                for (const ModelMeshCPU& mesh : m.meshes)
                    am.parts.add(static_cast<uint32_t>(mesh.sourceIndex), mesh.visBone, ex::mesh_is_lod_proxy(mesh));
                am.parts.set_clips(m.animClipVis, rest_slot);
                prep = rn::prepare_world_model_shared(m, true);
                for (const uint32_t t : cine_diffuse_files(m)) {
                    if (quit()) break;
                    if (!claim(t)) continue;
                    textures.push_back(decode_actor(t));
                    bytes += textures.back()->bytes();
                }
                Size s;
                std::copy_n(m.center, 3, s.center.begin());
                s.radius = m.radius;
                if (std::isfinite(s.radius) && s.radius > 0.0f) sizes[key] = s;
            }
        } catch (...) {
            am.model.reset();
        }
        if (!am.model || !prep) {
            facts.models_failed += 1;
            continue;
        }
        draw_later([this, key, am, prep, textures]() mutable {
            view.add_textures(textures);
            am.gpu = view.add_actor_model(*am.model, *prep);
            models[key] = std::move(am);
        }, bytes);
    }
    // A camera that sees them all, and the floor under them, at the time most are on show.
    int best = 0;
    double when = 0.0;
    constexpr int kSteps = 60;
    for (int i = 0; i <= kSteps; ++i) {
        const double t = play.length * i / kSteps;
        int n = 0;
        for (const ex::CinePlayActor& a : play.actors) n += sizes.count({a.fileId, a.animFileId}) && play.plays(a) && a.visible(t) && a.opacity_at(t) > 0.0f;
        if (n > best) best = n, when = t;
    }
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, ground = -1e30f;
    for (const ex::CinePlayActor& a : play.actors) {
        const auto s = sizes.find({a.fileId, a.animFileId});
        if (s == sizes.end() || !play.plays(a) || (best && !a.visible(when))) continue;
        const std::array<float, 16> w = a.matrix(when);
        const float r = s->second.radius * std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
        for (int k = 0; k < 3; ++k) {
            const auto& c = s->second.center;
            const float at = w[k] * c[0] + w[4 + k] * c[1] + w[8 + k] * c[2] + w[12 + k];
            if (!std::isfinite(at) || !std::isfinite(r)) continue;
            lo[k] = std::min(lo[k], at - r);
            hi[k] = std::max(hi[k], at + r);
        }
        if (std::isfinite(w[14])) ground = std::max(ground, w[14]);
    }
    if (lo[0] > hi[0] || lo[1] > hi[1] || lo[2] > hi[2]) return;
    rn::WorldCamera front;
    float size = 0.0f;
    for (int k = 0; k < 3; ++k) size = std::max(size, (hi[k] - lo[k]) / 2);
    size = std::clamp(size, 1.0f, 1e6f);
    // Actors on a screen layer face the viewer who looks along +Y.
    front.fwd[0] = 0;
    front.fwd[1] = 1;
    for (int k = 0; k < 3; ++k) front.pos[k] = (lo[k] + hi[k]) / 2;
    front.fovY = 0.7f;
    front.pos[1] -= size / std::tan(front.fovY / 2) * 1.05f;
    front.farDist = std::clamp(size * 60.0f, 4000.0f, 400000.0f);
    const float cell = std::pow(10.0f, std::floor(std::log10(size)));
    // Things on a screen layer can hang from their place: the floor is never over the one who looks.
    const std::array<float, 3> at{(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, play.in_map() ? ground : std::max(ground, hi[2])};
    draw_later([this, at, cell] {
        floor_at = at;
        floor_cell = cell;
    });
    post([front, size](CinematicPlayer& p) {
        p.state_.front = front;
        p.state_.size = size;
    });
}

/// The map's models with a placement, those nearest to where the cameras and actors go first.
std::vector<uint32_t> CinematicPlayer::Scene::props_by_distance(const wd::WorldScene& s) const {
    std::vector<std::array<float, 3>> at;
    constexpr int kSteps = 24;
    for (int i = 0; i <= kSteps; ++i) {
        rn::WorldCamera c;
        if (cine_scene_camera(play, play.length * i / kSteps, c)) at.push_back({c.pos[0], c.pos[1], c.pos[2]});
    }
    for (const ex::CinePlayActor& a : play.actors)
        if (a.fileId && play.plays(a)) {
            const auto w = a.matrix(play.length / 2);
            at.push_back({w[12], w[13], w[14]});
        }
    std::vector<float> d(s.models.size(), 1e30f);
    const auto see = [&](uint32_t model, const float w[16]) {
        if (model >= d.size()) return;
        for (const auto& p : at) {
            const float x = w[12] - p[0], y = w[13] - p[1], z = w[14] - p[2];
            const float q = x * x + y * y + z * z;
            if (q < d[model]) d[model] = q;
        }
    };
    for (const wd::PropInstance& p : s.props) see(p.model, p.world);
    for (const wd::ZoneInstance& z : s.zones.instances)
        if (z.source == wd::ZoneSource::Collider) see(z.model, z.world);
    std::vector<uint32_t> order;
    for (uint32_t i = 0; i < d.size(); ++i)
        if (d[i] < 1e30f) order.push_back(i);
    std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return d[a] < d[b]; });
    return order;
}

void CinematicPlayer::Scene::load_map(uint32_t file, CineLoadFacts& facts) {
    phase("Reading the map");
    const auto tpl = castlemist::tpl::get_or_auto_load();
    if (!tpl) throw std::runtime_error("no struct template");
    // On a normal day: nothing we know of in a cinematic picks a state of its map.
    const auto scene = [&] {
        auto s = std::make_shared<wd::WorldScene>(wd::load_world(*dat, file, *tpl));
        std::string why;
        wd::keep_state(*s, *dat, "normal", why, 8, [&] { return quit(); });
        return std::shared_ptr<const wd::WorldScene>(std::move(s));
    }();
    if (quit()) return;
    if (!scene->terrain.present && scene->props.empty()) throw std::runtime_error("its file has no ground and no props");
    draw_later([this, scene] {
        view.set_world(*scene);
        map = true;
        floor = false;
    });
    facts.map_loaded = true;
    post([](CinematicPlayer& p) {
        p.state_.map = true;
        ++p.state_.content;
    });

    phase("Loading the sky");
    try {
        castlemist::exportgltf::sky::SkyInputs in;
        in.sky = scene->environment.sky;
        in.mapFileId = file;
        castlemist::exportgltf::sky::load_sky_textures(*dat, *tpl, in, true);
        if (quit()) return;
        std::vector<std::string> warnings;
        auto modes = std::make_shared<std::vector<rn::WorldSkyImage>>(rn::bake_world_sky(in, 2048, warnings, true));
        draw_later([this, modes] { view.set_sky(*modes); });
    } catch (...) {  // no sky: a plain background
    }

    const std::vector<uint32_t> ground = rn::world_texture_ids(*scene, rn::WorldMaterialSettings{});
    order = props_by_distance(*scene);
    if (order.size() > kMostProps) {
        facts.props_left = static_cast<int>(order.size() - kMostProps);
        order.resize(kMostProps);
    }
    swaps = wd::prop_swaps(*scene);
    world = scene;
    world_file = file;
    // Each model's clips, 0 for a placement without one.
    std::vector<std::vector<uint64_t>> clips(scene->models.size());
    const auto uses = [&](uint32_t model, uint64_t clip) {
        if (model >= clips.size()) return;
        auto& c = clips[model];
        if (std::find(c.begin(), c.end(), clip) == c.end()) c.push_back(clip);
    };
    for (const wd::PropInstance& p : scene->props) uses(p.model, p.animSequence);
    for (const wd::ZoneInstance& z : scene->zones.instances)
        if (z.source == wd::ZoneSource::Collider) uses(z.model, 0);
    // The clip each placement plays, for the lamps on it.
    std::vector<std::vector<uint64_t>> plays(scene->models.size());
    for (const wd::PropInstance& p : scene->props)
        if (p.model < plays.size()) plays[p.model].push_back(rn::plays_rest_clip(p) ? wd::rest_clip_token() : p.animSequence);
    MaterialBlendWords words;
    std::atomic<size_t> next{0}, next_ground{0}, done{0};
    std::atomic<int> failed{0};
    const auto help = [&] {
        size_t i = 0;
        while (!quit() && (i = next_ground++) < ground.size()) {
            if (!claim(ground[i])) continue;
            std::vector<std::shared_ptr<const CappedTexture>> t{decode_map(ground[i])};
            const size_t bytes = t[0]->bytes();
            draw_later([this, t] { view.add_textures(t); }, bytes);
        }
        while (!quit() && (i = next++) < order.size()) {
            const uint32_t mi = order[i];
            rn::WorldModelLoad out;
            out.model = mi;
            std::vector<std::shared_ptr<const CappedTexture>> textures;
            size_t bytes = 0;
            try {
                ModelLoadOptions opts{/*wantGame=*/false, /*decodeTextures=*/false};
                // The animations only say which parts a placement hides.
                opts.resolveAnimImports = std::any_of(clips[mi].begin(), clips[mi].end(), [](uint64_t c) { return c != 0; });
                opts.blendWords = &words;
                opts.permutation = scene->models[mi].permutation;
                const std::shared_ptr<ModelPreview> m = load_model_by_fileid(*dat, scene->models[mi].fileId, opts);
                if (m) {
                    castlemist::exportgltf::append_cloth_meshes(*m);
                    castlemist::exportgltf::keep_placed_parts(*m, clips[mi]);
                    for (const uint64_t c : clips[mi])
                        if (auto h = castlemist::exportgltf::placed_hidden_parts(*m, c); !h.empty()) out.hidden.emplace(c, std::move(h));
                    out.tinted = wd::zone_model_materials(*scene, mi, *m);
                    if (!m->effectLights.empty()) {
                        std::shared_ptr<ModelPreview> whole = m;
                        if (!opts.resolveAnimImports) {   // its rest clip may put them out, or make them flicker
                            opts.resolveAnimImports = true;
                            whole = load_model_by_fileid(*dat, scene->models[mi].fileId, opts);
                        }
                        if (auto fx = whole ? rn::prepare_world_lights(*whole, plays[mi]) : nullptr) {
                            std::lock_guard<std::mutex> lock(kept_m);
                            lamps.push_back({mi, std::move(fx)});
                        }
                    }
                    m->animClips = {};
                    m->animClipTokens = {};
                    m->animClipMoveSpeed = {};
                    out.prep = rn::prepare_world_model_shared(*m, false);
                    for (const ModelMaterialCPU& mat : m->materials) {
                        if (mat.diffuseTex < 0 || mat.diffuseUv > 1 || static_cast<size_t>(mat.diffuseTex) >= m->textures.size()) continue;
                        const uint32_t own = m->textures[static_cast<size_t>(mat.diffuseTex)].fileId;
                        for (const uint32_t id : files_of(mi, mat.blitSlots, own)) {
                            if (quit() || !claim(id)) continue;
                            textures.push_back(decode_map(id));
                            bytes += textures.back()->bytes();
                        }
                    }
                    out.decals = rn::model_decal_parts(*scene, mi, *m);
                    out.preview = m;
                }
            } catch (...) {
                out.preview.reset();
                out.prep.reset();
            }
            if (!out.preview) ++failed;
            {
                std::lock_guard<std::mutex> lock(kept_m);
                kept.push_back(out);   // for the looks open_game() makes later
            }
            draw_later([this, out, textures] {
                view.add_textures(textures);
                view.add_models({out});
            }, bytes);
            const size_t n = ++done;
            if (n % 10 == 0 || n == order.size())
                post([text = "Loading the map: " + std::to_string(n) + " of " + std::to_string(order.size()) + " models"](CinematicPlayer& p) {
                    p.state_.phase = text;
                    ++p.state_.content;
                });
        }
    };
    cine_share_work(help);
    facts.props_failed = failed;
    facts.props_left += static_cast<int>(order.size() - std::min(order.size(), done.load()));
}

void CinematicPlayer::Scene::load() {
    CineLoadFacts facts;
    const auto finish = [&](const std::string& error = {}) {
        facts.cancelled = enough;
        const std::string missing = cine_missing(play, facts);
        draw_later([this, missing, error] {
            // From the drawing thread: every upload before it is in.
            post([missing, error](CinematicPlayer& p) {
                p.state_.loading = false;
                p.state_.phase.clear();
                p.state_.missing = missing;
                if (!error.empty()) p.state_.error = error;
                ++p.state_.content;
                if (error.empty() && !p.scene_->enough) p.start_look();
            });
        });
    };
    const bool wants = play.in_map() && !play.map.empty();
    facts.map_wanted = wants;
    phase("Opening the archive");
    dat = std::make_shared<Gw2Dat>();
    try {
        if (!castlemist::tpl::get_or_auto_load()) throw std::runtime_error("no struct template (gw2_packfile.json) is loaded");
        load_dat_file(*dat, dat_path);
    } catch (const std::exception& e) {
        return fail(std::string("The archive did not open: ") + e.what());
    }
    if (quit()) return finish();
    load_actors(facts);
    const auto ready = [&](bool plain) {
        const std::string missing = cine_missing(play, facts);
        draw_later([this, plain, missing] {
            floor = plain;
            post([missing](CinematicPlayer& p) {
                p.state_.ready = true;
                p.state_.missing = missing;
                ++p.state_.content;
            });
        });
    };
    if (quit() || !wants) {
        ready(true);
        return finish();
    }
    ready(false);
    phase("Looking for the map");
    uint32_t file = 0;
    try {
        file = map_file ? map_file(play.map, facts.map_why) : 0;
    } catch (...) {
    }
    if (quit()) facts.map_why.clear();
    else if (!file && facts.map_why.empty()) facts.map_why = "no map in this archive is called \"" + narrow(play.map) + "\"";
    if (file && !quit()) {
        try {
            load_map(file, facts);
        } catch (const std::exception& e) {
            if (!facts.map_loaded) facts.map_why = std::string("it did not load: ") + e.what();
        }
    }
    if (!facts.map_loaded) {
        if (facts.map_why.empty()) facts.map_why = "you stopped the loading";
        draw_later([this] { floor = true; });
        return finish(cine_nothing_to_show(play, facts.map_why));
    }
    finish();
}

// ----------------------------------------------------------------- the player --

CinematicPlayer::CinematicPlayer(Env env) : env_(std::move(env)), alive_(std::make_shared<bool>(true)) {}

CinematicPlayer::~CinematicPlayer() {
    env_.changed = nullptr;
    close();
    alive_.reset();
}

CinematicLive::CinematicLive() { ++g_live; }
CinematicLive::~CinematicLive() { --g_live; }

bool CinematicPlayer::idle() { return g_live.load() == 0; }

bool CinematicPlayer::wait_idle(std::chrono::milliseconds most) {
    const auto until = Clock::now() + most;
    while (!idle() && Clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    return idle();
}

/// As the other 3D views: back by itself, but not again and again.
void CinematicPlayer::card_lost() {
    const Clock::time_point now = Clock::now();
    const bool again = lost_at_ != Clock::time_point{} && now - lost_at_ < std::chrono::seconds(30);
    lost_at_ = now;
    if (!again) return open(view_, sequence_);
    state_.loading = false;
    state_.error = "The graphics card was reset. Press Load to start again.";
}

const ex::CinematicPlay& CinematicPlayer::play() const { return play_; }
const CinePlayerState& CinematicPlayer::state() const { return state_; }

bool CinematicPlayer::start(std::shared_ptr<Scene> scene, void (Scene::*run)()) {
    try {
        std::thread([s = std::move(scene), run]() mutable {
            CinematicLive live;
            try {
                (s.get()->*run)();
            } catch (const std::exception& e) {
                s->stop = true;
                s->fail(std::string("The 3D view stopped: ") + e.what());
            } catch (...) {
                s->stop = true;
                s->fail("The 3D view stopped.");
            }
            s->cv.notify_all();
            s->room.notify_all();
            s.reset();
        }).detach();
    } catch (const std::system_error&) {
        return false;
    }
    return true;
}

void CinematicPlayer::open(std::shared_ptr<const ex::CinematicView> view, int sequence) {
    close();
    view_ = view;
    sequence_ = sequence;
    play_ = view ? ex::make_cinematic_play(*view, sequence) : ex::CinematicPlay{};
    state_.open = true;
    state_.error = cine_nothing_to_show(play_);
    if (!state_.error.empty() || !env_.post) {
        if (env_.changed) env_.changed();
        return;
    }
    state_.loading = true;
    scene_ = std::make_shared<Scene>();
    scene_->play = play_;
    scene_->look = look_;
    state_.look_ready = !rn::world_shading_uses_game(look_);
    // The finder lives in the scene, so it may look at it.
    if (env_.map_finder) scene_->map_file = env_.map_finder([s = scene_.get()] { return s->quit(); });
    scene_->finish = env_.finish;
    scene_->dat_path = env_.dat_path;
    scene_->post = [post = env_.post, alive = std::weak_ptr<bool>(alive_), scene = std::weak_ptr<Scene>(scene_),
                    this](std::function<void(CinematicPlayer&)> f) {
        // On the scene's threads: `this` is only touched on the UI thread, while it lives.
        post([this, alive, scene, f = std::move(f)] {
            if (alive.expired()) return;
            const auto s = scene.lock();
            if (!s || s != scene_) return;
            f(*this);
            if (env_.changed) env_.changed();
        });
    };
    if (!start(scene_, &Scene::draw_loop) || !start(scene_, &Scene::load)) {
        close();
        state_.open = true;
        state_.error = "Windows gave no thread for the 3D view.";
    }
    if (env_.changed) env_.changed();
}

void CinematicPlayer::cancel() {
    if (!scene_) return;
    (look_started_ ? scene_->enough_look : scene_->enough) = true;
    if (state_.loading) state_.phase = "Stopping";
    if (env_.changed) env_.changed();
}

void CinematicPlayer::close() {
    if (scene_) {
        {
            std::lock_guard<std::mutex> lock(scene_->m);
            scene_->stop = true;
        }
        scene_->cv.notify_all();
        scene_->room.notify_all();
        scene_.reset();
    }
    state_ = CinePlayerState{};
    state_.look = look_;
    look_started_ = false;
    play_ = ex::CinematicPlay{};
    view_.reset();
}

void CinematicPlayer::want(const CineShot& shot) {
    if (!scene_ || !state_.ready) return;
    {
        std::lock_guard<std::mutex> lock(scene_->m);
        scene_->shot = shot;
        scene_->has_shot = true;
    }
    scene_->cv.notify_one();
}

CinematicPlayer::Env cinematic_player_env(const std::string& datPath) {
    CinematicPlayer::Env env;
    env.dat_path = datPath;
    env.map_finder = [](std::function<bool()> quit) -> CinematicPlayer::Env::MapFile {
        auto names = map_names_waiter(std::move(quit));
        const bool index = !map_names_reading() && shell::map_names_status().starts_with("Map names need the index");
        return [names = std::move(names), index](const std::wstring& path, std::string& why) -> uint32_t {
            const std::string want = ex::cinematic_map_codename(path);
            if (want.empty()) return 0;
            const auto all = names();
            if (all->empty()) {
                why = index ? "map names need the index: File > Build Index DB" : "the map names did not read";
                return 0;
            }
            for (const castlemist::format::MapName& m : all->maps()) {
                if (!m.file_id || m.codename.size() != want.size()) continue;
                if (std::equal(want.begin(), want.end(), m.codename.begin(), [](char a, char b) {
                        return a == (b >= 'A' && b <= 'Z' ? static_cast<char>(b + 32) : b);
                    }))
                    return m.file_id;
            }
            return 0;
        };
    };
    // The Map window's choice. Where none was made that window starts with High and steps down on a slow graphics card;
    // a scene, which does not measure, takes the middle.
    env.finish = [] {
        rn::PictureLook look = mapwin_picture_from_pref(read_ui_pref_dword(L"MapWindowPicture")).value_or(rn::PictureLook::Medium);
        uint32_t off = 0;
        mapwin_picture_from_text(castlemist::core::env::text("GW2_MAPWIN_PICTURE"), look, off);
        return look;
    };
    return env;
}

} // namespace castlemist::ui::shell
