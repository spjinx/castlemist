/// @file
/// @brief The Map window's paths and the creatures on them (detail/map_window_paths.h).

#include "detail/map_window_paths.h"

#include "detail/cinematic_scene.h"
#include "detail/map_body_parts.h"
#include "detail/map_window_body.h"
#include "detail/map_window_loader.h"
#include "detail/map_window_sounds.h"
#include "detail/map_window_travel.h"

#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/character_sound.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/npc/export.h"
#include "castlemist/ripper/path_figure.h"
#include "castlemist/ripper/thumbnail.h"
#include "castlemist/ui/model_sounds.h"
#include "castlemist/ui/shell_audio.h"
#include "castlemist/world/frame.h"
#include "castlemist/world/ground_kinds.h"
#include "castlemist/world/water_body.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <sstream>
#include <thread>

namespace castlemist::ui {

namespace cm = castlemist::model;
namespace ex = castlemist::extract;
namespace gr = castlemist::granny;
namespace rn = castlemist::render;
namespace rp = castlemist::ripper;
namespace w = castlemist::world;

namespace {

constexpr uint32_t kAnimations = 184788;   // the game's one file of animation machines
constexpr size_t kTexturesATick = 6;       // handed to the card between two pictures
// The game's round shadows: the sixteen nearest within so many inches, half dark, as wide as the body.
constexpr size_t kMostShadows = 16;
constexpr float kShadowsTo = 3072.0f, kShadowDark = 0.5f, kShadowHigh = 400.0f;
constexpr size_t kMostHeard = 3;           // ours: so many creatures are heard at once, the nearest

/// One creature's model with what it plays, for every path it walks on.
struct Kind {
    PathCreature who;
    MapBodyReady ready;
    rp::MoveModel moves;
    ex::RigProps rig;
    const ex::CharacterBody* race = nullptr;
    uint32_t script = 0;
    float round = 0, high = 0;        ///< half as wide as it is; how high
    bool goes = false;                ///< it has something to walk or run with
    std::string note;                 ///< what it lacks
    std::string error;                ///< why there is nothing to see
};

struct Work {
    std::shared_ptr<Gw2Dat> dat;
    uint64_t archive = 0, gen = 0;
    std::atomic<bool> stop{false};
    std::mutex build;                 ///< one model at a time: what is below is for its holder
    ex::AnimGraphView graph;
    uint32_t nextTexture = kOwnPathTexture;
    std::mutex m;
    std::vector<std::shared_ptr<const Kind>> done;

