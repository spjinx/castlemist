/// @file
/// @brief The model collision viewer below the Slint surface
///        (castlemist/ui/shell_model_collision.h): the session's picks, the model
///        load and its late results, on the hand-built gate of
///        model_collision_fixture.h, plus the viewer registry's pick.

#include "test_framework.h"

#include "model_collision_fixture.h"

#include "castlemist/ui/shell_model_collision.h"
#include "castlemist/ui/shell_viewers.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace cm = castlemist::ui::shell;
namespace ex = castlemist::extract;
namespace cf = collision_fixture;

std::shared_ptr<const ex::CollisionDoc> doc(const cf::File& f = cf::gate()) {
    auto d = std::make_shared<ex::CollisionDoc>();
    CHECK(castlemist::format::read_model_collision(cf::Writer(8).write(f), d->data) ==
          castlemist::format::ModelCollisionRead::Ok);
    return d;
}

std::shared_ptr<ModelPreview> triangle_model() {
    auto m = std::make_shared<ModelPreview>();
    ModelMeshCPU mesh;
    mesh.vertices.resize(3);
    mesh.vertices[1].px = 10;
    mesh.vertices[2].py = 10;
    mesh.indices = {0, 1, 2};
    m->meshes.push_back(std::move(mesh));
    return m;
}

/// A session with everything it reaches outside replaced: posts are queued here and run
/// when the test says so, and what it would draw is kept.
struct Rig {
    std::mutex m;
    std::deque<std::function<void()>> posted;
    std::vector<std::vector<std::string>> shown;   // the mesh names of each draw
    std::vector<bool> wire;
    std::vector<uint32_t> loads;                   // the fileIds asked for (worker)
    std::function<std::shared_ptr<ModelPreview>(uint32_t)> on_load = [](uint32_t) { return triangle_model(); };
    int changes = 0;
    std::unique_ptr<cm::ModelCollisionSession> s;

    Rig() {
        cm::ModelCollisionSession::Env env;
        env.post = [this](std::function<void()> f) {
            std::lock_guard<std::mutex> lk(m);
            posted.push_back(std::move(f));
        };
        env.changed = [this] { ++changes; };
        env.show = [this](std::shared_ptr<ModelPreview> model, bool wireframe) {
            std::vector<std::string> names;
            for (const ModelMeshCPU& x : model->meshes) names.push_back(x.meshName);
            shown.push_back(std::move(names));
            wire.push_back(wireframe);
        };
        env.load = [this](uint32_t id) {
            {
                std::lock_guard<std::mutex> lk(m);
                loads.push_back(id);
            }
            return on_load(id);
        };
        s = std::make_unique<cm::ModelCollisionSession>(std::move(env));
    }

    /// Lets the worker finish, then runs what it posted.
    void settle() {
        s->drain();
        std::deque<std::function<void()>> run;
        {
            std::lock_guard<std::mutex> lk(m);
            run.swap(posted);
        }
        for (auto& f : run) f();
    }

    void open(uint32_t model = 77, bool links_known = true) {
        std::optional<castlemist::db::CollisionModelLink> link;
        if (model) link = castlemist::db::CollisionModelLink{model, "Prop\\Gate\\Charrgiantgeargate.amdl2"};
        s->open(doc(), link, links_known, {});
    }
    const cm::ModelCollisionState& st() const { return s->state(); }
};

const std::vector<std::string> kAll = {"part 0", "part 1", "blocker 0"};

} // namespace

CM_TEST(shell_model_collision, opening_lists_the_states_and_the_facts) {
    Rig r;
    CHECK(!r.st().open);
    r.open();
    const cm::ModelCollisionState& s = r.st();
    CHECK(s.open);
    CHECK(s.states == std::vector<std::string>({"All parts", "open (464399): 1 part", "close (5881219): 2 parts, 1 blocker",
                                                "State 2 (31): 1 part"}));
    CHECK_EQ(s.state_row, 0);
    CHECK(s.has_blockers && s.blockers && !s.wireframe);
    CHECK_EQ(s.summary, std::string("2 parts \xC2\xB7 24 triangles \xC2\xB7 1 blocker \xC2\xB7 3 states"));
    CHECK(!s.facts.empty());
    CHECK(s.empty_note.empty());
    CHECK_EQ(s.model_file_id, 77u);
    CHECK(!s.model_on && !s.model_loading && !s.model_shown);
    CHECK_EQ(s.model_note, std::string("Model 77 \xC2\xB7 Charrgiantgeargate.amdl2"));
    CHECK_EQ(r.changes, 1);
    // The entry's own picture is already on show (the extractor made it): nothing is redrawn.
    CHECK(r.shown.empty());
    CHECK(r.loads.empty());   // the model is not read until it is asked for
}

