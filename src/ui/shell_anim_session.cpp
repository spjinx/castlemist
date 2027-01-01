/// @file
/// @brief The animation viewer's loading session (castlemist/ui/shell_anim.h): one
///        worker thread that reads the entry, finds and loads a host model, and
///        fetches one clip at a time.
///
/// Threads. The public calls run on the UI thread: they bump a generation and queue
/// a job. The worker owns the archive handle and every cache; what it finds goes
/// back through Env::post as a closure over AnimState, dropped when the generation
/// has moved on. So AnimState is only ever touched on the UI thread.
///
/// The host map (which models use which animation files: about 950 bank files to
/// read, seconds) is built once per session on a thread of its own, with its own
/// archive handle. A file with a rig of its own shows at once and gets its list of
/// models when the map is ready; only a file with no rig waits for it. A job that needs
/// the map is put aside and queued again when it is there (defer_until_map), so the
/// worker stays free for the next click.

#include "castlemist/extract/character_sound.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/ui/shell_anim.h"
#include "castlemist/ui/shell_anim_skill.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>

#include <nlohmann/json.hpp>

#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/animator.h"

namespace castlemist::ui::shell {
namespace {

namespace cm = castlemist::model;
namespace ex = castlemist::extract;

using Bytes = std::shared_ptr<const std::vector<uint8_t>>;

/// How many other models a sequence picked from the list tries for its clip: each
/// one is a model file read (the directory cache keeps six).
constexpr size_t kSequenceModelTries = 5;

constexpr const char* kNotOpen = "The archive or the struct template did not open.";
constexpr const char* kLooking = "Looking for a model with a clip for ";

/// Takes the note of a search away that no one waits for any more.
void done_looking(AnimState& s) {
    if (s.status.rfind(kLooking, 0) == 0) s.status.clear();
}

std::string token_label(uint64_t tok) {
    std::string s = cm::labelName64(tok);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

/// The archive, opened on the worker at the first read.
class DatSource final : public AnimSource {
public:
    explicit DatSource(std::string path) : path_(std::move(path)) {}
    std::vector<uint8_t> read_file(uint32_t fileId) override {
        if (!ensure()) return {};
        try {
            return reader_(fileId);
        } catch (const std::exception&) {
            return {};
        }
    }
    std::vector<uint8_t> read_base(uint32_t baseId) override {
        if (!ensure()) return {};
        return ex::anim_read_base(dat_, baseId);
    }
    std::shared_ptr<ModelPreview> build_host(const std::vector<uint8_t>& modl) override { return build(modl, false); }
    std::shared_ptr<ModelPreview> build_full(const std::vector<uint8_t>& modl) override { return build(modl, true); }

private:
    std::shared_ptr<ModelPreview> build(const std::vector<uint8_t>& modl, bool full) {
        if (!ensure()) return nullptr;
        const auto tpl = castlemist::tpl::get_or_auto_load();
        if (!tpl) return nullptr;
        try {
            return full ? ex::build_anim_model_full(modl, dat_, *tpl) : ex::build_anim_host(modl, dat_, *tpl);
        } catch (const std::exception&) {
            return nullptr;
        }
    }
    bool ensure() {
        if (!opened_) {
            opened_ = true;
            try {
                load_dat_file(dat_, path_);
                reader_ = ex::anim_file_reader(dat_);
                ok_ = true;
            } catch (const std::exception&) {
                ok_ = false;
            }
        }
        return ok_;
    }
    std::string path_;
    Gw2Dat dat_;
    ex::AnimReadFile reader_;
    bool opened_ = false, ok_ = false;
};

} // namespace

std::unique_ptr<AnimSource> anim_dat_source(const std::string& datPath) {
    return std::make_unique<DatSource>(datPath);
}

struct AnimSession::Impl : std::enable_shared_from_this<AnimSession::Impl> {
    Env env;
    AnimState state;  // UI thread
    bool dead = false;  // UI thread: the session is gone, drop what still arrives

    // UI thread: what a host pick or a replay needs to queue the work again.
    uint32_t pick = 0;
    int last_clip = -1;
    struct SequencePlay {
        bool set = false;
        uint64_t sequence = 0;
        int machine = -1;
        bool loops = true;
        char stance = 'u';
        int variant = -1;
    } last_sequence;

    std::atomic<uint64_t> gen{0};   // the entry on show
    std::atomic<uint64_t> play{0};  // the clip asked for
    std::atomic<uint64_t> tree{0};  // the blend tree asked for

    // ---- the worker ----
    std::thread thread;
    std::mutex m;
    std::condition_variable cv, idle_cv;
    std::deque<std::function<void()>> jobs;
    bool stop = false;
    bool running = false;  // a job is in hand

    // Worker-owned from here on.
    std::unique_ptr<AnimSource> source;
    std::shared_ptr<const nlohmann::json> tpl;
    struct Entry {
        int kind = 0;
        uint32_t base = 0;
        std::vector<uint32_t> fileIds;
        Bytes bytes;
        std::shared_ptr<const ex::AnimFileView> file;
        std::shared_ptr<const ex::AnimGraphView> graph;
        uint32_t graphBase = 0;
        uint32_t remembered = 0;
    } cur;
    uint64_t curGen = 0;  // the generation `cur` was opened for

    // The host map and its thread. `mapState`, `mapWaiters` and `hostMap` are guarded by mapM while
    // Building; once Done the map is only read.
    enum class MapState { None, Building, Done, Failed };
    std::thread mapThread;
    std::mutex mapM;
    std::condition_variable mapCv;
    MapState mapState = MapState::None;
    std::optional<ex::AnimHostMap> hostMap;
    std::vector<std::function<void()>> mapWaiters;  // jobs that go on when the map is there
    // The host on show for `cur`.
    std::shared_ptr<ModelPreview> host;
    uint32_t hostFile = 0;
    bool hostSelf = false;
    bool hostShown = false;  // a host result (also "none") was posted for `cur`
    uint64_t hostTurn = 0;     // counts the host searches: a later one replaces one put aside
    bool hostPending = false;  // the search for `cur` waits for the map

    struct Dir {
        uint32_t file = 0;
        Bytes bytes;
        std::shared_ptr<const ex::AnimFileView> view;
        std::vector<uint64_t> tokens;
    };
    std::deque<Dir> dirs;                                                   // newest first, at most 6
    std::deque<std::pair<uint32_t, std::shared_ptr<ModelPreview>>> hosts;  // newest first, at most 3
    std::unordered_map<uint32_t, std::shared_ptr<const cm::SoundScript>> sounds;