    bool over() const { return stop || mapwin_generation() != gen; }
};

void measure(Kind& k, const ModelPreview& m) {
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    for (const ModelMeshCPU& mesh : m.meshes)
        for (const GVertex& v : mesh.vertices) {
            const float p[3] = {v.px, v.py, v.pz};
            for (int i = 0; i < 3; ++i) lo[i] = std::min(lo[i], p[i]), hi[i] = std::max(hi[i], p[i]);
        }
    if (lo[0] > hi[0]) return;
    k.round = std::clamp((hi[0] - lo[0] + hi[1] - lo[1]) / 4, 6.0f, 400.0f) * k.who.size;
    k.high = std::clamp(-lo[2], 24.0f, 1000.0f) * k.who.size;   // up is -z
}

void load(Work& work, Kind& k) {
    const auto read = ex::anim_file_reader(*work.dat);
    const nlohmann::json& tpl = *castlemist::tpl::get_or_auto_load();
    std::shared_ptr<ModelPreview> model;
    uint32_t file = k.who.file;
    ModelLoadOptions how{/*wantGame=*/true, /*decodeTextures=*/false};
    how.resolveAnimImports = false;
    how.bakeSurfaces = false;
    if (file) {
        model = load_model_by_fileid(*work.dat, file, how);
        if (!model || model->meshes.empty()) throw std::runtime_error("file " + std::to_string(file) + " is no model that can be shown");
        k.race = ex::character_body(file);
    } else {
        npc::NpcModel dressed = npc::npc_model(*work.dat, *k.who.npc);
        if (!dressed.model) throw std::runtime_error(dressed.notes.empty() ? "it has no body to show" : dressed.notes.back());
        model = std::move(dressed.model);
        rp::glow_into_diffuse(*model);
        std::vector<std::string> bones;
        for (const ModelJoint& j : model->joints) bones.push_back(j.name);
        k.race = ex::character_body_of_bones(bones);
        if (!k.race) k.race = ex::character_body(k.who.npc->looks[0].race, "male");
    }
    if (work.over()) return;

    if (!work.graph.ok) work.graph = ex::read_anim_graph(read(kAnimations), tpl);
    const auto stop = [&] { return work.over(); };
    k.moves = rp::load_move_model(file ? file : k.race ? k.race->model : 0, work.graph, [&] { return travel_library(work.dat, work.archive, stop); }, tpl,
                                  read, stop, 0, w::Ride::Foot);
    k.moves.setup.gaits = rp::creature_gaits(k.who.walk, k.who.run);
    k.goes = k.moves.error.empty() && rp::can_go(k.moves.setup);
    if (!k.goes && file) {
        how.resolveAnimImports = true;
        how.wantGame = false;
        if (const auto whole = load_model_by_fileid(*work.dat, file, how)) {
            rp::MoveModel own = rp::named_move_model(*whole);
            own.setup.gaits = k.moves.setup.gaits;
            if (own.error.empty() && (rp::can_go(own.setup) || !k.moves.error.empty())) k.moves = std::move(own), k.goes = rp::can_go(k.moves.setup);
        }
    }
    if (!k.goes) k.note = "This model has nothing to walk with, so it stands still.";
    for (rp::MoveClip& c : k.moves.setup.clips) c.speed *= k.who.size;

    k.rig = model->rigProps;
    k.script = k.race ? k.race->script : model->soundScript ? model->soundScript : k.who.npc ? k.who.npc->sound_script : 0;
    measure(k, *model);
    shell::cine_drop_standins(*model);
    model->animClips.clear();
    k.ready = map_body_ready(work.dat, work.gen, work.nextTexture, model);
}

std::wstring wide(const std::string& s) { return std::wstring(s.begin(), s.end()); }   // our own words, all plain letters

}   // namespace

// ------------------------------------------------------------ words, signs --

std::vector<PathStepAsked> path_steps(const std::string& text) {
    std::vector<PathStepAsked> out;
    std::istringstream all(text);
    std::string one;
    while (std::getline(all, one, ';')) {
        std::istringstream in(one);
        std::string word;
        PathStepAsked a;
        bool file = false;
        while (in >> word) {
            w::PathPoint p;
            unsigned id = 0;
            int end = 0;
            if (word == "run") a.run = true;
            else if (word == "round") a.round = true;
            else if (std::sscanf(word.c_str(), "%f,%f,%f", &p[0], &p[1], &p[2]) == 3) a.points.push_back(p);
            else if (!file && std::sscanf(word.c_str(), "%u%n", &id, &end) == 1 && static_cast<size_t>(end) == word.size()) {
                if (id != a.who.file) a.who.file = id, a.who.name = "File " + word;
                file = true;
            }
        }
        if (file && !a.points.empty()) out.push_back(std::move(a));
    }
    return out;
}

std::string path_words(const w::PathFollower& path, bool run, bool* trouble) {
    if (trouble) *trouble = false;
    const size_t points = path.points().size();
    if (!points) return "Click on the ground for its first point.";
    const auto wrong = [&](const w::PathProblem& p) {
        if (trouble) *trouble = true;
        return p.back ? "It can not get back to point " + std::to_string(p.point + 1) + ": " + w::path_trouble_words(p.why) + ". It starts again at point 1 each time."
                      : "It can not get to point " + std::to_string(p.point + 1) + ": " + w::path_trouble_words(p.why) + ".";
    };
    for (const w::PathProblem& p : path.problems()) {
        if (p.back) continue;
        if (p.point || path.reached() == 0) return wrong(p);
        if (trouble) *trouble = true;
        return std::string("It can not go round, from the last point to the first: ") + w::path_trouble_words(p.why) + ".";
    }
    if (points == 1) return "One point: it stands there.";
    for (const w::PathProblem& p : path.problems()) return wrong(p);
    char say[120];
    std::snprintf(say, sizeof say, "%zu points, %.0f m, it %s %s.", points, path.length() * w::kMetresPerMapUnit, run ? "runs" : "walks",
                  path.goes_round() ? "round and round" : "there and back");
    return say;
}

rn::WorldMarkerSet path_signs(const std::vector<PathDrawn>& paths) {
    rn::WorldMarkerSet set;
    std::vector<rn::WorldMarkerLine> lines;
    set.markers.push_back({});   // for the lines to belong to: they are bright with it
    const auto line = [&](const float (&color)[3], float width, bool apart, std::vector<w::PathPoint> points) {
        if (points.empty()) return;
        for (w::PathPoint& p : points) p[2] -= 5;   // up a little: rough ground would swallow half of it
        rn::WorldMarkerLine l;
        l.marker = 0;
        l.apart = apart;
        l.points = std::move(points);
        // A dark rim: bright sand and snow would swallow it.
        std::fill_n(l.color, 3, 0.03f);
        l.width = width + 0.8f;
        lines.push_back(l);
        std::copy_n(color, 3, l.color);
        l.width = width;
        lines.push_back(std::move(l));
    };
    constexpr float kChosen[3] = {1.0f, 0.82f, 0.10f}, kOther[3] = {0.45f, 0.75f, 0.95f}, kBad[3] = {1.0f, 0.25f, 0.2f}, kDot[3] = {1, 1, 1};
    for (const PathDrawn& one : paths) {
        const w::PathFollower& f = *one.follower;
        const std::vector<w::PathPoint>& points = f.points();
        const size_t good = std::min(f.reached(), points.size());
        if (f.trail().size() > 1) line(one.chosen ? kChosen : kOther, 1, false, f.trail());
        if (good < points.size() && points.size() > 1) line(kBad, 1, false, {points.begin() + static_cast<std::ptrdiff_t>(good ? good - 1 : 0), points.end()});
        std::vector<w::PathPoint> dots, bad;
        for (size_t i = 0; i < points.size(); ++i) {
            std::vector<w::PathPoint>& to = i < good ? dots : bad;
            to.insert(to.end(), 2, points[i]);
        }
        line(kDot, one.chosen ? 3.0f : 2.0f, true, std::move(dots));
        line(kBad, 3, true, std::move(bad));
        for (const w::PathProblem& p : f.problems()) {
            if (p.back || p.point >= points.size()) continue;
            rn::WorldMarker m;
            std::copy(points[p.point].begin(), points[p.point].end(), m.pos);
            m.label = wide(w::path_trouble_words(p.why));
            m.near_too = true;
            set.markers.push_back(std::move(m));
        }
    }
    set.lines = std::move(lines);
    return set;
}

// --------------------------------------------------------------- the paths --

struct MapWinPaths::Impl {
    struct Model {
        std::shared_ptr<const Kind> kind;   ///< null: still being read
        PathCreature who;
        int gpu = -1;
        size_t sent = 0;                    ///< of its textures
        bool failed = false;
    };
    struct Path {
        size_t model = 0;
        PathCreature who;
        std::vector<w::PathPoint> points;
        bool run = false, round = false;
        std::unique_ptr<w::PathFollower> follower;
        std::unique_ptr<rp::PathFigure> figure;
        gr::PoseMixer mixer;
        std::unique_ptr<ModelSounds> sounds;
        shell::MoveHearing hearing;
        bool seen = false;                  ///< in the last picture
        float unheard = 0;                  ///< the seconds since its sounds were told
    };
    std::shared_ptr<Work> work = std::make_shared<Work>();
    std::vector<Model> models;
    std::vector<Path> paths;
    std::shared_ptr<const w::CollisionIndex> coll;
    std::shared_ptr<const w::WorldScene> scene;
    std::unique_ptr<w::WaterBody> water;
    std::optional<w::GroundTable> ground;
    std::vector<uint8_t> through;            ///< per collision instance: a wall you can not see, which a click goes through
    int drawing = -1, chosen = -1;
    bool lines = false, drawnLines = false, signsTold = true, onShow = false, hidden = false;
    float scale = 1;
    uint64_t shownStamp = 0;
    int round = 0;
    uint64_t stamp = 0;