CM_TEST(shell_model_collision, picks_redraw_what_the_file_holds_for_them) {
    Rig r;
    r.open();
    r.s->set_state(1);
    CHECK(r.shown.back() == std::vector<std::string>({"part 0"}));
    CHECK_EQ(r.st().state_row, 1);
    r.s->set_state(2);
    CHECK(r.shown.back() == kAll);
    r.s->set_blockers(false);
    CHECK(r.shown.back() == std::vector<std::string>({"part 0", "part 1"}));
    r.s->set_wireframe(true);
    CHECK(r.wire.back());
    CHECK_EQ(r.shown.size(), size_t{4});
    const uint64_t serial = r.st().serial;
    // The same pick again, and rows the list does not have, do nothing.
    r.s->set_state(2);
    r.s->set_state(-1);
    r.s->set_state(4);
    r.s->set_blockers(false);
    r.s->set_wireframe(true);
    CHECK_EQ(r.shown.size(), size_t{4});
    CHECK_EQ(r.st().serial, serial);
    r.s->set_state(0);
    r.s->set_blockers(true);
    r.s->set_wireframe(false);
    CHECK(r.shown.back() == kAll);
    CHECK(!r.wire.back());
}

CM_TEST(shell_model_collision, the_model_switch_loads_once_and_draws_when_it_lands) {
    Rig r;
    r.open();
    r.s->set_model_on(true);
    CHECK(r.st().model_on && r.st().model_loading && !r.st().model_shown);
    CHECK_EQ(r.st().model_note, std::string("Loading model 77..."));
    CHECK(r.shown.empty());   // nothing to draw yet
    r.settle();
    CHECK(r.loads == std::vector<uint32_t>({77}));
    CHECK(!r.st().model_loading && r.st().model_shown);
    CHECK_EQ(r.st().model_note, std::string("Model 77 \xC2\xB7 Charrgiantgeargate.amdl2"));
    CHECK(r.shown.back() == std::vector<std::string>({"part 0", "part 1", "blocker 0", "model"}));

    // Off and on again: no second read.
    r.s->set_model_on(false);
    CHECK(r.shown.back() == kAll);
    r.s->set_model_on(true);
    CHECK(r.shown.back().back() == "model");
    r.settle();
    CHECK_EQ(r.loads.size(), size_t{1});
    // A state change keeps the model in the picture.
    r.s->set_state(1);
    CHECK(r.shown.back() == std::vector<std::string>({"part 0", "model"}));
}

CM_TEST(shell_model_collision, switched_off_before_it_lands_the_model_is_kept_but_not_drawn) {
    Rig r;
    r.open();
    r.s->set_model_on(true);
    r.s->set_model_on(false);
    r.settle();
    CHECK(!r.st().model_on && !r.st().model_shown && !r.st().model_loading);
    CHECK(r.shown.empty());
    r.s->set_model_on(true);   // already read: drawn at once
    CHECK(r.st().model_shown);
    CHECK(r.shown.back().back() == "model");
    CHECK_EQ(r.loads.size(), size_t{1});
}

// The stale-result guard: a model that finishes loading after another entry was opened
// must not appear in that entry.
CM_TEST(shell_model_collision, a_late_model_does_not_land_in_a_newer_entry) {
    Rig r;
    std::mutex gate_m;
    std::condition_variable gate_cv;
    bool release = false, started = false;
    r.on_load = [&](uint32_t id) {
        std::unique_lock<std::mutex> lk(gate_m);
        started = true;
        gate_cv.notify_all();
        if (id == 77) gate_cv.wait(lk, [&] { return release; });
        return triangle_model();
    };
    r.open(77);
    r.s->set_model_on(true);
    {
        std::unique_lock<std::mutex> lk(gate_m);
        gate_cv.wait(lk, [&] { return started; });   // entry 77's load is in the worker's hands
    }
    r.open(88);   // the user moves on while it loads
    CHECK_EQ(r.st().model_file_id, 88u);
    CHECK(!r.st().model_on && !r.st().model_loading);
    {
        std::lock_guard<std::mutex> lk(gate_m);
        release = true;
    }
    gate_cv.notify_all();
    r.settle();   // 77's result arrives now
    CHECK(!r.st().model_on && !r.st().model_shown && !r.st().model_loading);
    CHECK(r.shown.empty());
    CHECK_EQ(r.st().model_note, std::string("Model 88 \xC2\xB7 Charrgiantgeargate.amdl2"));

    // The newer entry's own load still works, and reads its own model.
    r.s->set_model_on(true);
    r.settle();
    CHECK(r.loads == std::vector<uint32_t>({77, 88}));
    CHECK(r.st().model_shown);

    // Closed while a load is in flight: the result lands nowhere.
    r.open(99);
    r.s->set_model_on(true);
    r.s->close();
    r.settle();
    CHECK(!r.st().open && !r.st().model_shown);
    CHECK(r.st().states.empty());
}