    // ------------------------------------------------------------ plumbing --

    void submit(std::function<void()> job) {
        {
            std::lock_guard<std::mutex> lock(m);
            jobs.push_back(std::move(job));
            if (!thread.joinable()) thread = std::thread([this] { run(); });
        }
        cv.notify_one();
    }

    void run() {
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock<std::mutex> lock(m);
                running = false;
                if (jobs.empty()) idle_cv.notify_all();
                cv.wait(lock, [this] { return stop || !jobs.empty(); });
                if (stop) return;
                job = std::move(jobs.front());
                jobs.pop_front();
                running = true;
            }
            try {
                job();
            } catch (const std::exception&) {
                // A job that throws has posted nothing; the next one starts clean.
            }
        }
    }

    bool stale(uint64_t g) const { return gen.load() != g; }

    /// Applies @p update to the state on the UI thread, unless the entry has moved on.
    void post(uint64_t g, std::function<void(AnimState&)> update) {
        if (!env.post) return;
        env.post([self = shared_from_this(), g, update = std::move(update)] {
            if (self->dead || self->gen.load() != g) return;
            update(self->state);
            ++self->state.serial;
            if (self->env.changed) self->env.changed();
        });
    }

    bool ensure_source() {
        if (!tpl && env.tpl) tpl = env.tpl();
        if (!source && env.open) source = env.open();
        return tpl && source;
    }

    ex::AnimReadFile reader() {
        return [this](uint32_t id) { return source ? source->read_file(id) : std::vector<uint8_t>(); };
    }

    // -------------------------------------------------------------- caches --

    const Dir* directory(uint32_t file) {
        for (auto it = dirs.begin(); it != dirs.end(); ++it)
            if (it->file == file) {
                if (it != dirs.begin()) {
                    Dir d = std::move(*it);
                    dirs.erase(it);
                    dirs.push_front(std::move(d));
                }
                return &dirs.front();
            }
        std::vector<uint8_t> bytes = source->read_file(file);
        if (bytes.empty()) return nullptr;
        Dir d;
        d.file = file;
        d.view = std::make_shared<ex::AnimFileView>(ex::read_anim_file(bytes, *tpl, /*decode=*/false));
        if (!d.view->isModel) return nullptr;
        for (const ex::AnimClipInfo& c : d.view->clips) d.tokens.push_back(c.token);
        d.bytes = std::make_shared<const std::vector<uint8_t>>(std::move(bytes));
        dirs.push_front(std::move(d));
        if (dirs.size() > 6) dirs.pop_back();
        return &dirs.front();
    }

    std::shared_ptr<ModelPreview> host_for(uint32_t file) {
        for (auto it = hosts.begin(); it != hosts.end(); ++it)
            if (it->first == file) {
                auto hit = *it;
                hosts.erase(it);
                hosts.push_front(hit);
                return hit.second;
            }
        const std::vector<uint8_t> bytes = source->read_file(file);
        if (bytes.empty()) return nullptr;
        std::shared_ptr<ModelPreview> h = source->build_host(bytes);
        if (!h) return nullptr;
        hosts.emplace_front(file, h);
        if (hosts.size() > 3) hosts.pop_back();
        return h;
    }

    std::shared_ptr<const cm::SoundScript> sound_script(uint32_t file) {
        if (!file) return nullptr;
        const auto it = sounds.find(file);
        if (it != sounds.end()) return it->second;
        std::shared_ptr<const cm::SoundScript> s;
        try {
            const std::vector<uint8_t> bytes = source->read_file(file);
            if (!bytes.empty()) {
                cm::SoundScript parsed = cm::Extractor(bytes, *tpl).parseSoundScript();
                if (parsed.present) s = std::make_shared<const cm::SoundScript>(std::move(parsed));
            }
        } catch (const std::exception&) {
        }
        if (sounds.size() >= 16) sounds.clear();
        sounds.emplace(file, s);
        return s;
    }

    /// Which models use which animation files, read once from the graph's models, on
    /// the map thread. Not tied to an entry: the map serves every animation file of
    /// the session, so only the session's end stops it.
    void start_host_map() {
        if (!cur.graphBase) return;
        std::lock_guard<std::mutex> lock(mapM);
        if (mapState != MapState::None) return;
        mapState = MapState::Building;
        mapThread = std::thread([this, graphBase = cur.graphBase] {
            std::optional<ex::AnimHostMap> map;
            try {
                std::unique_ptr<AnimSource> src = env.open ? env.open() : nullptr;
                const std::shared_ptr<const nlohmann::json> t = env.tpl ? env.tpl() : nullptr;
                const std::vector<uint8_t> anic = src && t ? src->read_base(graphBase) : std::vector<uint8_t>();
                if (!anic.empty()) {
                    const ex::AnimGraphView graph = ex::read_anim_graph(anic, *t);
                    std::vector<uint32_t> models;
                    for (const cm::AnimMachineModelRef& r : graph.set.models) models.push_back(r.modelFileId);
                    ex::AnimHostMap built = ex::build_anim_host_map(
                        models, *t, [&src](uint32_t id) { return src->read_file(id); }, [this] {
                            std::lock_guard<std::mutex> stopLock(m);
                            return stop;
                        });
                    if (built.complete) map = std::move(built);
                }
            } catch (const std::exception&) {
            }
            {
                std::lock_guard<std::mutex> done(mapM);
                hostMap = std::move(map);
                mapState = hostMap ? MapState::Done : MapState::Failed;
                // Queued before the state can be seen: whoever saw the map finish also
                // finds this job in the worker's queue (drain()).
                submit([this] { job_candidates(); });
                for (auto& job : mapWaiters) submit(std::move(job));
                mapWaiters.clear();
            }
            mapCv.notify_all();
        });
    }

    /// Puts @p job aside until the map thread ends, whatever it ends with. The caller
    /// returns then: the worker has other work to do. @p job checks for itself whether it is
    /// still wanted.
    /// @return false when there is no map to wait for; @p job is not taken.
    bool defer_until_map(std::function<void()> job) {
        std::lock_guard<std::mutex> lock(mapM);
        if (mapState != MapState::Building) return false;
        mapWaiters.push_back(std::move(job));
        return true;
    }