    void told() {
        static uint64_t last = 0;
        stamp = ++last;
        signsTold = false;
    }
    Path* at(int i) { return i >= 0 && static_cast<size_t>(i) < paths.size() ? &paths[static_cast<size_t>(i)] : nullptr; }

    size_t model_of(const PathCreature& who) {
        for (size_t i = 0; i < models.size(); ++i)
            if (models[i].who.same(who)) return i;
        Model m;
        m.who = who;
        models.push_back(m);
        std::thread([work = this->work, who] {
            MapWinLiveThread live;
            auto k = std::make_shared<Kind>();
            k->who = who;
            try {
                std::lock_guard<std::mutex> lock(work->build);
                if (!work->over()) load(*work, *k);
            } catch (const std::exception& e) {
                k->error = e.what();
            } catch (...) {
                k->error = "it could not be read";
            }
            std::lock_guard<std::mutex> lock(work->m);
            work->done.push_back(std::move(k));
        }).detach();
        return models.size() - 1;
    }

    /// Its way anew. A creature that can not walk stands at the first point.
    void lay(Path& p) {
        if (!p.follower) return;
        const Kind* k = models[p.model].kind.get();
        w::PathRules r;
        r.speed = p.run ? p.who.run : p.who.walk;
        r.end = p.round ? w::PathEnd::Round : w::PathEnd::Back;
        if (k && k->high > 0) r.height = k->high;
        std::vector<w::PathPoint> points = p.points;
        if (k && !k->goes && points.size() > 1) points.resize(1);
        p.follower->set(std::move(points), r);
        told();
    }
    void begin(Path& p) {
        const Kind* k = models[p.model].kind.get();
        if (!k || !k->error.empty()) return;
        p.figure = std::make_unique<rp::PathFigure>(k->moves.setup, k->rig, static_cast<uint32_t>(&p - paths.data()) + 1);
        p.mixer.begin(k->moves.clips);
        p.follower ? lay(p) : void();
    }
    void step(Path& p, float dt) {
        if (!p.follower || p.points.empty()) return;
        const w::PathStep came = p.follower->step(dt);
        if (p.figure) p.figure->step(p.follower->now(), came, dt);
        p.unheard += dt;
    }

