/// @file
/// @brief Tests for playing an emote's variant on its model
///        (castlemist/ui/shell_emote_play.h): the clips a variant names, the body they
///        belong to, the worker, and the clock behind the marker.
///
/// The archive is a FakeSource of three kinds of model file: one with meshes, a race's
/// skeleton, and a bare skeleton other models use. Its clips are granny blobs built here,
/// decoded by the code the app decodes with. The Slint side is checked by its source.

#include "test_framework.h"

#include "granny_blob_builder.h"

#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_emote_play.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace cm = castlemist::model;
using namespace castlemist::ui::shell;

namespace {

using Names = std::vector<std::string>;

constexpr uint32_t kChair = 100;    ///< meshes and clips of its own
constexpr uint32_t kHuman = 200;    ///< a race's skeleton
constexpr uint32_t kNorn = 210;     ///< another race's
constexpr uint32_t kBare = 300;     ///< a skeleton with no mesh; 320 uses it
constexpr uint32_t kLonely = 400;   ///< a skeleton with no mesh; nothing usable has it

uint64_t tok(const char* name) { return cm::tokenizeBoneName(name); }

cm::EmoteAnimation::Timing timing(uint32_t model, uint32_t intro, uint32_t loop, uint32_t outro) {
    cm::EmoteAnimation::Timing t;
    t.modelFileId = model;
    t.intro = intro;
    t.loop = loop;
    t.outro = outro;
    return t;
}

EmoteAsk ask(const char* emote, uint32_t model, uint32_t intro, uint32_t loop = 0, uint32_t outro = 0) {
    EmoteAsk a;
    a.token = tok(emote);
    a.timing = timing(model, intro, loop, outro);
    return a;
}

/// A clip that decodes: @p seconds long, a track per name in @p bones.
cm::AnimClip make_clip(float seconds, const Names& bones) {
    granny_test::AnimSpec s;
    s.duration = seconds;
    granny_test::GroupSpec g;
    for (const std::string& b : bones) {
        granny_test::TrackSpec t;
        t.name = b;
        t.pos = granny_test::q8(castlemist::granny::F_D3K8uC8u, 1);
        g.tracks.push_back(t);
    }
    s.groups.push_back(g);
    cm::AnimClip c;
    c.rawGranny = granny_test::build(4, s);
    c.ptrSize = 4;
    return c;
}

std::shared_ptr<ModelPreview> make_body(const Names& joints, bool mesh) {
    auto m = std::make_shared<ModelPreview>();
    for (const std::string& n : joints) {
        ModelJoint j;
        j.name = n;
        m->joints.push_back(j);
    }
    if (mesh) {
        ModelMeshCPU q;
        const float xy[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        for (const auto& p : xy) {
            GVertex v{};
            v.px = p[0];
            v.py = p[1];
            v.nz = -1.0f;
            q.vertices.push_back(v);
        }
        q.indices = {0, 1, 2, 0, 2, 3};
        q.vertexCount = 4;
        m->meshes.push_back(std::move(q));
    }
    return m;
}

struct FakeSource final : EmoteSource {
    struct File {
        bool meshes = false;
        Names joints, clips;
        std::vector<uint32_t> imports;
    };
    std::map<uint32_t, File> files;
    std::map<uint32_t, std::string> races;
    Names race_joints = {"root", "hip", "arm"};
    Names tracks = {"root", "hip", "arm"};
    std::vector<uint32_t> listed;
    std::atomic<int> race_builds{0}, builds{0};
    std::atomic<bool> hold_race{false};   ///< race_body waits while it is set
    std::atomic<bool> race_fails{false};
    std::atomic<bool>* gone = nullptr;    ///< set when this is destroyed
    std::set<uint32_t> throws;            ///< model files that are malformed
    std::set<uint32_t> unreadable;        ///< animation files that do not read
    std::map<uint32_t, int> reads;
    std::map<std::string, float> lengths; ///< by clip name; 2 s for the others
    size_t body_bytes = 0;                ///< a texture this large on every body
    bool clip_fails = false;

    FakeSource() {
        files[kChair] = {true, {"root", "hip", "arm"}, {"sit04", "sit08", "sit12", "wave"}, {}};
        files[kHuman] = {false, {"root", "hip", "arm"}, {"sit04", "sit08", "wave"}, {}};
        files[kNorn] = files[kHuman];
        races[kHuman] = "HumanFemale";
        races[kNorn] = "NornMale";
        files[kBare] = {false, {"root", "hip", "arm"}, {"wave"}, {}};
        // 301 is nearer and uses the file, but its bones are others: never a body for it.
        files[301] = {true, {"root", "wheel", "axle"}, {"wave"}, {kBare}};
        // 305 has the bones and does not use the file.
        files[305] = {true, {"root", "hip", "arm"}, {"wave"}, {}};
        files[320] = {true, {"root", "hip", "arm", "tail"}, {"wave", "sit04"}, {kBare}};
        files[kLonely] = {false, {"root", "hip", "arm"}, {"wave"}, {}};
        listed = {301, 305, 320, kBare, kLonely, 999};
    }
    ~FakeSource() override {
        if (gone) *gone = true;
    }
    std::shared_ptr<const EmoteModel> model(uint32_t file) override {
        ++reads[file];
        if (throws.count(file)) throw std::runtime_error("vector::_M_default_append");
        const auto it = files.find(file);
        if (it == files.end()) return nullptr;
        auto m = std::make_shared<EmoteModel>();
        m->file = file;
        m->meshes = it->second.meshes;
        for (const std::string& c : it->second.clips) {
            m->tokens.push_back(tok(c.c_str()));
            m->banks.push_back(it->second.imports.empty() ? 0 : it->second.imports.front());
        }
        m->imports = it->second.imports;
        return m;
    }
    std::shared_ptr<ModelPreview> build(const EmoteModel& m) override {
        ++builds;
        auto b = make_body(files[m.file].joints, m.meshes);
        if (body_bytes) {
            b->textures.emplace_back();
            b->textures.back().rgba.resize(body_bytes);
        }
        return b;
    }
    std::string race_of(uint32_t file) override {
        const auto it = races.find(file);
        return it == races.end() ? std::string() : it->second;
    }
    std::shared_ptr<ModelPreview> race_body(const std::string&) override {
        ++race_builds;
        while (hold_race) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return race_fails ? nullptr : make_body(race_joints, true);
    }
    bool readable(uint32_t file) override { return unreadable.count(file) == 0; }
    bool clip(const EmoteModel& m, int index, cm::AnimClip& out, std::string&) override {
        if (clip_fails) return false;
        const auto it = lengths.find(files[m.file].clips[size_t(index)]);
        out = make_clip(it == lengths.end() ? 2.0f : it->second, tracks);
        return true;
    }
    std::vector<uint32_t> listed_models(uint32_t) override { return listed; }
};

std::string source_text(const char* relative) {
    std::ifstream in(std::filesystem::path(CM_SOURCE_DIR) / relative, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}
/// @p src from @p head to the next line that is only a closing brace.
std::string function_text(const std::string& src, const std::string& head) {
    const size_t at = src.find(head);
    if (at == std::string::npos) return {};
    const size_t end = src.find("\n}", at);
    return src.substr(at, end == std::string::npos ? std::string::npos : end - at);
}

/// The session with the UI thread's queue run by hand.
struct Harness {
    std::mutex m;
    std::vector<std::function<void()>> posted;
    std::shared_ptr<FakeSource> source = std::make_shared<FakeSource>();
    int opened = 0;
    std::unique_ptr<EmotePlaySession> session;

    Harness() {
        EmotePlaySession::Env env;
        env.open = [this]() -> std::shared_ptr<EmoteSource> {
            ++opened;
            return source;
        };
        env.post = [this](std::function<void()> f) {
            std::lock_guard<std::mutex> lock(m);
            posted.push_back(std::move(f));
        };
        session = std::make_unique<EmotePlaySession>(std::move(env));
    }
    ~Harness() {
        source->hold_race = false;
        session.reset();
        emote_wait_workers(10000);  // its threads outlive it, and use this
    }
    void pump() {
        std::vector<std::function<void()>> run;
        {
            std::lock_guard<std::mutex> lock(m);
            run.swap(posted);
        }
        for (auto& f : run) f();
    }
    void settle() {
        session->drain();
        pump();
    }
    template <class F>
    bool wait(F cond) {
        for (int i = 0; i < 5000; ++i) {
            pump();
            if (cond()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return false;
    }
};

bool close_to(float a, float b) { return std::abs(a - b) < 1e-3f; }

} // namespace

// ------------------------------------------------------------------- clips --

CM_TEST(shell_emote_play, a_variants_timed_parts_are_its_clips_in_order) {
    const std::vector<uint64_t> clips = {tok("sit12"), tok("sit04"), tok("sit08")};
    const std::vector<EmotePart> p = emote_parts(tok("sit"), timing(1, 1000, 2000, 1000), clips);
    CHECK_EQ(p.size(), size_t(3));
    if (p.size() != 3) return;
    CHECK_EQ(p[0].clip, 1);
    CHECK_EQ(p[1].clip, 2);
    CHECK_EQ(p[2].clip, 0);
    CHECK(close_to(p[0].start, 0) && close_to(p[0].span, 0.25f));
    CHECK(close_to(p[1].start, 0.25f) && close_to(p[1].span, 0.5f));
    CHECK(close_to(p[2].start, 0.75f) && close_to(p[2].span, 0.25f));
}

CM_TEST(shell_emote_play, a_part_without_a_clip_is_named) {
    std::vector<std::string> missing;
    const std::vector<EmotePart> p = emote_parts(tok("sit"), timing(1, 1000, 1000, 1000), {tok("sit04"), tok("sit08")}, &missing);
    CHECK_EQ(p.size(), size_t(2));
    CHECK_EQ(missing.size(), size_t(1));
    if (!missing.empty()) CHECK_EQ(missing[0], std::string("outro"));
}

CM_TEST(shell_emote_play, a_plain_clip_runs_along_the_whole_bar) {
    const std::vector<EmotePart> p = emote_parts(tok("wave"), timing(1, 0, 3000, 0), {tok("sit04"), tok("wave")});
    CHECK_EQ(p.size(), size_t(1));
    if (p.empty()) return;
    CHECK_EQ(p[0].clip, 1);
    CHECK_EQ(p[0].kind, int(EmotePart::Loop));   // only a loop is timed
    CHECK_EQ(emote_parts(tok("wave"), timing(1, 3000, 0, 0), {tok("wave")}).at(0).kind, int(EmotePart::Whole));
    CHECK(close_to(p[0].start, 0) && close_to(p[0].span, 1));
    CHECK(emote_parts(tok("wave"), timing(1, 0, 3000, 0), {tok("sit04")}).empty());
}

CM_TEST(shell_emote_play, a_token_with_a_part_number_and_one_time_is_that_clip) {
    // The archive's "ugesit12": timed as an intro, with the length of ugesit12.
    const std::vector<uint64_t> clips = {tok("sit04"), tok("sit08"), tok("sit12")};
    const std::vector<EmotePart> one = emote_parts(tok("sit12"), timing(1, 3666, 0, 0), clips);
    CHECK_EQ(one.size(), size_t(1));
    if (!one.empty()) CHECK_EQ(one[0].clip, 2);
    // With three times it names the emote: all three parts.
    CHECK_EQ(emote_parts(tok("sit08"), timing(1, 100, 100, 100), clips).size(), size_t(3));
}

// ------------------------------------------------------------------ bodies --

CM_TEST(shell_emote_play, a_race_skeleton_gives_the_players_body) {
    castlemist::composite::Composite comp;
    const auto race = [&](const char* name, uint32_t skeleton, bool skin, bool face) {
        castlemist::composite::CompositeRace r;
        r.name = name;
        r.skeleton_file = skeleton;
        if (skin) r.skin_styles.push_back({1, 2, 3, 4});
        if (face) r.faces.push_back(5);
        comp.races.push_back(r);
    };
    race("CreatureHF", 200, true, false);
    race("HumanFemale", 200, true, true);
    race("HumanMaleC", 210, true, false);
    race("Ghost", 220, false, false);
    const auto name = [&](uint32_t f) {
        const auto* r = emote_body_race(comp, f);
        return r ? r->name : std::string("(none)");
    };
    CHECK_EQ(name(200), std::string("HumanFemale"));
    CHECK_EQ(name(210), std::string("HumanMaleC"));
    CHECK_EQ(name(220), std::string("(none)"));   // no bare body to show
    CHECK_EQ(name(0), std::string("(none)"));
    CHECK_EQ(emote_race_label("HumanFemale"), std::string("Human female"));
    CHECK_EQ(emote_race_label("CharrMale"), std::string("Charr male"));
    CHECK_EQ(emote_race_label("HumanMaleC"), std::string("HumanMaleC"));
}

CM_TEST(shell_emote_play, a_model_is_measured_by_how_much_of_the_skeleton_it_has) {
    Names skeleton;
    for (int i = 0; i < 100; ++i) skeleton.push_back("b" + std::to_string(i));
    const Names prop = {"b0", "b1", "b2"};   // every one of its bones is the skeleton's
    CHECK(close_to(emote_rig_coverage(skeleton, prop), 0.03f));
    CHECK(close_to(emote_rig_coverage(prop, skeleton), 1.0f));   // one way
    Names larger = skeleton;
    for (int i = 0; i < 300; ++i) larger.push_back("extra" + std::to_string(i));
    CHECK(close_to(emote_rig_coverage(skeleton, larger), 1.0f));
    larger.erase(larger.begin(), larger.begin() + 4);
    CHECK(emote_rig_coverage(skeleton, larger) >= kEmoteRigCoverage);
    larger.erase(larger.begin(), larger.begin() + 4);
    CHECK(emote_rig_coverage(skeleton, larger) < kEmoteRigCoverage);
    CHECK_EQ(emote_rig_coverage(skeleton, {}), 0.0f);
    CHECK_EQ(emote_rig_coverage({}, skeleton), 0.0f);
}

// ---------------------------------------------------------------- resolver --

CM_TEST(shell_emote_play, a_model_with_meshes_is_its_own_body) {
    auto src = std::make_shared<FakeSource>();
    EmoteResolver r(src);
    const EmotePlay p = r.resolve(ask("sit", kChair, 1000, 1000, 1000));
    CHECK_EQ(p.message, std::string());
    CHECK(p.why == EmoteWhy::Ok);
    CHECK_EQ(p.body_file, kChair);
    CHECK_EQ(p.label, std::string("Model 100"));
    CHECK_EQ(p.parts.size(), size_t(3));
    CHECK_EQ(p.clip_names, std::string("sit04 + sit08 + sit12"));
    CHECK(p.clips && p.clips->animClips.size() == 3);
    CHECK(close_to(p.seconds(), 6.0f));
    CHECK(p.note.find("The bar says 3.00 s, but this plays for 6.00 s.") != std::string::npos);
    for (size_t i = 0; i < p.parts.size(); ++i) CHECK_EQ(p.parts[i].clip, int(i));   // into the carrier now
    r.resolve(ask("wave", kChair, 2000));
    CHECK_EQ(src->builds.load(), 1);   // the body stays at hand
}

CM_TEST(shell_emote_play, a_race_variant_plays_on_that_race_and_gender) {
    auto src = std::make_shared<FakeSource>();
    std::string built;
    EmoteResolver r(src, [&](const std::string& race, const EmoteResolver::Cancelled&) {
        built = race;
        return src->race_body(race);
    });
    const EmotePlay p = r.resolve(ask("wave", kHuman, 2000));
    CHECK(p.why == EmoteWhy::Ok);
    CHECK_EQ(built, std::string("HumanFemale"));
    CHECK_EQ(p.label, std::string("Human female"));
    CHECK_EQ(p.note, std::string());
    CHECK_EQ(r.resolve(ask("wave", kNorn, 2000)).label, std::string("Norn male"));
    r.resolve(ask("sit", kHuman, 2000));
    CHECK_EQ(src->race_builds.load(), 2);
}

CM_TEST(shell_emote_play, a_bare_skeleton_plays_on_a_model_that_uses_it) {
    auto src = std::make_shared<FakeSource>();
    EmoteResolver r(src);
    const EmotePlay p = r.resolve(ask("wave", kBare, 2000));
    CHECK(p.why == EmoteWhy::Ok);
    CHECK_EQ(p.body_file, 320u);   // not 301 (other bones), not 305 (does not use it)
    CHECK(p.note.find("only a skeleton") != std::string::npos);
    // The skeleton lacks the clip; the model that uses it has it.
    const EmotePlay q = r.resolve(ask("sit", kBare, 2000));
    CHECK(q.why == EmoteWhy::Ok);
    CHECK_EQ(q.clip_names, std::string("sit04"));
}

CM_TEST(shell_emote_play, the_model_with_most_of_the_skeleton_is_its_body) {
    auto src = std::make_shared<FakeSource>();
    Names bones;
    for (int i = 0; i < 100; ++i) bones.push_back("b" + std::to_string(i));
    Names most(bones.begin(), bones.begin() + 97), all = bones;
    all.push_back("tail");
    src->files[500] = {false, bones, {"wave"}, {}};
    src->files[501] = {true, {"b0", "b1", "b2"}, {"wave"}, {500}};   // a prop with three of its bones
    src->files[502] = {true, most, {"wave"}, {500}};
    src->files[510] = {true, all, {"wave"}, {500}};
    src->files[511] = {true, all, {"wave"}, {500}};
    src->listed = {501, 502, 510, 511};
    src->tracks = {"b0", "b1", "b2", "helper0", "helper1", "helper2", "helper3"};   // more than the skeleton has
    EmoteResolver r(src);
    CHECK_EQ(r.resolve(ask("wave", 500, 2000)).body_file, 510u);   // the best, then the nearest
    src->listed = {501, 502};
    EmoteResolver second(src);
    CHECK_EQ(second.resolve(ask("wave", 500, 2000)).body_file, 502u);
    src->tracks = {"b0", "b98", "b99"};   // 502 lacks two of the bones the clip moves
    CHECK(second.resolve(ask("wave", 500, 2000)).why == EmoteWhy::WrongRig);
    src->listed = {501};
    EmoteResolver third(src);
    CHECK(third.resolve(ask("wave", 500, 2000)).why == EmoteWhy::NoBody);
}

CM_TEST(shell_emote_play, a_malformed_model_does_not_spoil_the_search) {
    auto src = std::make_shared<FakeSource>();
    src->throws = {301, 305};   // both are nearer than 320
    EmoteResolver r(src);
    CHECK_EQ(r.resolve(ask("wave", kBare, 2000)).body_file, 320u);
    CHECK_EQ(r.resolve(ask("wave", kBare, 2000)).body_file, 320u);
    CHECK_EQ(src->reads[301], 1);   // remembered, not tried again
    src->throws.insert(kChair);
    const EmotePlay own = r.resolve(ask("wave", kChair, 2000));
    CHECK(own.why == EmoteWhy::NoFile);
    CHECK_EQ(own.message, std::string("Model file 100 could not be read, so there is no body to play this on."));
}

CM_TEST(shell_emote_play, a_skeleton_that_does_not_build_is_named) {
    auto src = std::make_shared<FakeSource>();
    src->files[kBare].joints.clear();
    EmoteResolver r(src);
    const EmotePlay p = r.resolve(ask("wave", kBare, 2000));
    CHECK(p.why == EmoteWhy::BodyFailed);
    CHECK_EQ(p.message, std::string("Skeleton file 300 could not be read, so there is no body to play this on."));
}

CM_TEST(shell_emote_play, the_model_list_is_read_again_once_the_graph_is_known) {
    auto src = std::make_shared<FakeSource>();
    const std::vector<uint32_t> full = src->listed;
    src->listed = {301};
    EmoteResolver r(src);
    EmoteAsk a = ask("wave", kBare, 2000);
    CHECK(r.resolve(a).why == EmoteWhy::NoBody);
    src->listed = full;
    a.graph_base = 77;   // the index came
    CHECK_EQ(r.resolve(a).body_file, 320u);
}

CM_TEST(shell_emote_play, an_unread_animation_file_is_not_called_a_missing_clip) {
    auto src = std::make_shared<FakeSource>();
    src->files[kChair].imports = {900, 901};
    src->unreadable = {901};
    EmoteResolver r(src);
    const EmotePlay p = r.resolve(ask("dance", kChair, 2000));
    CHECK(p.why == EmoteWhy::BankFailed);
    CHECK_EQ(p.message, std::string("Animation file 901 could not be read, so there is nothing to play."));
    // The clip is listed and its file does not read.
    src->unreadable = {900};
    src->clip_fails = true;
    EmoteResolver again(src);
    CHECK(again.resolve(ask("wave", kChair, 2000)).why == EmoteWhy::BankFailed);
    src->unreadable.clear();
    const EmotePlay bad = again.resolve(ask("wave", kChair, 2000));
    CHECK(bad.why == EmoteWhy::ClipFailed);
    CHECK_EQ(bad.message, std::string("The clip wave could not be read, so there is nothing to play."));
}

CM_TEST(shell_emote_play, bodies_are_kept_up_to_a_size) {
    auto src = std::make_shared<FakeSource>();
    src->body_bytes = 1000;
    for (uint32_t f : {101u, 102u, 103u}) src->files[f] = src->files[kChair];
    EmoteResolver r(src, {}, 3500);
    const auto play = [&](uint32_t f) {
        const int before = src->builds;
        CHECK(r.resolve(ask("wave", f, 2000)).why == EmoteWhy::Ok);
        return src->builds - before;
    };
    const size_t one = emote_body_bytes(*r.resolve(ask("wave", 101, 2000)).body);
    CHECK(one > 1000 && one < 1750);   // the texture and a little mesh: two fit
    play(102);
    CHECK_EQ(play(101), 0);
    play(103);                         // 102 goes: used longest ago
    CHECK_EQ(play(101), 0);
    CHECK_EQ(play(102), 1);
    src->body_bytes = 10000;           // larger than all of it: kept while it is the newest
    CHECK_EQ(play(kChair), 1);
    CHECK_EQ(play(kChair), 0);
}

CM_TEST(shell_emote_play, a_loop_repeats_to_fill_its_time) {
    auto src = std::make_shared<FakeSource>();
    EmoteResolver r(src);
    // The archive's "clap": a loop of 5,866 ms over a clip of 2 s.
    const EmotePlay clap = r.resolve(ask("wave", kChair, 0, 5866, 0));
    CHECK(clap.why == EmoteWhy::Ok);
    CHECK(close_to(clap.seconds(), 5.866f));
    CHECK_EQ(clap.note, std::string("The 2.00 s loop repeats to fill its time."));
    // Intro and outro once each; the loop in between fills its own time.
    const EmotePlay sit = r.resolve(ask("sit", kChair, 5000, 5000, 5000));
    CHECK(sit.parts.size() == 3);
    if (sit.parts.size() != 3) return;
    CHECK(close_to(sit.parts[0].play, 2) && close_to(sit.parts[1].play, 5) && close_to(sit.parts[2].play, 2));
    CHECK(sit.note.find("The bar says 15.00 s, but this plays for 9.00 s.") != std::string::npos);
    // A time a hair past whole rounds is those rounds: no stutter at the end.
    CHECK(close_to(r.resolve(ask("wave", kChair, 0, 4030, 0)).seconds(), 4.0f));
    // Never cut short of one round.
    CHECK(close_to(r.resolve(ask("wave", kChair, 0, 33, 0)).seconds(), 2.0f));
}

CM_TEST(shell_emote_play, it_says_why_nothing_plays) {
    auto src = std::make_shared<FakeSource>();
    EmoteResolver r(src);
    const EmotePlay file = r.resolve(ask("wave", 12345, 2000));
    CHECK(file.why == EmoteWhy::NoFile);
    CHECK_EQ(file.message, std::string("Model file 12345 could not be read, so there is no body to play this on."));
    const EmotePlay clip = r.resolve(ask("dance", kChair, 2000));
    CHECK(clip.why == EmoteWhy::NoClip);
    CHECK_EQ(clip.message, std::string("Model file 100 has no clip for this emote, so there is nothing to play."));
    CHECK(r.resolve(ask("dance", kHuman, 2000)).why == EmoteWhy::NoClip);
    CHECK_EQ(src->race_builds.load(), 0);   // no body is composed for it
    CHECK(r.resolve(ask("dance", kBare, 2000)).why == EmoteWhy::NoClip);
    const EmotePlay body = r.resolve(ask("wave", kLonely, 2000));
    CHECK(body.why == EmoteWhy::NoBody);
    CHECK(body.message.find("no model that uses it was found") != std::string::npos);
    src->race_fails = true;
    CHECK(r.resolve(ask("wave", kHuman, 2000)).why == EmoteWhy::BodyFailed);
}

CM_TEST(shell_emote_play, a_clip_never_plays_on_other_bones) {
    auto src = std::make_shared<FakeSource>();
    src->tracks = {"wheel", "axle", "door", "root"};
    EmoteResolver r(src);
    const EmotePlay p = r.resolve(ask("wave", kChair, 2000));
    CHECK(p.why == EmoteWhy::WrongRig);
    CHECK(!p.body && !p.clips && p.parts.empty());
    CHECK(p.message.find("moves other bones") != std::string::npos);
}

CM_TEST(shell_emote_play, looking_alone_loads_nothing) {
    auto src = std::make_shared<FakeSource>();
    EmoteResolver r(src);
    CHECK(r.resolve(ask("wave", kHuman, 2000), {}, {}, false).why == EmoteWhy::Ok);
    CHECK(r.resolve(ask("wave", kChair, 2000), {}, {}, false).why == EmoteWhy::Ok);
    CHECK_EQ(src->race_builds.load() + src->builds.load(), 0);
}

// ----------------------------------------------------------------- session --

CM_TEST(shell_emote_play, a_click_loads_off_the_ui_thread) {
    Harness h;
    h.session->play(ask("wave", kChair, 2000));
    CHECK(h.session->state().busy);
    CHECK(!h.session->state().play);
    h.settle();
    CHECK(!h.session->state().busy);
    CHECK(h.session->state().play && h.session->state().play->body_file == kChair);
}

CM_TEST(shell_emote_play, the_newest_click_wins_and_does_not_wait_for_a_slow_body) {
    Harness h;
    h.source->hold_race = true;
    h.session->play(ask("wave", kHuman, 2000));
    CHECK(h.wait([&] { return h.source->race_builds == 1; }));
    h.session->play(ask("wave", kNorn, 2000));
    h.session->play(ask("wave", kChair, 2000));
    // The race's body is still being built: the click after it is served all the same.
    CHECK(h.wait([&] { return !h.session->state().busy; }));
    CHECK(h.source->hold_race);
    CHECK(h.session->state().play && h.session->state().play->body_file == kChair);
    h.source->hold_race = false;
    h.settle();
    CHECK(h.session->state().play && h.session->state().play->body_file == kChair);   // the late body changes nothing
    h.session->play(ask("wave", kHuman, 2000));
    h.settle();
    CHECK(h.session->state().play && h.session->state().play->label == "Human female");
    CHECK_EQ(h.source->race_builds.load(), 1);   // and it was not built in vain
}

CM_TEST(shell_emote_play, closing_does_not_wait_for_a_body_being_built) {
    auto src = std::make_shared<FakeSource>();
    std::atomic<bool> gone{false}, called{false};
    src->gone = &gone;
    src->hold_race = true;
    EmotePlaySession::Env env;
    env.open = [src] { return src; };
    env.post = [&](std::function<void()>) { called = true; };
    auto session = std::make_unique<EmotePlaySession>(std::move(env));
    session->play(ask("wave", kHuman, 2000));
    for (int i = 0; i < 5000 && src->race_builds == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK_EQ(src->race_builds.load(), 1);
    const auto t0 = std::chrono::steady_clock::now();
    session.reset();
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(500));
    called = false;
    CHECK(!emote_wait_workers(20));    // shutdown_tail is told: no static teardown now
    src->hold_race = false;
    src.reset();
    CHECK(emote_wait_workers(10000));
    CHECK(gone);                       // the last thread let go of the archive
    CHECK(!called);                    // and nothing reached the UI thread after the close
}

CM_TEST(shell_emote_play, stopping_drops_a_late_result) {
    Harness h;
    h.session->play(ask("wave", kChair, 2000));
    h.session->drain();     // done, not yet delivered
    h.session->stop();
    h.pump();
    CHECK(!h.session->state().busy && !h.session->state().play);
}

CM_TEST(shell_emote_play, leaving_the_page_frees_the_archive_and_the_bodies) {
    Harness h;
    std::atomic<bool> gone{false};
    h.source->gone = &gone;
    h.session->play(ask("wave", kChair, 2000));
    h.settle();
    const std::weak_ptr<const ModelPreview> body = h.session->state().play->body;
    h.source.reset();
    CHECK(!gone && !body.expired());
    h.session->release();
    h.settle();
    CHECK(gone);
    CHECK(body.expired());
    h.source = std::make_shared<FakeSource>();
    h.session->play(ask("wave", kChair, 2000));
    h.settle();
    CHECK_EQ(h.opened, 2);
    CHECK(h.session->state().play && h.session->state().play->why == EmoteWhy::Ok);
}

// ------------------------------------------------------------------- clock --

CM_TEST(shell_emote_play, the_clock_runs_the_parts_and_the_marker) {
    std::vector<EmotePart> p(2);
    p[0].start = 0;
    p[0].span = 0.25f;
    p[0].seconds = p[0].play = 1;
    p[1].start = 0.25f;
    p[1].span = 0.75f;
    p[1].seconds = p[1].play = 2;
    EmoteClock c{0, 0, true};
    c = emote_advance(p, c, 0.5f, true);
    CHECK(c.part == 0 && close_to(emote_bar_pos(p, c), 0.125f));
    c = emote_advance(p, c, 1.5f, true);
    CHECK(c.part == 1 && close_to(c.time, 1.0f));
    CHECK(close_to(emote_bar_pos(p, c), 0.625f));
    CHECK(close_to(emote_elapsed(p, c), 2.0f));
    const EmoteClock around = emote_advance(p, c, 1.5f, true);
    CHECK(around.playing && around.part == 0 && close_to(around.time, 0.5f));
    const EmoteClock end = emote_advance(p, c, 1.5f, false);
    CHECK(!end.playing && end.part == 1 && close_to(end.time, 2.0f));
    CHECK(close_to(emote_bar_pos(p, end), 1.0f));
    c.playing = false;
    CHECK(close_to(emote_advance(p, c, 0.5f, true).time, c.time));   // paused
    CHECK(!emote_advance({}, {0, 0, true}, 1, true).playing);
    p[0].play = p[1].play = 0;
    CHECK(!emote_advance(p, {0, 0, true}, 1, true).playing);     // a still pose does not spin
}

CM_TEST(shell_emote_play, a_loops_clip_starts_over_under_the_moving_marker) {
    std::vector<EmotePart> p(1);
    p[0].kind = EmotePart::Loop;
    p[0].seconds = 2;
    p[0].play = 5;
    const EmoteClock c = emote_advance(p, {0, 0, true}, 4.5f, false);
    CHECK(c.playing && close_to(c.time, 4.5f));
    CHECK(close_to(emote_clip_time(p[0], c.time), 0.5f));
    CHECK(close_to(emote_bar_pos(p, c), 0.9f));
    p[0].play = 4;
    CHECK(close_to(emote_clip_time(p[0], 4.0f), 2.0f));   // stopped on the last frame, not the first
    p[0].kind = EmotePart::Intro;
    CHECK(close_to(emote_clip_time(p[0], 3.0f), 2.0f));   // only a loop starts over
}

CM_TEST(shell_emote_play, the_first_clip_starts_at_the_start_offset) {
    auto src = std::make_shared<FakeSource>();
    EmoteResolver r(src);
    EmoteAsk a = ask("wave", kChair, 2000);
    a.timing.startOffset = 500;
    const EmotePlay p = r.resolve(a);
    CHECK_EQ(p.parts.size(), size_t(1));
    if (p.parts.empty()) return;
    CHECK(close_to(p.seconds(), 1.5f));   // a clip of 2 s
    CHECK(close_to(emote_clip_time(p.parts[0], 0), 0.5f));
    CHECK(close_to(emote_clip_time(p.parts[0], 1.0f), 1.5f));
    CHECK(close_to(emote_clip_time(p.parts[0], 9.0f), 2.0f));
    // Only the first clip; an offset past the clip's end is not used.
    a = ask("sit", kChair, 1000, 1000, 1000);
    a.timing.startOffset = 500;
    const EmotePlay sit = r.resolve(a);
    CHECK_EQ(sit.parts.size(), size_t(3));
    if (sit.parts.size() == 3) CHECK(sit.parts[0].from == 0.5f && sit.parts[1].from == 0 && sit.parts[2].from == 0);
    a = ask("wave", kChair, 2000);
    a.timing.startOffset = 2000;
    CHECK(close_to(r.resolve(a).seconds(), 2.0f));
}

CM_TEST(shell_emote_play, broken_times_do_not_stick) {
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    std::vector<EmotePart> p(1);
    p[0].seconds = p[0].play = 2;
    CHECK(close_to(emote_advance(p, {0, 0.5f, true}, nan, true).time, 0.5f));
    CHECK(close_to(emote_advance(p, {0, 0.5f, true}, inf, true).time, 0.5f));
    CHECK(close_to(emote_advance(p, {0, nan, true}, 0.25f, true).time, 0.25f));
    CHECK_EQ(emote_bar_pos(p, {0, nan, true}), 0.0f);
    CHECK_EQ(emote_clip_time(p[0], nan), 0.0f);
    p[0].seconds = p[0].play = nan;
    CHECK(!emote_advance(p, {0, 0, true}, 1, true).playing);
    CHECK_EQ(emote_clip_time(p[0], 1), 0.0f);
    auto src = std::make_shared<FakeSource>();
    src->lengths["wave"] = nan;
    EmoteResolver r(src);
    CHECK(r.resolve(ask("wave", kChair, 2000)).why == EmoteWhy::ClipFailed);
}

// -------------------------------------------------------------------- view --

CM_TEST(shell_emote_play, the_3d_view_hides_and_leaves_with_its_page) {
    EmoteViewFacts f;
    f.has_entry = f.emote_page = f.selected = f.has_body = true;
    CHECK(emote_view_shown(f) && !emote_view_left(f));
    f.selected = false;     // the filter hides the emote: the page asks for a pick
    CHECK(!emote_view_shown(f));
    f.selected = true;
    f.overlay = true;
    CHECK(!emote_view_shown(f) && !emote_view_left(f));   // hidden, and there again after
    f.overlay = false;
    f.minimized = true;
    CHECK(!emote_view_shown(f) && !emote_view_left(f));
    f.minimized = false;
    f.has_body = false;
    CHECK(!emote_view_shown(f) && !emote_view_left(f));
    f.has_body = true;
    f.emote_page = false;   // another tab or viewer
    CHECK(!emote_view_shown(f) && emote_view_left(f));
    f.emote_page = true;
    f.has_entry = false;
    CHECK(!emote_view_shown(f) && emote_view_left(f));
}

CM_TEST(shell_emote_play, the_shell_places_and_closes_the_view) {
    // The view's window is placed with the main view's, before the returns that hide it.
    const std::string sync = function_text(source_text("src/shell/shell_app.cpp"), "void App::sync_host()");
    const size_t place = sync.find("anim_docs->place_view()");
    CHECK(place != std::string::npos);
    CHECK(place < sync.find("get_host_shown"));
    const std::string docs = source_text("src/shell/shell_anim_docs.cpp");
    CHECK(function_text(docs, "void AnimDocsViewer::entry_opened()").find("emote_player_->leave()") != std::string::npos);
    CHECK(function_text(docs, "void AnimDocsViewer::show_item(").find("emote_player_->stop()") != std::string::npos);
    CHECK(function_text(docs, "void AnimDocsViewer::shutdown()").find("emote_player_.reset()") != std::string::npos);
    // Nothing selected any more (the filter): the player stops, after the row is known.
    const std::string filter = function_text(docs, "void AnimDocsViewer::set_filter(");
    const size_t stop = filter.find("if (row < 0 && emote_player_) emote_player_->stop();");
    CHECK(stop != std::string::npos && stop > filter.find("v.set_current(row);"));
    // The exit waits for the workers rather than tearing down under them.
    CHECK(function_text(source_text("src/ui/application.cpp"), "int shutdown_tail(").find("shell::emote_wait_workers(") !=
          std::string::npos);
    CHECK(source_text("src/shell/ui/anim_docs.slint").find("AnimDocsView.emote-play(i)") != std::string::npos);
}

CM_TEST(shell_emote_play, the_surface_holds_a_pose_on_clips_given_later) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"cm_test_emote_play";
    RegisterClassW(&wc);
    const HWND parent = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP | WS_CLIPCHILDREN, 0, 0, 480, 360, nullptr, nullptr,
                                        wc.hInstance, nullptr);
    CHECK(parent != nullptr);
    std::unique_ptr<castlemist::ui::ModelSurface> s = castlemist::ui::ModelSurface::create(parent);
    if (!s) {
        DestroyWindow(parent);
        SKIP_NO_DEVICE("no D3D11 device for the preview surface");
    }
    EmoteResolver r(std::make_shared<FakeSource>());
    const EmotePlay p = r.resolve(ask("sit", kChair, 1000, 1000, 1000));
    CHECK(p.why == EmoteWhy::Ok);
    if (p.why == EmoteWhy::Ok) {
        s->set_model(p.body);
        CHECK_EQ(s->clip_count(), 0);
        s->set_clips(*p.clips);
        CHECK_EQ(s->clip_count(), 3);
        CHECK_EQ(s->clip(), -1);
        s->pose_clip(1, 0.5f);
        CHECK_EQ(s->clip(), 1);
        CHECK(!s->playing());      // the caller's clock moves it
        s->pose_clip(1, std::numeric_limits<float>::quiet_NaN());
        CHECK_EQ(s->clip(), 1);
        s->pose_clip(7, 0.0f);
        CHECK_EQ(s->clip(), -1);   // not there: at rest
        s->set_model(nullptr);
        s->pose_clip(0, 0.0f);     // nothing on show: nothing to pose
        CHECK(!s->has_model());
    }
    s.reset();
    DestroyWindow(parent);
}