    /// Waits for the map thread, whatever it ends with. Not for the worker.
    void wait_host_map() {
        std::unique_lock<std::mutex> lock(mapM);
        mapCv.wait(lock, [this] { return mapState != MapState::Building; });
    }

    bool host_map_ready() {
        std::lock_guard<std::mutex> lock(mapM);
        return mapState == MapState::Done;
    }

    /// The map arrived: the entry on show learns which models use it.
    void job_candidates() {
        if (cur.kind != 1 || !cur.file || !hostShown) return;
        post(curGen, [c = known_hosts()](AnimState& s) { s.host_candidates = c; });
    }

    std::vector<uint32_t> known_hosts() {
        std::vector<uint32_t> out;
        if (!host_map_ready()) return out;
        for (uint32_t f : cur.fileIds) {
            const auto it = hostMap->hosts.find(f);
            if (it == hostMap->hosts.end()) continue;
            for (uint32_t h : it->second)
                if (std::find(out.begin(), out.end(), h) == out.end()) out.push_back(h);
        }
        return out;
    }

    void post_host(uint64_t g, bool picked, std::vector<uint32_t> candidates, std::string status, std::string stances = {}) {
        hostShown = true;
        post(g, [h = host, file = hostFile, self = hostSelf, picked, candidates = std::move(candidates),
                 status = std::move(status), stances = std::move(stances)](AnimState& s) {
            s.host = h;
            s.host_file = file;
            s.host_self = self;
            s.host_picked = picked;
            s.host_full = false;
            s.host_searching = false;
            s.host_candidates = candidates;
            if (!stances.empty()) s.stances = stances;
            s.status = status;
            ++s.host_serial;
        });
    }

    // ------------------------------------------------------- kind 1: a file --

    /// Finds the model that shows the file, posts it, and goes on with @p then. Without a
    /// pick and a rig of its own that is when the map is there, in a job of its own.
    void resolve_file_host(uint64_t g, uint32_t picked, std::function<void()> then) {
        const uint64_t turn = ++hostTurn;
        hostPending = false;
        const ex::AnimFileView& view = *cur.file;
        const bool own_rig = view.hasSkeleton || view.externalSkeleton != 0 || view.hasGeometry;
        std::vector<uint32_t> order;
        bool self = false;
        start_host_map();
        if (picked) {
            order.push_back(picked);
        } else if (own_rig) {
            self = true;  // at once; the models that use the file follow (job_candidates)
        } else {
            if (defer_until_map([this, g, turn, then] {
                    if (!stale(g) && hostTurn == turn) resolve_file_host(g, 0, then);
                })) {
                hostPending = true;
                post(g, [](AnimState& s) {
                    s.host_searching = true;
                    s.status = "Looking up the models that use this file";
                });
                return;
            }
            order = known_hosts();
            if (order.empty() && cur.remembered) order.push_back(cur.remembered);
        }
        std::shared_ptr<ModelPreview> h;
        uint32_t file = 0;
        if (self) {
            h = source->build_host(*cur.bytes);
        } else {
            for (size_t i = 0; i < order.size() && i < 4 && !h; ++i) {
                h = host_for(order[i]);
                if (h) file = order[i];
            }
        }
        if (stale(g)) return;
        host = h;
        hostFile = h ? file : 0;
        hostSelf = h && self;
        std::string status;
        if (!h) {
            status = picked ? "Model " + std::to_string(picked) + " did not load. Pick another."
                            : self ? "This file's rig did not load."
                                   : "No model is known for this clip. Pick one to see it play.";
        }
        post_host(g, picked != 0 && h != nullptr, known_hosts(), std::move(status));
        then();
    }

    /// Nothing more to load for the click @p p.
    void post_idle(uint64_t g, uint64_t p) {
        post(g, [p, self = this](AnimState& s) {
            if (self->play.load() == p) s.busy = false;
        });
    }

    void finish_clip(uint64_t g, uint64_t p, ex::AnimClipLoad load, int index, std::string name,
                     std::vector<ex::AnimEvent> extra, std::shared_ptr<AnimSkill> skill = nullptr) {
        auto carrier = std::make_shared<ModelPreview>();
        if (host) carrier->joints = host->joints;  // the effect tracks bind to the host's joints
        std::vector<cm::AnimClip> clips = {load.clip};
        for (const ex::AnimClipLoad& next : load.next) clips.push_back(next.clip);
        ex::set_preview_clips(*carrier, clips);
        if (carrier->animClips.size() != clips.size()) {
            std::string why = "The clip did not decode";
            if (!carrier->animClipErrors.empty()) why += ": " + carrier->animClipErrors.front().message;
            post(g, [p, self = this, why](AnimState& s) {
                if (self->play.load() != p) return;
                s.busy = false;
                s.error = why;
            });
            return;
        }
        const castlemist::granny::Anim& a = carrier->animClips.front();
        std::vector<std::string> bones, joints;
        for (const auto& t : a.tracks) bones.push_back(t.name);
        if (host)
            for (const auto& j : host->joints) joints.push_back(j.name);
        const ex::AnimFit fit = ex::clip_fit(bones, joints);
        // A race names no script itself: what it plays on, else the race's own file, else by the bones.
        const ex::CharacterBody* body = ex::character_body(hostFile);
        for (const uint32_t f : cur.fileIds)
            if (!body) body = ex::character_body(f);
        if (!body) body = ex::character_body_of_bones(joints);
        const auto script = host ? sound_script(host->soundScript ? host->soundScript : body ? body->script : 0) : nullptr;
        std::vector<ex::AnimEvent> events;
        std::vector<float> parts;
        float length = 0;
        ex::SkillClip in_parts;
        const auto add = [&](const std::vector<ex::AnimEvent>& more) {
            for (ex::AnimEvent e : more) {
                e.time += length;
                events.push_back(std::move(e));
            }
        };
        for (size_t i = 0; i < clips.size(); ++i) {
            const ex::AnimClipLoad& part = i ? load.next[i - 1] : load;
            add(part.events);
            if (script && part.clip.token) add(ex::sound_events(*script, part.clip.token));
            const float seconds = carrier->animClips[i].duration;
            (part.part == 0 ? in_parts.start : part.part == 1 ? in_parts.loop : in_parts.end) = seconds;
            parts.push_back(seconds);
            length += seconds;
        }
        if (script && load.part >= 0) {  // keyed on the whole name
            length = 0;
            add(ex::sound_events(*script, load.clip.token & 0x0FFFFFFFFFFFFFFFull));
            for (float seconds : parts) length += seconds;
        }
        in_parts.length = length;
        if (load.part < 0) in_parts.start = in_parts.loop = in_parts.end = 0;
        if (clips.size() < 2) parts.clear();
        if (skill) {
            skill->clip_events = events;
            skill->clip = in_parts;
        }
        events.insert(events.end(), extra.begin(), extra.end());
        std::stable_sort(events.begin(), events.end(), [](const ex::AnimEvent& x, const ex::AnimEvent& y) { return x.time < y.time; });
        if (name.empty()) name = a.name;
        post(g, [p, self = this, carrier, index, token = load.clip.token, file = load.clip.lodFileId, name, duration = length, parts = std::move(parts),
                 fit, events = std::move(events), skill = std::move(skill)](AnimState& s) {
            if (self->play.load() != p) return;
            s.clip = carrier;
            s.clip_index = index;
            s.clip_token = token;
            s.clip_file = file;
            s.clip_name = name;
            s.duration = duration;
            s.parts = parts;
            s.fit = fit;
            s.events = events;
            s.skill = skill;
            s.busy = false;
            s.error.clear();
            if (!s.blend_busy) done_looking(s);
            ++s.clip_serial;
        });
    }