    bool take_models(rn::WorldView& view) {
        std::vector<std::shared_ptr<const Kind>> came;
        {
            std::lock_guard<std::mutex> lock(work->m);
            came.swap(work->done);
        }
        for (std::shared_ptr<const Kind>& k : came)
            for (size_t i = 0; i < models.size(); ++i) {
                if (models[i].kind || !models[i].who.same(k->who)) continue;
                models[i].kind = k;
                models[i].failed = !k->error.empty();
                for (Path& p : paths)
                    if (p.model == i) begin(p);
                told();
                break;
            }
        if (view.bodies_round() != round) {   // the walker is another: all bodies went off the card, the textures did not
            round = view.bodies_round();
            for (Model& m : models) m.gpu = -1;
        }
        for (size_t i = 0; i < models.size(); ++i) {
            Model& m = models[i];
            if (!m.kind || m.gpu >= 0 || m.failed || std::ranges::none_of(paths, [&](const Path& p) { return p.model == i; })) continue;
            const ModelTextures& all = m.kind->ready.textures;
            if (m.sent < all.size()) {
                const size_t to = std::min(m.sent + kTexturesATick, all.size());
                view.add_textures({all.begin() + static_cast<std::ptrdiff_t>(m.sent), all.begin() + static_cast<std::ptrdiff_t>(to)});
                m.sent = to;
                return false;
            }
            m.gpu = view.add_body(m.kind->ready.body);
            m.failed = m.gpu < 0;
            told();
            return true;
        }
        return false;
    }

