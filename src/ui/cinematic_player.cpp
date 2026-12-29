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
#include "castlemist/world/prop_swaps.h"
#include "castlemist/world/zone_tint.h"

#include "detail/app_state.h"

namespace castlemist::ui::shell {
namespace {

namespace ex = castlemist::extract;
namespace rn = castlemist::render;
namespace wd = castlemist::world;
using Clock = std::chrono::steady_clock;

constexpr int kActorTexture = 1024;            ///< an actor's textures, at most
constexpr size_t kMostProps = 2500;            ///< map models loaded, the nearest to the scene first
constexpr size_t kTextureBudget = 1u << 30;    ///< bytes of map textures at full size; smaller ones after
constexpr size_t kPendingBytes = 192u << 20;   ///< texture bytes waiting for the card, at most
constexpr float kMapFar = 60000.0f;

std::atomic<int> g_live{0};  ///< the players' threads
struct LiveThread {
    LiveThread() { ++g_live; }
    ~LiveThread() { --g_live; }
};

std::string plural(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

std::string narrow(const std::wstring& s) {
    std::string out;
    for (const wchar_t c : s) out += c < 128 ? static_cast<char>(c) : '?';
    return out;
}

/// The far stand-ins lie over the real meshes: not drawn beside them.
void drop_standins(ModelPreview& m) {
    const auto standin = [](const ModelMeshCPU& x) { return ex::mesh_is_lod_proxy(x); };
    if (!std::all_of(m.meshes.begin(), m.meshes.end(), standin)) std::erase_if(m.meshes, standin);
}

/// The model's diffuse textures, each once.
std::vector<uint32_t> diffuse_files(const ModelPreview& m) {
    std::vector<uint32_t> out;
    for (const ModelMaterialCPU& mat : m.materials) {
        if (mat.diffuseTex < 0 || mat.diffuseUv > 1 || static_cast<size_t>(mat.diffuseTex) >= m.textures.size()) continue;
        const uint32_t id = m.textures[static_cast<size_t>(mat.diffuseTex)].fileId;
        if (id && std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
    }
    return out;
}

std::shared_ptr<const CappedTexture> decode(Gw2Dat& dat, uint32_t id, int most) {
    auto t = std::make_shared<CappedTexture>();
    decode_texture_capped(dat, id, most, *t);
    return t;
}

template <class T>
void keep(std::vector<T>& v, const std::vector<int>& which) {
    if (v.empty()) return;
    std::vector<T> out;
    for (int i : which) out.push_back(static_cast<size_t>(i) < v.size() ? std::move(v[static_cast<size_t>(i)]) : T{});
    v = std::move(out);
}

/// An actor's model with only the clips the scene names.
struct ActorModel {
    std::shared_ptr<ModelPreview> model;
    std::map<uint64_t, std::vector<int>> clips;  ///< token -> clips, one after the other
    int gpu = -1;
};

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

std::vector<uint64_t> clips_of(const ex::CinematicPlay& p, uint32_t fileId) {
    std::set<uint64_t> out;
    for (const ex::CinePlayActor& a : p.actors)
        if (a.fileId == fileId && p.plays(a))
            for (const ex::CinePlayClip& c : a.clips)
                if (c.clip) out.insert(c.clip);
    return {out.begin(), out.end()};
}

} // namespace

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

// ------------------------------------------------------------------ the scene --

/// One open(): what its threads share. It lives as long as the last of them.
struct CinematicPlayer::Scene {
    std::atomic<bool> stop{false};    ///< let go of everything
    std::atomic<bool> enough{false};  ///< load no more
    ex::CinematicPlay play;
    CinematicPlayer::Env::MapFile map_file;
    std::string dat_path;
    std::function<void(std::function<void(CinematicPlayer&)>)> post;

    std::mutex m;
    std::condition_variable cv, room;
    std::deque<std::function<void()>> todo;  ///< for the drawing thread
    size_t pending = 0;                      ///< texture bytes in `todo`
    bool has_shot = false;
    CineShot shot;

    // The drawing thread's own.
    rn::CineView view;
    std::map<uint32_t, ActorModel> models;
    bool floor = false, map = false;
    std::array<float, 3> floor_at{};
    float floor_cell = 100.0f;

    bool quit() const { return stop.load() || enough.load(); }

    void draw_later(std::function<void()> f, size_t bytes = 0) {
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
    void fail(const std::string& why) {
        post([why](CinematicPlayer& p) {
            p.state_.error = why;
            p.state_.loading = false;
        });
    }
    void phase(const std::string& text) {
        post([text](CinematicPlayer& p) { p.state_.phase = text; });
    }

    void draw_loop();
    void take_shot(const CineShot& s);
    void load();
    void load_actors(Gw2Dat& dat, CineLoadFacts& facts);
    void load_map(const std::shared_ptr<Gw2Dat>& dat, uint32_t file, CineLoadFacts& facts);
    std::vector<uint32_t> props_by_distance(const wd::WorldScene& s) const;
};

void CinematicPlayer::Scene::take_shot(const CineShot& s) {
    rn::CineFrame f;
    f.camera = s.camera;
    tame(f.camera);
    f.time = s.time;
    f.floor = floor;
    f.floor_at = floor_at;
    f.floor_cell = floor_cell;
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
        const auto it = models.find(a.fileId);
        if (it == models.end() || it->second.gpu < 0) continue;
        const ActorModel& am = it->second;
        rn::CineActorDraw d;
        d.model = am.gpu;
        d.world = a.matrix(s.time);
        d.opacity = a.opacity_at(s.time);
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
        f.actors.push_back(std::move(d));
    }
    CinePicture pic;
    pic.time = s.time;
    pic.width = s.width;
    pic.height = s.height;
    if (!view.render(f, s.width, s.height, pic.rgba)) pic.rgba.clear();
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
        bool draw = false;
        {
            std::unique_lock<std::mutex> lock(m);
            cv.wait(lock, [&] { return stop || !todo.empty() || has_shot; });
            if (stop) break;
            // Loading goes on between pictures: a slice of it, then the picture asked for.
            if (has_shot && todo.empty()) {
                s = shot;
                has_shot = false;
                draw = true;
            }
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

void CinematicPlayer::Scene::load_actors(Gw2Dat& dat, CineLoadFacts& facts) {
    std::vector<uint32_t> files;
    std::map<uint32_t, int> uses;
    for (const ex::CinePlayActor& a : play.actors)
        if (a.fileId && play.plays(a) && !uses[a.fileId]++) files.push_back(a.fileId);
    std::set<uint32_t> sent;
    struct Size {
        std::array<float, 3> center{};
        float radius = 0.0f;
    };
    std::map<uint32_t, Size> sizes;
    MaterialBlendWords words;
    for (size_t i = 0; i < files.size() && !quit(); ++i) {
        phase("Loading the actors: " + std::to_string(i + 1) + " of " + std::to_string(files.size()));
        const uint32_t id = files[i];
        ActorModel am;
        std::shared_ptr<const rn::PreparedModel> prep;
        std::vector<std::shared_ptr<const CappedTexture>> textures;
        size_t bytes = 0;
        try {
            ModelLoadOptions opts{/*wantGame=*/false, /*decodeTextures=*/false};
            opts.blendWords = &words;
            opts.parallel = true;  // a character has up to some 70 animation files
            opts.clothMeshes = true;
            am.model = load_model_by_fileid(dat, id, opts);
            if (am.model && am.model->meshes.empty()) {
                ++facts.models_empty;
                continue;
            }
            if (am.model) {
                ModelPreview& m = *am.model;
                drop_standins(m);
                std::vector<int> used;
                for (const uint64_t token : clips_of(play, id)) {
                    std::vector<int> found = wd::resolve_prop_sequence(m.animClipTokens, token);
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
                drop_unseen_cloth(m, clips_of(play, id));
                keep(m.animClips, used);
                keep(m.animClipTokens, used);
                m.animClipMoveSpeed.clear();
                prep = rn::prepare_world_model_shared(m, true);
                for (const uint32_t t : diffuse_files(m)) {
                    if (quit()) break;
                    if (!sent.insert(t).second) continue;
                    textures.push_back(decode(dat, t, kActorTexture));
                    bytes += textures.back()->bytes();
                }
                Size s;
                std::copy_n(m.center, 3, s.center.begin());
                s.radius = m.radius;
                if (std::isfinite(s.radius) && s.radius > 0.0f) sizes[id] = s;
            }
        } catch (...) {
            am.model.reset();
        }
        if (!am.model || !prep) {
            facts.models_failed += 1;
            continue;
        }
        draw_later([this, id, am, prep, textures]() mutable {
            view.add_textures(textures);
            am.gpu = view.add_actor_model(*am.model, *prep);
            models[id] = std::move(am);
        }, bytes);
    }
    // A camera that sees them all, and the floor under them, at the time most are on show.
    int best = 0;
    double when = 0.0;
    constexpr int kSteps = 60;
    for (int i = 0; i <= kSteps; ++i) {
        const double t = play.length * i / kSteps;
        int n = 0;
        for (const ex::CinePlayActor& a : play.actors) n += sizes.count(a.fileId) && play.plays(a) && a.visible(t) && a.opacity_at(t) > 0.0f;
        if (n > best) best = n, when = t;
    }
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, ground = -1e30f;
    for (const ex::CinePlayActor& a : play.actors) {
        const auto s = sizes.find(a.fileId);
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
    const std::array<float, 3> at{(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, ground};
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

void CinematicPlayer::Scene::load_map(const std::shared_ptr<Gw2Dat>& dat, uint32_t file, CineLoadFacts& facts) {
    phase("Reading the map");
    const auto tpl = castlemist::tpl::get_or_auto_load();
    if (!tpl) throw std::runtime_error("no struct template");
    const auto scene = std::make_shared<const wd::WorldScene>(wd::load_world(*dat, file, *tpl));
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

    std::mutex claims_m;
    std::set<uint32_t> claims;
    size_t spent = 0;
    const auto claim = [&](uint32_t id) {
        std::lock_guard<std::mutex> lock(claims_m);
        return id && claims.insert(id).second;
    };
    const int most = rn::WorldMaterialSettings{}.maxTextureSize;
    const auto decode_map = [&](uint32_t id) {
        int cap = most;
        {
            std::lock_guard<std::mutex> lock(claims_m);
            if (spent > kTextureBudget) cap = most / 4;
        }
        auto t = decode(*dat, id, cap);
        std::lock_guard<std::mutex> lock(claims_m);
        spent += t->bytes();
        return t;
    };
    const std::vector<uint32_t> ground = rn::world_texture_ids(*scene, rn::WorldMaterialSettings{});
    std::vector<uint32_t> order = props_by_distance(*scene);
    if (order.size() > kMostProps) {
        facts.props_left = static_cast<int>(order.size() - kMostProps);
        order.resize(kMostProps);
    }
    const wd::PropSwaps swaps = wd::prop_swaps(*scene);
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
                    m->animClips = {};
                    m->animClipTokens = {};
                    m->animClipMoveSpeed = {};
                    out.prep = rn::prepare_world_model_shared(*m, false);
                    for (const ModelMaterialCPU& mat : m->materials) {
                        if (mat.diffuseTex < 0 || mat.diffuseUv > 1 || static_cast<size_t>(mat.diffuseTex) >= m->textures.size()) continue;
                        const uint32_t own = m->textures[static_cast<size_t>(mat.diffuseTex)].fileId;
                        std::vector<uint32_t> ids{own};
                        if (mi < swaps.ofModel.size() && !mat.blitSlots.empty())
                            for (uint32_t k : swaps.ofModel[mi]) ids.push_back(wd::swapped_texture(mat.blitSlots, own, swaps.sets[k].blit));
                        for (const uint32_t id : ids) {
                            if (quit() || !claim(id)) continue;
                            textures.push_back(decode_map(id));
                            bytes += textures.back()->bytes();
                        }
                    }
                    out.preview = m;
                }
            } catch (...) {
                out.preview.reset();
                out.prep.reset();
            }
            if (!out.preview) ++failed;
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
    // Half the processor at most: the picture and the rest of the computer go on.
    const int helpers = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) / 2, 1, 12);
    std::vector<std::thread> pool;
    for (int i = 1; i < helpers; ++i) {
        try {
            pool.emplace_back([&] {
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                try {
                    help();
                } catch (...) {
                }
            });
        } catch (const std::system_error&) {
            break;
        }
    }
    try {
        help();
    } catch (...) {
    }
    for (std::thread& t : pool) t.join();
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
            });
        });
    };
    const bool wants = play.in_map() && !play.map.empty();
    facts.map_wanted = wants;
    phase("Opening the archive");
    const auto dat = std::make_shared<Gw2Dat>();
    try {
        if (!castlemist::tpl::get_or_auto_load()) throw std::runtime_error("no struct template (gw2_packfile.json) is loaded");
        load_dat_file(*dat, dat_path);
    } catch (const std::exception& e) {
        return fail(std::string("The archive did not open: ") + e.what());
    }
    if (quit()) return finish();
    load_actors(*dat, facts);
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
            load_map(dat, file, facts);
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

void CinematicPlayer::open(std::shared_ptr<const ex::CinematicView> view, int sequence) {
    close();
    view_ = view;
    sequence_ = sequence;
    play_ = view ? ex::make_cinematic_play(*view, sequence) : ex::CinematicPlay{};
    state_ = CinePlayerState{};
    state_.open = true;
    state_.error = cine_nothing_to_show(play_);
    if (!state_.error.empty() || !env_.post) {
        if (env_.changed) env_.changed();
        return;
    }
    state_.loading = true;
    scene_ = std::make_shared<Scene>();
    scene_->play = play_;
    // The finder lives in the scene, so it may look at it.
    if (env_.map_finder) scene_->map_file = env_.map_finder([s = scene_.get()] { return s->quit(); });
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
    const auto start = [](std::shared_ptr<Scene> s, void (Scene::*run)()) {
        std::thread([s = std::move(s), run]() mutable {
            LiveThread live;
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
    };
    try {
        start(scene_, &Scene::draw_loop);
        start(scene_, &Scene::load);
    } catch (const std::system_error&) {
        close();
        state_.open = true;
        state_.error = "Windows gave no thread for the 3D view.";
    }
    if (env_.changed) env_.changed();
}

void CinematicPlayer::cancel() {
    if (!scene_) return;
    scene_->enough = true;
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
    return env;
}

} // namespace castlemist::ui::shell