CM_TEST(shell_model_collision, a_model_that_cannot_be_read_says_so_and_the_switch_goes_off) {
    Rig r;
    r.on_load = [](uint32_t) { return std::shared_ptr<ModelPreview>(); };
    r.open();
    r.s->set_model_on(true);
    r.settle();
    CHECK(!r.st().model_on && !r.st().model_shown && !r.st().model_loading);
    CHECK_EQ(r.st().model_note, std::string("Model 77 could not be read."));
    CHECK(r.shown.empty());
    // An exception on the worker reads the same way; asking again tries again.
    r.on_load = [](uint32_t) -> std::shared_ptr<ModelPreview> { throw std::runtime_error("bad model"); };
    r.s->set_model_on(true);
    r.settle();
    CHECK_EQ(r.st().model_note, std::string("Model 77 could not be read."));
    CHECK_EQ(r.loads.size(), size_t{2});
    // A model without meshes (an animation file) has nothing to draw either.
    r.on_load = [](uint32_t) { return std::make_shared<ModelPreview>(); };
    r.s->set_model_on(true);
    r.settle();
    CHECK(!r.st().model_on);
    CHECK_EQ(r.st().model_note, std::string("Model 77 could not be read."));
}

CM_TEST(shell_model_collision, without_a_model_the_switch_stays_off_and_the_note_says_why) {
    Rig r;
    r.open(0, /*links_known=*/true);
    CHECK_EQ(r.st().model_file_id, 0u);
    CHECK_EQ(r.st().model_note, std::string("No model uses this collision file."));
    r.s->set_model_on(true);
    r.settle();
    CHECK(!r.st().model_on && r.loads.empty() && r.shown.empty());

    r.open(0, /*links_known=*/false);
    CHECK(r.st().model_note.find("index has no collision links") != std::string::npos);
}

// Back to an entry shows it as it was left; another entry starts from the defaults.
CM_TEST(shell_model_collision, an_entry_comes_back_as_it_was_left) {
    Rig r;
    const auto open = [&](uint32_t key) {
        r.s->open(doc(), castlemist::db::CollisionModelLink{77, "a.amdl2"}, true, {}, key);
    };
    open(5);
    r.s->set_state(1);
    r.s->set_wireframe(true);
    r.s->set_model_on(true);
    r.settle();
    open(6);
    CHECK(r.st().state_row == 0 && !r.st().wireframe && !r.st().model_on && r.st().blockers);
    r.s->close();
    open(5);
    CHECK(r.st().state_row == 1 && r.st().wireframe && r.st().model_on);
    r.settle();
    CHECK(r.st().model_shown && r.wire.back());
    CHECK(r.shown.back() == std::vector<std::string>({"part 0", "model"}));
}

CM_TEST(shell_model_collision, the_reason_a_model_is_unknown_is_the_right_one) {
    Rig r;
    r.s->open(doc(), std::nullopt, false, {}, 0, "This file was opened on its own.");
    CHECK_EQ(r.st().model_note, std::string("This file was opened on its own."));
}

CM_TEST(shell_model_collision, a_file_without_shapes_says_so) {
    Rig r;
    r.s->open(doc({}), std::nullopt, true, {});
    CHECK(r.st().open);
    CHECK_EQ(r.st().empty_note, std::string("This file has no collision shapes."));
    CHECK(r.st().states == std::vector<std::string>({"All parts"}));
    CHECK(!r.st().has_blockers);
    CHECK_EQ(r.st().summary, std::string("0 parts \xC2\xB7 0 triangles"));
    r.s->close();
    CHECK(!r.st().open);
    CHECK(r.st().summary.empty());
}

CM_TEST(shell_model_collision, the_registry_gives_a_collision_file_its_own_viewer) {
    cm::EntryFacts f;
    f.loaded = true;
    f.kind = PreviewKind::Model;
    f.has_model = true;
    CHECK_EQ(std::string(cm::pick_viewer(f).id), std::string("model.d3d11"));
    f.model_collision_doc = 1;
    const cm::ViewerSpec& v = cm::pick_viewer(f);
    CHECK_EQ(std::string(v.id), std::string("collision.model"));
    CHECK(v.host == cm::ViewerHost::LegacyPane);   // the 3D pane draws it
    CHECK_EQ(cm::view_kind_of(v.id, f, true), 67);
    bool gltf = false;
    for (const std::string& a : v.actions) gltf = gltf || a == "export.gltf";
    CHECK(gltf);
    // Even with the "Game 1:1" surface left on by the last model.
    f.game_view = true;
    CHECK_EQ(std::string(cm::pick_viewer(f).id), std::string("collision.model"));
    // No other viewer has taken the number.
    for (const cm::ViewerSpec& s : cm::viewers())
        if (std::string(s.id) != "collision.model") CHECK(cm::view_kind_of(s.id, f, true) != 67);
}