    /// The bodies the camera sees, and their round shadows. False when there are none.
    bool picture(const Frame& f) {
        struct Near { float away; rn::WorldRoundShadow shadow; };
        std::vector<rn::CineActorDraw> out;
        std::vector<Near> shadows;
        const float high = std::tan(f.cam.fovY / 2), wide = std::hypot(high, high * f.aspect), slant = std::sqrt(1 + wide * wide);
        for (Path& p : paths) {
            p.seen = false;
            const Model& m = models[p.model];
            if (hidden || !p.follower || p.points.empty() || m.gpu < 0 || !p.figure) continue;
            const Kind& k = *m.kind;
            const w::PathNow now = p.follower->now();
            const float to[3] = {now.feet[0] - f.cam.pos[0], now.feet[1] - f.cam.pos[1], now.feet[2] - k.high / 2 - f.cam.pos[2]};
            const float ahead = to[0] * f.cam.fwd[0] + to[1] * f.cam.fwd[1] + to[2] * f.cam.fwd[2], away = std::hypot(to[0], to[1], to[2]);
            const float reach = 1.5f * std::hypot(k.high, 2 * k.round);
            const float aside = std::sqrt(std::max(away * away - ahead * ahead, 0.0f));
            if (ahead < -reach || away > f.cam.farDist + reach || aside > std::max(ahead, 0.0f) * wide + reach * slant) continue;
            p.seen = true;
            p.mixer.update(k.ready.bones, map_body_layers(p.figure->runner().layers()), 0, 0);
            gr::PoseXform at = map_body_at(now.feet, now.heading + p.figure->runner().yaw(), p.figure->pitch(), p.figure->roll());
            for (float& v : at.lin) v *= k.who.size;
            out.push_back(map_body_drawn(m.gpu, at, k.ready.bones, p.mixer.pose()));
            out.back().hidden = map_body_hidden(k.ready.body, k.moves.clip_parts, p.mixer.layers());
            if (now.swims || away > kShadowsTo || !coll) continue;
            float drop = 0;
            if (!now.grounded) {
                const float from[3] = {now.feet[0], now.feet[1], now.feet[2] - 1}, down[3] = {0, 0, 1};
                const auto hit = coll->raycast(from, down, kShadowHigh);
                drop = hit ? std::max(hit->point[2] - now.feet[2], 0.0f) : kShadowHigh;
            }
            rn::WorldRoundShadow s;
            std::copy(now.feet, now.feet + 3, s.at);
            s.at[2] += drop;
            s.radius = k.round;
            s.strength = kShadowDark * (1 - drop / kShadowHigh);
            shadows.push_back({away, s});
        }
        std::ranges::sort(shadows, {}, &Near::away);
        if (shadows.size() > kMostShadows) shadows.resize(kMostShadows);
        std::vector<rn::WorldRoundShadow> dark;
        for (const Near& n : shadows) dark.push_back(n.shadow);
        const bool any = !out.empty();
        f.view->show_creatures(std::move(out), std::move(dark));
        return any;
    }