    void fail_clip(uint64_t g, uint64_t p, std::string why) {
        post(g, [p, self = this, why = std::move(why)](AnimState& s) {
            if (self->play.load() != p) return;
            s.busy = false;
            s.error = why;
            if (!s.blend_busy) done_looking(s);
        });
    }

    /// As fail_clip(), for a skill: its times still run, with the model in its rest pose.
    void fail_skill(uint64_t g, uint64_t p, const SequencePlay& q, std::string why) {
        const cm::AnimSequenceData* data =
            q.machine < 0 ? sequence_data({castlemist::ripper::fill_stance(q.sequence, q.stance), q.sequence}, q.variant) : nullptr;
        if (data && ex::sequence_length(*data) > 0) {
            auto skill = std::make_shared<AnimSkill>();
            skill->data = *data;
            post(g, [p, self = this, skill, name = anim_sequence_label(q.sequence)](AnimState& s) {
                if (self->play.load() != p) return;
                s.clip.reset();
                s.clip_index = -1;
                s.clip_token = 0;
                s.clip_file = 0;
                s.clip_name = name;
                s.duration = 0.0f;
                s.parts.clear();
                s.events.clear();
                s.skill = skill;
                ++s.clip_serial;
            });
        }
        fail_clip(g, p, std::move(why));
    }

    void job_play_clip(uint64_t g, uint64_t p, int index) {
        if (stale(g) || play.load() != p) return;
        if (!ensure_source()) {
            fail_clip(g, p, kNotOpen);
            return;
        }
        if (hostPending) {  // the clip is fitted to the model: after the search, which is queued before this
            const auto again = [this, g, p, index] { job_play_clip(g, p, index); };
            if (!defer_until_map(again)) submit(again);
            return;
        }
        fetch_file_clip(g, p, index);
    }

    void fetch_file_clip(uint64_t g, uint64_t p, int index) {
        if (!cur.file || index < 0 || static_cast<size_t>(index) >= cur.file->clips.size()) return;
        const ex::AnimClipInfo& info = cur.file->clips[static_cast<size_t>(index)];
        std::string err;
        auto load = ex::fetch_anim_clip(*cur.bytes, *tpl, reader(), {info.token, info.ownIndex, info.bankFileId, true}, &err);
        if (stale(g) || play.load() != p) return;
        if (!load) {
            fail_clip(g, p, "Clip " + (info.name.empty() ? std::to_string(index + 1) : info.name) + ": " + err);
            return;
        }
        finish_clip(g, p, std::move(*load), index, info.name, {});
    }

    void job_open_file(uint64_t g, Entry e, uint32_t picked) {
        if (stale(g)) return;
        if (!ensure_source()) {
            post(g, [](AnimState& s) {
                s.loading = false;
                s.error = "No struct template is loaded (File > Load Struct JSON).";
            });
            return;
        }
        cur = std::move(e);
        curGen = g;
        host.reset();
        hostFile = 0;
        hostSelf = false;
        hostShown = false;
        hostPending = false;
        auto view = std::make_shared<ex::AnimFileView>(ex::read_anim_file(*cur.bytes, *tpl));
        cur.file = view;
        if (stale(g)) return;
        const uint64_t p = play.load();
        post(g, [view, p, self = this](AnimState& s) {
            s.file = view;
            s.loading = false;
            if (self->play.load() == p) s.busy = view->hasAnim;  // else a click has its own say
            if (!view->isModel) s.error = "This file did not read as a model.";
        });
        if (!view->isModel) return;
        // A file that is one clip shows it at once; a bank waits for a click.
        resolve_file_host(g, picked, [this, g, p, one = view->clips.size() == 1] {
            if (one) fetch_file_clip(g, p, 0);
            else post_idle(g, p);
        });
    }

    // ------------------------------------------------------ kind 2: the graph --

    void job_open_graph(uint64_t g, Entry e) {
        if (stale(g)) return;
        if (!ensure_source()) {
            post(g, [](AnimState& s) {
                s.loading = false;
                s.error = "No struct template is loaded (File > Load Struct JSON).";
            });
            return;
        }
        cur = std::move(e);
        curGen = g;
        host.reset();
        hostFile = 0;
        hostSelf = false;
        hostShown = false;
        hostPending = false;
        auto graph = std::make_shared<ex::AnimGraphView>(ex::read_anim_graph(*cur.bytes, *tpl));
        cur.graph = graph;
        if (stale(g)) return;
        post(g, [graph](AnimState& s) {
            s.graph = graph;
            s.loading = false;
            if (!graph->ok) s.error = "This file holds no animation machines the template knows.";
            else s.status = "Pick a state or a sequence to play its clip.";
        });
    }

