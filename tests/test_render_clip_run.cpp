/// @file
/// @brief Clips played in a row (castlemist/render/clip_run.h), by themselves and in the Shader view.

#include "test_framework.h"

#include "castlemist/render/clip_run.h"
#include "castlemist/render/model_renderer.h"

#include <windows.h>

namespace r = castlemist::render;

namespace {
float seconds(int clip) { return clip == 9 ? 0.0f : 1.0f; }   // clip 9 is a pose without a length
}

CM_TEST(clip_run, goes_on_and_then_round) {
    r::ClipRun run{{3, 4, 5}, true};
    r::ClipStep s = r::step_clip_run(run, 0.5f, seconds);
    CHECK(s.clip == 3 && s.time == 0.5f && run.more());
    s = r::step_clip_run(run, 1.25f, seconds);
    CHECK(s.clip == 4 && s.time == 0.25f);   // what is left counts for the next
    s = r::step_clip_run(run, 1.5f, seconds);
    CHECK(s.clip == 5 && s.time == 0.5f && run.on() && !run.more());
    s = r::step_clip_run(run, 2.25f, seconds);
    CHECK(s.clip == 5 && s.time == 0.25f && !s.ended && run.on());
    run = {{3, 4, 5}, true};
    CHECK(r::step_clip_run(run, 2.5f, seconds).clip == 5);   // a slow frame passes over one
}

CM_TEST(clip_run, once_stands_on_the_last_pose) {
    r::ClipRun run{{3, 4}, false};
    const r::ClipStep s = r::step_clip_run(run, 2.0f, seconds);
    CHECK(s.clip == 4 && s.time == 1.0f && s.ended && !run.on());
    run = {{9}, true};   // nothing to go round in
    CHECK(r::step_clip_run(run, 0, seconds).ended);
    run = {{9, 3}, true};
    CHECK_EQ(r::step_clip_run(run, 0.5f, seconds).clip, 3);
    run = {};
    CHECK_EQ(r::step_clip_run(run, 1, seconds).clip, -1);
}

CM_TEST(clip_run, the_view_plays_one) {
    const HWND window = CreateWindowExA(0, "STATIC", "clip run", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
    if (!r::initialize(window)) {
        DestroyWindow(window);
        SKIP_NO_DEVICE("no D3D11 device");
    }
    ModelPreview m;
    ModelMeshCPU mesh;
    mesh.vertices.resize(3);
    mesh.vertices[1].px = mesh.vertices[2].py = 1.0f;
    mesh.indices = {0, 1, 2};
    mesh.vertexCount = 3;
    m.meshes.push_back(mesh);
    castlemist::granny::Anim clip;
    clip.valid = true;
    clip.duration = 100.0f;   // far longer than the test takes: only set_anim_time moves on
    m.animClips.assign(3, clip);
    r::set_model(m);
    r::play_clip_run({{0, 1}, false});
    CHECK(r::is_playing() && r::current_animation() == 0 && r::clip_run().more());
    CHECK(r::moves_by_itself());   // nothing moves in the first clip, but another follows
    r::set_anim_time(130.0f);
    r::render();
    CHECK_EQ(r::current_animation(), 1);
    CHECK(r::anim_time() >= 30.0f && r::anim_time() < 60.0f && r::is_playing());
    r::set_anim_time(101.0f);
    r::render();
    CHECK(r::current_animation() == 1 && r::anim_time() == 100.0f && !r::is_playing() && !r::clip_run().on());
    r::play_clip_run({{0, 1}, true});
    r::set_animation(2);
    CHECK(!r::clip_run().on());   // a clip picked by hand ends it
    r::play_clip_run({{7}, true});
    CHECK(r::current_animation() == -1 && !r::clip_run().on());
    r::clear_model();
    r::set_playing(false);
    DestroyWindow(window);
}