    void hear(const Frame& f) {
        std::vector<std::pair<float, Path*>> close;
        if (f.sounds && f.seconds > 0 && coll && scene)
            for (Path& p : paths) {
                const Kind* k = models[p.model].kind.get();
                if (!k || !p.figure || !p.follower || p.points.empty() || (!k->script && k->race)) continue;
                const w::PathNow now = p.follower->now();
                const float away = std::hypot(now.feet[0] - f.cam.pos[0], now.feet[1] - f.cam.pos[1], now.feet[2] - f.cam.pos[2]);
                if (mapwin_piece_gain(away * static_cast<float>(w::kMetresPerMapUnit)) > 0.01f) close.emplace_back(away, &p);
            }
        std::ranges::sort(close);
        if (close.size() > kMostHeard) close.resize(kMostHeard);
        for (Path& p : paths)
            if (std::ranges::none_of(close, [&](const auto& n) { return n.second == &p; })) p.sounds.reset(), p.unheard = 0;
        for (const auto& [away, p] : close) {
            const Kind& k = *models[p->model].kind;
            const float dt = std::exchange(p->unheard, 0.0f);
            if (!k.script || dt <= 0) continue;
            if (!p->sounds) {
                ModelSounds::Env env;
                env.open = [path = work->dat->file_info.file_path] { return shell::audio_dat_source(path); };
                env.tpl = castlemist::tpl::get_or_auto_load();
                env.play = [](castlemist::snd::Pcm&& pcm) { castlemist::snd::play_voice(std::move(pcm)); };
                SoundWearer who;
                who.body = k.race;
                p->sounds = std::make_unique<ModelSounds>(std::move(env), k.script, std::vector<uint64_t>{}, who);
                p->hearing = {};
            }
            const w::PathNow now = p->follower->now();
            if (now.grounded) {
                if (!ground) ground = w::ground_table(*scene);
                const float from[3] = {now.feet[0], now.feet[1], now.feet[2] - 20}, down[3] = {0, 0, 1};
                const auto hit = coll->raycast(from, down, 60);
                p->sounds->set_ground(hit ? step_word(ground->kinds[ground->of(hit->surface)].code) : "drt");
            }
            p->sounds->set_volume(mapwin_piece_gain(away * static_cast<float>(w::kMetresPerMapUnit)));
            const shell::MoveHearing::Heard h = p->hearing.step(p->figure->runner(), dt);
            p->sounds->set_speed(h.speed, h.smooth);
            for (const char* cue : h.cues) p->sounds->cue(cue, {{"falltime", "", h.fall}});
            p->sounds->follow_mix(h.clip, h.time, h.duration, dt);
        }
    }