    void job_play_sequence(uint64_t g, uint64_t p, SequencePlay q, uint32_t picked) {
        if (stale(g) || play.load() != p) return;
        if (!cur.graph || !ensure_source()) {
            fail_clip(g, p, kNotOpen);
            return;
        }
        const ex::AnimGraphView& graph = *cur.graph;
        const std::vector<uint32_t> bound = q.machine >= 0 ? anim_machine_models(graph, q.machine) : std::vector<uint32_t>();
        uint32_t model = picked;
        if (!model && !bound.empty()) model = bound.front();
        if (!model && hostShown && host) model = hostFile;  // the list plays on the model on show
        if (!model) model = cur.remembered;
        if (!model && !graph.set.models.empty()) model = graph.set.models.front().modelFileId;
        const std::string what = anim_sequence_label(q.sequence);
        if (!model) {
            fail_skill(g, p, q, "No model is bound to this machine. Pick one to play " + what + ".");
            return;
        }
        const Dir* dir = directory(model);
        if (stale(g) || play.load() != p) return;
        if (!dir) {
            fail_clip(g, p, "Model file " + std::to_string(model) + " did not load.");
            return;
        }
        Dir d = *dir;  // the cache may move while the clip loads
        int idx = castlemist::ripper::find_clip(q.sequence, d.tokens, q.stance, q.loops, graph.extras.fallbacks);
        // A sequence picked from the list (no machine) that the model on hand cannot
        // play, unless the user picked that model: a model bound to a machine that plays
        // it, else one of the file's models whose clips (the host map) include it.
        if (idx < 0 && !picked && q.machine < 0) {
            const auto try_model = [&](uint32_t other) {
                const Dir* o = directory(other);
                if (!o) return false;
                const int at = castlemist::ripper::find_clip(q.sequence, o->tokens, q.stance, q.loops, graph.extras.fallbacks);
                if (at < 0) return false;
                model = other;
                d = *o;
                idx = at;
                return true;
            };
            size_t tried = 0;
            for (uint32_t other : anim_sequence_models(graph, q.sequence)) {
                if (other == model) continue;
                if (++tried > kSequenceModelTries) break;
                const bool hit = try_model(other);
                if (stale(g) || play.load() != p) return;
                if (hit) break;
            }
            if (idx < 0) {
                start_host_map();
                if (defer_until_map([this, g, p, q, picked] {
                        if (play.load() == p) job_play_sequence(g, p, q, picked);
                        else post(g, [](AnimState& s) { if (!s.busy && !s.blend_busy) done_looking(s); });
                    })) {
                    post(g, [what, p, self = this](AnimState& s) {
                        if (self->play.load() == p) s.status = kLooking + what;
                    });
                    return;
                }
                tried = 0;
                for (size_t k = 0; idx < 0 && host_map_ready() && k < graph.set.models.size(); ++k) {
                    const uint32_t other = graph.set.models[k].modelFileId;
                    const auto it = hostMap->tokens.find(other);
                    if (other == model || it == hostMap->tokens.end() ||
                        castlemist::ripper::find_clip(q.sequence, it->second, q.stance, q.loops, graph.extras.fallbacks) < 0)
                        continue;
                    if (++tried > kSequenceModelTries) break;
                    const bool hit = try_model(other);
                    if (stale(g) || play.load() != p) return;
                    if (hit) break;
                }
            }
        }
        const std::string stances = anim_stances(d.tokens);
        if (idx < 0) {
            // Still show the model, so the next pick has something to play on.
            show_graph_host(g, model, d, picked != 0, bound, stances);
            fail_skill(g, p, q, "Model " + std::to_string(model) + " has no clip for " + what + " (stance " + std::string(1, q.stance) + ").");
            return;
        }
        const ex::AnimClipInfo& info = d.view->clips[static_cast<size_t>(idx)];
        std::string err;
        ex::AnimClipRequest want{info.token, info.ownIndex, info.bankFileId, true};
        // One part of a clip in parts that the file holds itself: a skill plays them all.
        const uint64_t whole = info.token & 0x0FFFFFFFFFFFFFFFull;
        for (const cm::AnimCompound& k : d.view->compounds)
            if (whole != info.token && q.machine < 0 && k.token == whole) want = {whole, -1, 0, true};
        auto load = ex::fetch_anim_clip(*d.bytes, *tpl, reader(), want, &err);
        if (stale(g) || play.load() != p) return;
        show_graph_host(g, model, d, picked != 0, bound, stances);
        if (stale(g) || play.load() != p) return;
        if (!load) {
            fail_skill(g, p, q, "Clip " + info.name + ": " + err);
            return;
        }
        // The sequence chunk's entry for this clip: by the clip's own name, then the
        // template with its stance filled in, then the template as it is.
        const std::vector<uint64_t> names = {info.token & 0x0FFFFFFFFFFFFFFFull, castlemist::ripper::fill_stance(q.sequence, q.stance),
                                             q.sequence};
        std::shared_ptr<AnimSkill> skill;
        const cm::AnimSequenceData* data = q.machine < 0 ? sequence_data(names, q.variant) : nullptr;
        if (data && ex::sequence_length(*data) > 0) {
            skill = std::make_shared<AnimSkill>();
            skill->data = *data;
        }
        finish_clip(g, p, std::move(*load), -1, info.name, sequence_extra(names, q.variant), std::move(skill));
    }

    /// What the graph's sequence chunk keys on a clip: the first of @p names it has.
    std::vector<ex::AnimEvent> sequence_extra(const std::vector<uint64_t>& names, int variant) {
        const cm::AnimSequenceData* data = sequence_data(names, variant);
        return data ? ex::sequence_events(*data) : std::vector<ex::AnimEvent>();
    }
    /// Variant @p variant (-1: the plain one) of the first of @p names the chunk has; null for none.
    const cm::AnimSequenceData* sequence_data(const std::vector<uint64_t>& names, int variant) const {
        const ex::AnimGraphView& graph = *cur.graph;
        for (uint64_t n : names) {
            const auto it = graph.sequenceIndex.find(n);
            if (it == graph.sequenceIndex.end()) continue;
            const cm::AnimSequence& s = graph.extras.sequences[it->second];
            if (s.animationData.empty()) break;
            size_t v = 0;
            if (variant >= 0 && static_cast<size_t>(variant) < s.animationData.size()) {
                v = static_cast<size_t>(variant);
            } else {
                for (size_t i = 0; i < s.animationData.size(); ++i)
                    if (s.animationData[i].token == 0) { v = i; break; }
            }
            return &s.animationData[v];
        }
        return nullptr;
    }

    // ------------------------------------------------- the proposed blend tree --

    void job_blend(uint64_t g, uint64_t b, uint64_t sequence, uint32_t picked, char stance) {
        if (stale(g) || tree.load() != b) return;
        auto blend = std::make_shared<AnimBlend>();
        std::shared_ptr<const ex::AnimFileView> view = cur.file;
        const auto give_up = [&](std::string why) {
            post(g, [b, self = this, why = std::move(why)](AnimState& s) {
                if (self->tree.load() != b) return;
                s.blend_busy = false;
                s.error = why;
                done_looking(s);
            });
        };
        if (!ensure_source() || (cur.kind == 2 && !cur.graph)) {
            give_up(kNotOpen);
            return;
        }
        if (cur.kind == 2) {
            const ex::AnimGraphView& graph = *cur.graph;
            const std::vector<uint32_t> bound = sequence ? anim_sequence_models(graph, sequence) : std::vector<uint32_t>();
            std::vector<uint32_t> order;
            if (picked) {
                order.push_back(picked);
            } else {
                if (hostShown && host) order.push_back(hostFile);
                order.insert(order.end(), bound.begin(), bound.begin() + std::min(bound.size(), kSequenceModelTries));
                if (cur.remembered) order.push_back(cur.remembered);
                if (!graph.set.models.empty()) order.push_back(graph.set.models.front().modelFileId);
            }
            // The first that can play the sequence, else the first that loads.
            std::optional<Dir> found;
            bool fits = false;
            const auto try_model = [&](uint32_t m) {
                const Dir* d = m ? directory(m) : nullptr;
                if (!d) return;
                fits = !sequence || castlemist::ripper::find_clip(sequence, d->tokens, stance) >= 0;
                if (!found || fits) found = *d;
            };
            for (size_t k = 0; k < order.size() && !fits; ++k) {
                try_model(order[k]);
                if (stale(g) || tree.load() != b) return;
            }
            // No machine plays it on them: one of the file's models that has a clip for it.
            if (!fits && !picked) {
                start_host_map();
                if (defer_until_map([this, g, b, sequence, picked, stance] {
                        if (tree.load() == b) job_blend(g, b, sequence, picked, stance);
                        else post(g, [](AnimState& s) { if (!s.busy && !s.blend_busy) done_looking(s); });
                    })) {
                    post(g, [b, self = this, what = anim_sequence_label(sequence)](AnimState& s) {
                        if (self->tree.load() == b) s.status = kLooking + what;
                    });
                    return;
                }
                size_t tried = 0;
                for (size_t k = 0; !fits && host_map_ready() && k < graph.set.models.size() && tried < kSequenceModelTries; ++k) {
                    const uint32_t m = graph.set.models[k].modelFileId;
                    const auto it = hostMap->tokens.find(m);
                    if (it == hostMap->tokens.end() || castlemist::ripper::find_clip(sequence, it->second, stance) < 0) continue;
                    ++tried;
                    try_model(m);
                    if (stale(g) || tree.load() != b) return;
                }
            }
            if (!found) {
                give_up(picked ? "Model file " + std::to_string(picked) + " did not load." : "No model is known for this graph. Pick one.");
                return;
            }
            show_graph_host(g, found->file, *found, picked != 0, bound, anim_stances(found->tokens));
            if (stale(g) || tree.load() != b) return;
            blend->model = found->file;
            // The directory skips the clips' curves, and with them the lengths of the file's own.
            view = found->view->ownClips > 1 ? std::make_shared<const ex::AnimFileView>(ex::read_anim_file(*found->bytes, *tpl)) : found->view;
            if (view->clips.size() != found->view->clips.size()) view = found->view;
        }
        if (!view) {
            give_up("This file did not read as a model.");
            return;
        }
        const uint32_t model = blend->model;
        blend = std::make_shared<AnimBlend>(*anim_blend_of(*view));
        blend->model = model;
        post_blend(g, b, blend, false);
        // An import names its clips and their lengths, not their speeds: those are in the
        // bank itself. One bank per job, so that a click on a clip does not wait for all.
        if (!view->imports.empty()) submit([this, g, b, blend, view] { job_blend_speeds(g, b, blend, view, 0); });
    }

    void post_blend(uint64_t g, uint64_t b, std::shared_ptr<const AnimBlend> blend, bool update) {
        post(g, [b, self = this, blend = std::move(blend), update](AnimState& s) {
            if (self->tree.load() != b) return;
            s.blend = blend;
            s.blend_busy = false;
            if (!update && s.kind == 2) {  // a file's list asks for the speeds by itself: what the host said stays
                s.error.clear();
                s.status.clear();
            }
        });
    }

    void job_blend_speeds(uint64_t g, uint64_t b, std::shared_ptr<AnimBlend> blend, std::shared_ptr<const ex::AnimFileView> view, size_t import) {
        if (stale(g) || tree.load() != b || !source || !tpl) return;
        const uint32_t bank = view->imports[import];
        const auto wants = [&](size_t i) { return view->clips[i].bankFileId == bank && view->clips[i].token; };
        bool any = false, changed = false;
        for (size_t i = 0; i < view->clips.size() && !any; ++i) any = wants(i);
        if (any) {
            const std::vector<uint8_t> bytes = source->read_file(bank);
            if (!bytes.empty()) {
                std::unordered_map<uint64_t, float> speeds;
                for (const ex::AnimClipInfo& c : ex::read_anim_file(bytes, *tpl, /*decode=*/false).clips)
                    if (c.ownIndex >= 0 && c.moveSpeed > 0) speeds.emplace(c.token, c.moveSpeed);
                if (!speeds.empty()) {
                    // The tree on show is read on the UI thread: change a copy.
                    auto next = std::make_shared<AnimBlend>(*blend);
                    for (size_t i = 0; i < view->clips.size(); ++i)
                        if (wants(i))
                            if (const auto it = speeds.find(view->clips[i].token); it != speeds.end()) next->clips[i].speed = it->second, changed = true;
                    if (changed) blend = std::move(next);
                }
            }
        }
        if (stale(g) || tree.load() != b) return;
        if (changed) post_blend(g, b, blend, true);
        if (++import < view->imports.size()) submit([this, g, b, blend, view, import] { job_blend_speeds(g, b, blend, view, import); });
    }