    bool signs(const Frame& f) {
        rn::WorldMarkers& to = f.view->path_signs();
        const bool on = lines && !f.flight;
        if (signsTold && on == drawnLines && (f.scale == scale || !to.shown())) return false;
        signsTold = true;
        drawnLines = on;
        scale = f.scale;
        std::vector<PathDrawn> drawn;
        if (on)
            for (size_t i = 0; i < paths.size(); ++i)
                if (paths[i].follower && !paths[i].points.empty()) drawn.push_back({paths[i].follower.get(), static_cast<int>(i) == chosen});
        if (drawn.empty() && !to.shown()) return false;
        to.set(drawn.empty() ? nullptr : std::make_shared<rn::WorldMarkerSet>(path_signs(drawn)));
        rn::WorldMarkerLook look;
        look.chosen = 0;
        look.scale = f.scale;
        to.set_look(look);
        to.show(!drawn.empty());
        return true;
    }
};

MapWinPaths::MapWinPaths(std::shared_ptr<Gw2Dat> dat, uint64_t archive, uint64_t gen) : d_(std::make_unique<Impl>()) {
    d_->work->dat = std::move(dat), d_->work->archive = archive, d_->work->gen = gen;
    d_->told();
}
MapWinPaths::~MapWinPaths() { d_->work->stop = true; }

size_t MapWinPaths::count() const { return d_->paths.size(); }
size_t MapWinPaths::points(int path) const { return d_->at(path) ? d_->at(path)->points.size() : 0; }
int MapWinPaths::drawing() const { return d_->drawing; }
int MapWinPaths::chosen() const { return d_->chosen; }
uint64_t MapWinPaths::stamp() const { return d_->stamp; }

int MapWinPaths::add(const PathCreature& who) {
    if (d_->paths.size() >= kMost) return -1;
    Impl::Path p;
    p.who = who;
    p.model = d_->model_of(who);
    if (d_->coll) p.follower = std::make_unique<w::PathFollower>(d_->coll.get(), d_->water.get());
    d_->paths.push_back(std::move(p));
    d_->begin(d_->paths.back());
    d_->chosen = static_cast<int>(d_->paths.size()) - 1;
    d_->told();
    return d_->chosen;
}

void MapWinPaths::set_points(int path, std::vector<w::PathPoint> points) {
    Impl::Path* p = d_->at(path);
    if (!p) return;
    p->points = std::move(points);
    d_->lay(*p);
    d_->told();
}

void MapWinPaths::remove(int path) {
    if (!d_->at(path)) return;
    d_->paths.erase(d_->paths.begin() + path);
    const auto moved = [&](int& i) { i = i == path ? -1 : i > path ? i - 1 : i; };
    moved(d_->drawing);
    moved(d_->chosen);
    d_->told();
}

void MapWinPaths::clear() {
    d_->paths.clear();
    d_->drawing = d_->chosen = -1;
    d_->told();
}

void MapWinPaths::set_run(int path, bool on) {
    if (Impl::Path* p = d_->at(path); p && p->run != on) p->run = on, d_->lay(*p), d_->told();
}
void MapWinPaths::set_round(int path, bool on) {
    if (Impl::Path* p = d_->at(path); p && p->round != on) p->round = on, d_->lay(*p), d_->told();
}

bool MapWinPaths::draw(const std::optional<PathCreature>& who) {
    if (Impl::Path* p = d_->at(d_->drawing)) {
        if (p->points.empty()) remove(d_->drawing);
        d_->drawing = -1;
        d_->told();
    }
    if (!who) return true;
    d_->drawing = add(*who);
    return d_->drawing >= 0;
}

void MapWinPaths::take_back() {
    Impl::Path* p = d_->at(d_->drawing);
    if (!p || p->points.empty()) return;
    p->points.pop_back();
    d_->lay(*p);
    d_->told();
}

void MapWinPaths::choose(int path) {
    if (d_->chosen == path) return;
    d_->chosen = d_->at(path) ? path : -1;
    d_->told();
}

MapWinPaths::Row MapWinPaths::row(int path) const {
    const Impl::Path* p = d_->at(path);
    if (!p) return {};
    const Impl::Model& m = d_->models[p->model];
    Row r{p->who.name, "", false, p->run, p->round};
    if (m.kind && !m.kind->error.empty()) r.words = "Nothing to see: " + m.kind->error + ".", r.trouble = true;
    else if (m.failed) r.words = "Nothing to see: the graphics card did not take it.", r.trouble = true;
    else if (m.kind && !m.kind->goes) r.words = m.kind->note, r.trouble = true;
    else if (!p->follower) r.words = "What is solid on this map is still loading.";
    else if (r.words = path_words(*p->follower, p->run, &r.trouble); !r.trouble && !m.kind) r.words = "Loading.";
    return r;
}

bool MapWinPaths::place(int path, float at[3], float& reach) const {
    const Impl::Path* p = d_->at(path);
    if (!p || p->points.empty()) return false;
    float lo[3], hi[3];
    std::copy(p->points[0].begin(), p->points[0].end(), lo);
    std::copy(lo, lo + 3, hi);
    for (const w::PathPoint& q : p->points)
        for (size_t k = 0; k < 3; ++k) lo[k] = std::min(lo[k], q[k]), hi[k] = std::max(hi[k], q[k]);
    for (int k = 0; k < 3; ++k) at[k] = (lo[k] + hi[k]) / 2;
    reach = std::max(std::hypot(hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]) / 2, 150.0f);
    return true;
}

bool MapWinPaths::loading() const {
    return std::ranges::any_of(d_->paths, [&](const Impl::Path& p) {
        const Impl::Model& m = d_->models[p.model];
        return !m.failed && m.gpu < 0;
    });
}