    void job_play_blend(uint64_t g, uint64_t p, uint32_t model, uint64_t token, int index, std::string name) {
        if (stale(g) || play.load() != p) return;
        if (!cur.graph || !ensure_source()) {
            fail_clip(g, p, kNotOpen);
            return;
        }
        const Dir* dir = directory(model);
        if (stale(g) || play.load() != p) return;
        if (!dir || static_cast<size_t>(index) >= dir->view->clips.size()) {
            fail_clip(g, p, "Model file " + std::to_string(model) + " did not load.");
            return;
        }
        const Dir d = *dir;  // the cache may move while the clip loads
        const ex::AnimClipInfo& info = d.view->clips[static_cast<size_t>(index)];
        show_graph_host(g, model, d, false, {}, anim_stances(d.tokens));
        if (stale(g) || play.load() != p) return;
        std::string err;
        auto load = ex::fetch_anim_clip(*d.bytes, *tpl, reader(), {info.token, info.ownIndex, info.bankFileId, true}, &err);
        if (stale(g) || play.load() != p) return;
        if (!load) {
            fail_clip(g, p, "Clip " + name + ": " + err);
            return;
        }
        finish_clip(g, p, std::move(*load), -1, info.name, sequence_extra({token & 0x0FFFFFFFFFFFFFFFull}, -1));
    }

    void show_graph_host(uint64_t g, uint32_t model, const Dir& d, bool picked, const std::vector<uint32_t>& bound,
                         const std::string& stances) {
        if (hostShown && host && hostFile == model) return;
        std::shared_ptr<ModelPreview> h;
        for (auto& kv : hosts)
            if (kv.first == model) h = kv.second;
        if (!h) {
            h = source->build_host(*d.bytes);
            if (h) {
                hosts.emplace_front(model, h);
                if (hosts.size() > 3) hosts.pop_back();
            }
        }
        if (stale(g)) return;
        host = h;
        hostFile = h ? model : 0;
        hostSelf = false;
        post_host(g, picked && h != nullptr, bound,
                  h ? std::string() : "Model file " + std::to_string(model) + " has no rig to show.", stances);
    }
};

AnimSession::AnimSession(Env env) : impl_(std::make_shared<Impl>()) { impl_->env = std::move(env); }

AnimSession::~AnimSession() {
    impl_->dead = true;
    ++impl_->gen;
    {
        std::lock_guard<std::mutex> lock(impl_->m);
        impl_->stop = true;
    }
    impl_->cv.notify_all();
    // The map thread first: it queues jobs for the worker when it ends.
    if (impl_->mapThread.joinable()) impl_->mapThread.join();
    if (impl_->thread.joinable()) impl_->thread.join();
}

const AnimState& AnimSession::state() const { return impl_->state; }

void AnimSession::open_file(uint32_t base, std::vector<uint32_t> fileIds, Bytes bytes, uint32_t graphBase,
                            uint32_t rememberedHost) {
    Impl& i = *impl_;
    const uint64_t g = ++i.gen;
    ++i.play;
    i.pick = 0;
    i.last_clip = -1;
    i.last_sequence = {};
    const uint64_t serial = i.state.serial, hs = i.state.host_serial, cs = i.state.clip_serial;
    i.state = AnimState{};
    i.state.kind = 1;
    i.state.base = base;
    i.state.loading = true;
    i.state.serial = serial + 1;
    i.state.host_serial = hs + 1;  // the old host is not this entry's
    i.state.clip_serial = cs + 1;
    Impl::Entry e;
    e.kind = 1;
    e.base = base;
    e.fileIds = std::move(fileIds);
    e.bytes = std::move(bytes);
    e.graphBase = graphBase;
    e.remembered = rememberedHost;
    i.submit([impl = impl_, g, e = std::move(e)]() mutable { impl->job_open_file(g, std::move(e), 0); });
    if (i.env.changed) i.env.changed();
}

void AnimSession::open_graph(uint32_t base, Bytes bytes, uint32_t rememberedModel) {
    Impl& i = *impl_;
    const uint64_t g = ++i.gen;
    ++i.play;
    i.pick = 0;
    i.last_clip = -1;
    i.last_sequence = {};
    const uint64_t serial = i.state.serial, hs = i.state.host_serial, cs = i.state.clip_serial;
    i.state = AnimState{};
    i.state.kind = 2;
    i.state.base = base;
    i.state.loading = true;
    i.state.serial = serial + 1;
    i.state.host_serial = hs + 1;
    i.state.clip_serial = cs + 1;
    Impl::Entry e;
    e.kind = 2;
    e.base = base;
    e.bytes = std::move(bytes);
    e.graphBase = base;  // the host map reads this file's models
    e.remembered = rememberedModel;
    i.submit([impl = impl_, g, e = std::move(e)]() mutable { impl->job_open_graph(g, std::move(e)); });
    if (i.env.changed) i.env.changed();
}

void AnimSession::close() {
    Impl& i = *impl_;
    if (i.state.kind == 0) return;
    ++i.gen;
    ++i.play;
    i.pick = 0;
    i.last_clip = -1;
    i.last_sequence = {};
    const uint64_t serial = i.state.serial, hs = i.state.host_serial, cs = i.state.clip_serial;
    i.state = AnimState{};
    i.state.serial = serial + 1;
    i.state.host_serial = hs + 1;
    i.state.clip_serial = cs + 1;
    // The worker lets go of the entry's bytes; its caches stay for the next one.
    i.submit([impl = impl_] {
        impl->cur = Impl::Entry{};
        impl->host.reset();
        impl->hostShown = false;
    });
    if (i.env.changed) i.env.changed();
}

void AnimSession::play_clip(int index) {
    Impl& i = *impl_;
    if (i.state.kind != 1 || !i.state.file || index < 0 || static_cast<size_t>(index) >= i.state.file->clips.size()) return;
    const uint64_t g = i.gen.load();
    const uint64_t p = ++i.play;
    i.last_clip = index;
    i.state.busy = true;
    i.state.error.clear();
    ++i.state.serial;
    i.submit([impl = impl_, g, p, index] { impl->job_play_clip(g, p, index); });
    if (i.env.changed) i.env.changed();
}

void AnimSession::play_sequence(uint64_t sequence, int machine, bool loops, char stance, int variant) {
    Impl& i = *impl_;
    if (i.state.kind != 2 || !i.state.graph || !sequence) return;
    const uint64_t g = i.gen.load();
    const uint64_t p = ++i.play;
    Impl::SequencePlay q;
    q.set = true;
    q.sequence = sequence;
    q.machine = machine;
    q.loops = loops;
    q.stance = stance >= 'a' && stance <= 'z' ? stance : 'u';
    q.variant = variant;
    i.last_sequence = q;
    i.state.busy = true;
    i.state.error.clear();
    ++i.state.serial;
    i.submit([impl = impl_, g, p, q, picked = i.pick] { impl->job_play_sequence(g, p, q, picked); });
    if (i.env.changed) i.env.changed();
}

void AnimSession::build_blend(uint64_t sequence) {
    Impl& i = *impl_;
    if ((i.state.kind != 1 || !i.state.file) && (i.state.kind != 2 || !i.state.graph)) return;
    const uint64_t g = i.gen.load();
    const uint64_t b = ++i.tree;
    i.state.blend_busy = true;
    ++i.state.serial;
    i.submit([impl = impl_, g, b, sequence, picked = i.pick] { impl->job_blend(g, b, sequence, picked, 'u'); });
    if (i.env.changed) i.env.changed();
}

void AnimSession::play_blend_clip(int index) {
    Impl& i = *impl_;
    const std::shared_ptr<const AnimBlend> blend = i.state.blend;
    if (!blend || index < 0 || static_cast<size_t>(index) >= blend->clips.size()) return;
    if (i.state.kind == 1) {
        play_clip(index);  // the tree lists the file's own clips, in its order
        return;
    }
    if (i.state.kind != 2) return;
    const uint64_t g = i.gen.load();
    const uint64_t p = ++i.play;
    i.last_sequence = {};
    i.state.busy = true;
    i.state.error.clear();
    ++i.state.serial;
    const castlemist::ripper::BlendClip& c = blend->clips[static_cast<size_t>(index)];
    i.submit([impl = impl_, g, p, model = blend->model, token = c.token, index, name = c.name] {
        impl->job_play_blend(g, p, model, token, index, name);
    });
    if (i.env.changed) i.env.changed();
}

void AnimSession::pick_host(uint32_t fileId) {
    Impl& i = *impl_;
    if (i.state.kind == 0) return;
    i.pick = fileId;
    const uint64_t g = i.gen.load();
    const uint64_t p = ++i.play;
    i.state.busy = true;
    i.state.error.clear();
    ++i.state.serial;
    if (i.state.kind == 1) {
        const int replay = i.last_clip >= 0 ? i.last_clip
                           : (i.state.file && i.state.file->clips.size() == 1 ? 0 : -1);
        i.submit([impl = impl_, g, p, fileId, replay] {
            if (impl->stale(g) || !impl->cur.file || !impl->ensure_source()) return;
            impl->resolve_file_host(g, fileId, [impl = impl.get(), g, p, replay] {
                if (replay >= 0) impl->fetch_file_clip(g, p, replay);
                else impl->post_idle(g, p);
            });
        });
    } else if (i.last_sequence.set) {
        i.submit([impl = impl_, g, p, q = i.last_sequence, fileId] {
            impl->hostShown = false;  // the model is chosen again
            impl->job_play_sequence(g, p, q, fileId);
        });
    } else {
        i.submit([impl = impl_, g] {
            if (!impl->stale(g)) impl->hostShown = false;
        });
        i.state.busy = false;
    }
    if (i.env.changed) i.env.changed();
}

void AnimSession::clear_clip() {
    Impl& i = *impl_;
    if (i.state.kind == 0) return;
    ++i.play;
    i.last_clip = -1;
    i.last_sequence = {};
    i.state.clip.reset();
    i.state.clip_index = -1;
    i.state.clip_token = 0;
    i.state.clip_file = 0;
    i.state.clip_name.clear();
    i.state.duration = 0.0f;
    i.state.parts.clear();
    i.state.events.clear();
    i.state.skill.reset();
    i.state.busy = false;
    ++i.state.clip_serial;
    ++i.state.serial;
    if (i.env.changed) i.env.changed();
}

void AnimSession::load_all_clips() {
    Impl& i = *impl_;
    if (i.state.kind != 1 || !i.state.file) return;
    const uint64_t g = i.gen.load();
    ++i.play;
    i.pick = 0;
    i.last_clip = -1;
    i.state.busy = true;
    i.state.error.clear();
    i.state.status = "Loading every clip of this file";
    ++i.state.serial;
    i.submit([impl = impl_, g] {
        if (impl->stale(g) || !impl->cur.file || !impl->ensure_source()) return;
        std::shared_ptr<ModelPreview> full = impl->source->build_full(*impl->cur.bytes);
        if (impl->stale(g)) return;
        if (!full) {
            impl->post(g, [](AnimState& s) {
                s.busy = false;
                s.status.clear();
                s.error = "This file has no rig of its own to load every clip on.";
            });
            return;
        }
        ++impl->hostTurn;  // no model is looked for any more
        impl->hostPending = false;
        impl->host = full;
        impl->hostFile = 0;
        impl->hostSelf = true;
        impl->hostShown = true;
        impl->post(g, [full](AnimState& s) {
            s.host = full;
            s.host_file = 0;
            s.host_self = true;
            s.host_picked = false;
            s.host_full = true;
            s.host_searching = false;
            s.clip.reset();
            s.clip_index = -1;
            s.clip_token = 0;
            s.clip_name.clear();
            s.duration = 0.0f;
            s.events.clear();
            s.parts.clear();
            s.skill.reset();
            s.busy = false;
            s.status.clear();
            ++s.host_serial;
            ++s.clip_serial;
        });
    });
    if (i.env.changed) i.env.changed();
}

bool AnimSession::idle() const {
    Impl& i = *impl_;
    std::lock_guard<std::mutex> lock(i.m);
    return i.jobs.empty() && !i.running;
}

AnimSession::Env anim_session_env(const std::string& datPath) {
    AnimSession::Env env;
    env.open = [datPath] { return anim_dat_source(datPath); };
    env.tpl = [] { return castlemist::tpl::get_or_auto_load(); };
    return env;
}

void AnimSession::drain() {
    Impl& i = *impl_;
    const auto idle = [&i] {
        std::unique_lock<std::mutex> lock(i.m);
        i.idle_cv.wait(lock, [&i] { return i.jobs.empty() && !i.running; });
    };
    idle();
    i.wait_host_map();  // it queues one more job when it ends
    idle();
}

} // namespace castlemist::ui::shell