void MapWinPaths::show_lines(bool on) {
    if (d_->lines == on) return;
    d_->lines = on;
    if (!on) draw(std::nullopt);
    d_->signsTold = false;
}

void MapWinPaths::device_reset() {
    for (Impl::Model& m : d_->models) m.gpu = -1, m.sent = 0;
    d_->signsTold = false;
}

bool MapWinPaths::tick(const Frame& f) {
    Impl& d = *d_;
    bool again = d.signs(f);
    if (d.paths.empty()) {
        if (std::exchange(d.onShow, false)) f.view->show_creatures({}, {}), again = true;
        return again;
    }
    if (f.coll && f.coll != d.coll) {
        for (Impl::Path& p : d.paths) p.follower.reset();
        d.coll = f.coll, d.scene = f.scene;
        d.ground.reset();
        d.through.clear();
        if (d.scene)
            for (const w::CollisionInstance& i : d.scene->collision.instances) d.through.push_back(w::is_unseen_wall(i));
        d.water = std::make_unique<w::WaterBody>();
        if (d.scene) d.water->set(d.scene->water);
        d.shownStamp = f.shown_stamp;
        for (Impl::Path& p : d.paths) p.follower = std::make_unique<w::PathFollower>(d.coll.get(), d.water.get()), d.lay(p);
    } else if (f.shown_stamp != d.shownStamp) {
        d.shownStamp = f.shown_stamp;
        for (Impl::Path& p : d.paths)
            if (p.follower) p.follower->look_again();
        d.told();
    }
    if (d.take_models(*f.view)) again = true;
    for (Impl::Path& p : d.paths) d.step(p, f.seconds);
    const bool any = d.picture(f);
    again |= (any && f.seconds > 0) || any != d.onShow;
    d.onShow = any;
    d.hear(f);
    return again;
}

std::wstring MapWinPaths::click(const Frame& f, int x, int y) {
    Impl::Path* p = d_->at(d_->drawing);
    if (!p) return {};
    if (!f.coll || !f.view) return L"Paths: what is solid on this map is still loading.";
    float from[3], dir[3];
    f.view->ray(x, y, f.cam, from, dir);
    const auto hit = f.coll->raycast(from, dir, 1e6f, w::kHitAll, d_->through.empty() ? nullptr : &d_->through);
    if (!hit) return L"Paths: nothing solid there. Click on the ground.";
    p->points.push_back({hit->point[0], hit->point[1], hit->point[2]});
    d_->lay(*p);
    d_->told();
    return {};
}

void MapWinPaths::pass(float seconds) {
    for (float t = 0; t < seconds; t += 1 / 60.0f)
        for (Impl::Path& p : d_->paths) d_->step(p, 1 / 60.0f);
}

void MapWinPaths::show(bool on, const Frame& f) {
    d_->hidden = !on;
    d_->onShow = d_->picture(f);
}

std::string MapWinPaths::report() const {
    std::string out;
    static constexpr const char* kDoing[] = {"stands", "turns", "goes", "falls", "floats", "swims"};
    for (size_t i = 0; i < d_->paths.size(); ++i) {
        const Impl::Path& p = d_->paths[i];
        out += "path " + std::to_string(i + 1) + ": " + p.who.name + ", " + row(static_cast<int>(i)).words;
        if (p.follower && p.figure) {
            const w::PathNow now = p.follower->now();
            char say[200];
            std::snprintf(say, sizeof say, " Now it %s at %.0f %.0f %.0f, heading %.0f, tilt %.1f %.1f, %s, %s", kDoing[static_cast<int>(now.doing)], now.feet[0], now.feet[1],
                          now.feet[2], now.heading, p.figure->pitch(), p.figure->roll(), p.figure->runner().status().state.c_str(), p.seen ? "seen" : "not seen");
            out += say;
        }
        out += "\n";
    }
    return out;
}

}   // namespace castlemist::ui
