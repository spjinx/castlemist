/// @file
/// @brief The effects of a stage (castlemist/render/stage_fx.h): which clip plays when, how an effect's particles run,
///        stop and jump back, and that a picture shows them.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/render/cine_view.h"
#include "castlemist/render/stage_fx.h"
#include "stage_fx_run.h"

using namespace castlemist::render;
namespace fxsim = castlemist::fxsim;

namespace {

/// One cloud of one steady emitter: two white particles every 20 ms, half a second each.
std::shared_ptr<const ModelPreview> steady() {
    auto m = std::make_shared<ModelPreview>();
    m->materials.resize(1);
    ParticleEmitterCPU e;
    e.spawnPeriod = 0.02f;
    e.spawnProbability = 100;
    e.spawnGroupSize[0] = e.spawnGroupSize[1] = 2;
    e.lifetime[0] = e.lifetime[1] = 0.5f;
    e.spawnShape = 4;
    e.spawnRadius[0] = 1;
    e.spawnRadius[1] = 3;
    for (int k = 0; k < 4; ++k) e.colorBegin[0][k] = e.colorBegin[1][k] = e.colorEnd[0][k] = e.colorEnd[1][k] = 1.0f;
    e.opacityCurve = {{0.0f, 1.0f}, {1.0f, 1.0f}};
    e.scaleCurve = {{0.0f, 1.0f}, {1.0f, 1.0f}};
    for (auto& axis : e.scaleInitial) axis[0] = axis[1] = 10;
    m->emitters = {e};
    ParticleCloudCPU c;
    c.materialIndex = 0;
    c.emitterIndices = {0};
    m->clouds = {c};
    return m;
}

StageFxDraw run_of(std::shared_ptr<const StageEffect> effect, double age, double stop = -1) {
    StageFxDraw d;
    d.run = 1;
    d.effect = std::move(effect);
    d.age = age;
    d.loop = true;
    d.stop = stop;
    d.at = [](double) { return std::array<float, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; };
    return d;
}

}  // namespace

CM_TEST(stage_fx, one_clip) {
    CHECK_EQ(stage_clip({}, 1, false).clip, -1);
    CHECK_NEAR(stage_clip({2}, 1.5, false).seconds, 1.5, 1e-9);
    CHECK(stage_clip({2}, 2.5, false).over);
    CHECK_NEAR(stage_clip({2}, 2.5, true).seconds, 0.5, 1e-9);
    CHECK_FALSE(stage_clip({2}, 2.5, true).over);
    // Told to stop, it plays the round it is in to the end and holds its last picture.
    CHECK_FALSE(stage_clip({2}, 5.5, true, 5).over);
    CHECK(stage_clip({2}, 6.1, true, 5).over);
    CHECK_NEAR(stage_clip({2}, 6.1, true, 5).seconds, 2.0, 1e-9);
    CHECK_NEAR(stage_clip_end({2}, true, 5), 6.0, 1e-9);
    CHECK_NEAR(stage_clip_end({2}, true, 4), 4.0, 1e-9);   // right at the end of one
    CHECK_NEAR(stage_clip_end({2}, false), 2.0, 1e-9);
    CHECK_NEAR(stage_clip_end({}, true, 3), 3.0, 1e-9);
    CHECK(stage_clip_end({2}, true) > 1e20);
}

CM_TEST(stage_fx, a_start_a_middle_and_an_end) {
    const std::vector<double> l{1, 2, 0.5};
    CHECK_EQ(stage_clip(l, 0.5, true, 6).clip, 0);
    CHECK_EQ(stage_clip(l, 4.5, true, 6).clip, 1);
    CHECK_NEAR(stage_clip(l, 4.5, true, 6).seconds, 1.5, 1e-9);
    CHECK_EQ(stage_clip(l, 6.2, true, 6).clip, 2);
    CHECK_FALSE(stage_clip(l, 6.2, true, 6).over);
    CHECK(stage_clip(l, 6.6, true, 6).over);
    CHECK_NEAR(stage_clip_end(l, true, 6), 6.5, 1e-9);
    CHECK_NEAR(stage_clip_end({1, 2}, true, 3.5), 5.0, 1e-9);   // no end part: the middle runs out
    CHECK_NEAR(stage_clip_end({1, 2}, true, 0.2), 1.0, 1e-9);
    CHECK_NEAR(stage_clip_end(l, false), 3.5, 1e-9);
    // Without a stop each part plays once.
    CHECK_EQ(stage_clip(l, 3.2, false).clip, 2);
}

CM_TEST(stage_fx, particles_come_run_out_and_start_again) {
    const auto effect = StageEffect::make(steady(), {});
    CHECK(effect != nullptr);
    CHECK(StageEffect::make(std::make_shared<ModelPreview>(), {}) == nullptr);
    StageRun run(effect);
    run.go(run_of(effect, 0.4, 1.0));
    const size_t many = run.live();
    CHECK(many > 20);
    run.go(run_of(effect, 0.9, 1.0));
    CHECK(run.live() > 20);
    run.go(run_of(effect, 2.0, 1.0));   // told to stop at 1: they are gone
    CHECK_EQ(run.live(), size_t(0));
    // Bubbles are only for under water.
    auto bubbles = std::const_pointer_cast<ModelPreview>(steady());
    bubbles->emitters[0].emitterFlags = 0x80;
    for (const bool under : {false, true}) {
        const auto wet = StageEffect::make(bubbles, {}, under);
        StageRun b(wet);
        b.go(run_of(wet, 0.4, 1.0));
        CHECK_EQ(b.live() > 0, under);
    }
    run.go(run_of(effect, 0.4, 1.0));   // the time bar goes back: the same picture again
    CHECK_EQ(run.live(), many);
}

// The stage's wind and the way of the body an effect hangs on make its particles more or fewer.
CM_TEST(stage_fx, wind_and_way_feed_it) {
    auto m = std::const_pointer_cast<ModelPreview>(steady());
    m->emitters[0].emitterFlags = 0x6;
    m->emitters[0].spawnWindSpeed[1] = 100, m->emitters[0].spawnWindEmit[1] = 1;
    const auto effect = StageEffect::make(m, {});
    const auto live = [&](float wind, float speed) {
        StageRun run(effect);
        run.set_wind({wind, 0, 0});
        for (int i = 0; i <= 60; ++i) {
            StageFxDraw d = run_of(effect, i / 60.0);
            d.between = true;
            d.at = [=](double) { return std::array<float, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, speed * float(i) / 60, 0, 0, 1}; };
            run.go(d);
        }
        return run.live();
    };
    CHECK_EQ(live(0, 0), size_t(0));
    CHECK(live(100, 0) > 40);
    CHECK(live(0, 100) > 40);
    CHECK_NEAR(float(live(25, 25)), float(live(100, 0)) / 2, 5.0f);
}

// It carries them the way it blows on the stage, however the effect stands there.
CM_TEST(stage_fx, the_wind_carries_what_flies) {
    auto m = std::const_pointer_cast<ModelPreview>(steady());
    m->emitters[0].windInfluence = 255;
    const auto effect = StageEffect::make(m, {});
    const auto middle = [&](castlemist::fx::Vec3 wind) {
        StageRun run(effect);
        run.set_wind(wind);
        StageFxDraw d = run_of(effect, 2);
        d.at = [](double) { return std::array<float, 16>{0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; };
        run.go(d);
        const SpriteSet s = run.sprites({1, 0, 0}, {0, 0, 1}, {0, -1, 0});
        castlemist::render::Vec3 sum{0, 0, 0};
        for (const PartVtx& v : s.vtx) sum.x += v.x / float(s.vtx.size()), sum.y += v.y / float(s.vtx.size());
        return sum;
    };
    const castlemist::render::Vec3 still = middle({}), east = middle({400, 0, 0});
    CHECK(east.x - still.x > 5);
    CHECK_NEAR(east.y, still.y, 1.0f);
}

// The circle you aim with: as large as its radius, a picture or a thin line.
CM_TEST(stage_fx, a_circle_on_the_ground) {
    StageRing r;
    r.at = {10, 20, 0};
    r.radius = 180;
    std::vector<PartVtx> line, picture;
    stage_ring_sprites(r, line);
    r.picture = 5;
    stage_ring_sprites(r, picture);
    CHECK_EQ(picture.size(), size_t(6));
    float far_out = 0, near_most = 1e9f, side = 0;
    for (const PartVtx& v : line) {
        const float d = std::hypot(v.x - 10, v.y - 20);
        far_out = std::max(far_out, d), near_most = std::min(near_most, d);
    }
    for (const PartVtx& v : picture) side = std::max(side, std::abs(v.x - 10));
    CHECK_NEAR(far_out + near_most, 360.f, 0.02f);   // the line is on the radius
    CHECK(near_most > 175);
    for (const PartVtx& v : line) CHECK((v.a > 0) == (std::abs(std::hypot(v.x - 10, v.y - 20) - 180.f) < 0.01f));   // with soft sides
    CHECK_NEAR(side, 180.f, 0.01f);   // the circle fills its picture
}

CM_TEST(stage_fx, a_picture_shows_them) {
    CineView v;
    if (!v.create()) SKIP_NO_DATA("no Direct3D 11 device");
    CineFrame f;
    f.camera.pos[1] = -60;
    f.camera.fwd[0] = 0;
    f.camera.fwd[1] = 1;
    f.camera.farDist = 1000;
    std::vector<uint8_t> none, some;
    CHECK(v.render(f, 64, 48, none));
    f.effects = {run_of(StageEffect::make(steady(), {}), 0.4)};
    CHECK(v.render(f, 64, 48, some));
    CHECK(v.stats().particles > 20);
    CHECK(none != some);
    // The circle too, and it goes when it is not wanted any more.
    f.effects.clear();
    std::vector<uint8_t> ring, gone;
    f.camera.pos[2] = -30;
    CHECK(v.render(f, 64, 48, none));
    f.rings = {{{0, 0, 0}, 30}};
    CHECK(v.render(f, 64, 48, ring));
    f.rings.clear();
    CHECK(v.render(f, 64, 48, gone));
    CHECK(ring != none);
    CHECK(gone == none);
}

// The shot of a real skill (Fireball's): its flames burn while it flies, and are gone after it was told to stop.
CM_TEST(stage_fx, a_real_shot) {
    const char* path = std::getenv("GW2_TEST_DAT");
    if (!path || !*path || ::castlemist::test::gate_data_free()) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!::castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    Gw2Dat dat;
    load_dat_file(dat, path);
    const std::shared_ptr<ModelPreview> m = load_model_by_fileid(dat, 1423594, ModelLoadOptions{false, false});
    CHECK(m != nullptr);
    std::vector<int> clips;
    for (const char* part : {"projectiles04", "projectiles08", "projectiles12"})
        for (size_t i = 0; i < m->animClips.size(); ++i)
            if (m->animClips[i].name == part) clips.push_back(int(i));
    CHECK_EQ(clips.size(), size_t(3));
    const auto effect = StageEffect::make(m, clips);
    StageRun run(effect);
    run.go(run_of(effect, 0.6, 1.0));
    CHECK(run.live() > 20);
    run.go(run_of(effect, 4.0, 1.0));
    CHECK_EQ(run.live(), size_t(0));
    // The ball's own clip names no size though the ball is a dot at rest: no size means size 1.
    bool found = false;
    for (const auto& track : m->animClips[size_t(clips[1])].tracks)
        for (const ModelJoint& j : m->joints)
            if (j.name == track.name && track.sca.fmt == castlemist::granny::F_Identity && j.localScale[0] < 0.1f) found = true;
    CHECK(found);
}

// The far end of an effect: its joint `obstacle` goes to the point, with all that hangs on it.
CM_TEST(stage_fx, a_far_end_is_reached) {
    auto m = std::const_pointer_cast<ModelPreview>(steady());
    ModelJoint root, reach, tip;
    root.name = "root";
    reach.name = "obstacle", reach.parent = 0;
    tip.name = "tip", tip.parent = 1;
    tip.localPos[2] = 5;
    for (ModelJoint* j : {&root, &reach, &tip}) m->joints.push_back(*j);
    m->clouds[0].boneJoint = m->emitters[0].boneJoint = 2;
    const auto effect = StageEffect::make(m, {});
    StageFxDraw d = run_of(effect, 0.3);
    const auto middle = [&](const StageFxDraw& draw) {
        StageRun run(effect, draw.ties);
        run.go(draw);
        const SpriteSet s = run.sprites({1, 0, 0}, {0, 0, 1}, {0, -1, 0});
        float x = 0;
        size_t n = 0;
        for (const PartVtx& v : s.vtx) x += v.x, ++n;
        return n ? x / float(n) : -1.f;
    };
    CHECK(std::abs(middle(d)) < 5);
    d.points = [](double) { return std::vector<std::array<float, 16>>{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 400, 0, 0, 1}}; };
    CHECK(std::abs(middle(d)) < 5);   // nothing hangs on it
    d.obstacle = 0;
    CHECK_NEAR(middle(d), 400.f, 5.f);
}

// A streak grows behind an effect that moves, and only then.
CM_TEST(stage_fx, a_streak_follows_what_moves) {
    auto m = std::make_shared<ModelPreview>();
    m->materials.resize(1);
    ModelJoint a, b;
    a.name = "a";
    b.name = "b", b.localPos[2] = b.pos[2] = -30;
    m->joints = {a, b};
    StreakAnchorCPU x;
    x.lifetime = 0.4f, x.falloff = 1, x.colorStart = x.colorEnd = 0xffffffff, x.boneJoint = 0;
    StreakAnchorCPU y = x;
    y.boneJoint = 1, y.texV = 1;
    m->streakAnchors = {x, y};
    StreakCPU s;
    s.anchorIndices = {0, 1}, s.spawnDist = 5, s.texScale = 50;
    m->streaks = {s};
    CHECK_NEAR(stage_effect_tail(*m), 0.4, 1e-4);
    const auto effect = StageEffect::make(m, {});
    CHECK(effect != nullptr);
    StageRun run(effect);
    run.go(run_of(effect, 0.5));
    CHECK(run.sprites({1, 0, 0}, {0, 0, 1}, {0, -1, 0}).vtx.empty());
    StageFxDraw d = run_of(effect, 0.5);
    d.at = [](double age) { return std::array<float, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, float(age) * 300, 0, 0, 1}; };
    StageRun moves(effect);
    moves.go(d);
    CHECK(moves.sprites({1, 0, 0}, {0, 0, 1}, {0, -1, 0}).vtx.size() > 60);
}

// Smoke with all of its body's speed keeps up with it, however many pictures a second there are, on a body that goes and on one
// that walks in place. Set down elsewhere, or with a clip that begins anew, nothing flies off.
CM_TEST(stage_fx, what_takes_its_bodys_speed_keeps_up_with_it) {
    auto m = std::const_pointer_cast<ModelPreview>(steady());
    m->emitters[0].extra.velocityInherit[0] = m->emitters[0].extra.velocityInherit[1] = 1;
    const auto effect = StageEffect::make(m, {});
    const auto at = [&](int i, int rate, float x, fxsim::Came came = fxsim::Came::Moving) {
        StageFxDraw d = run_of(effect, double(i) / rate);
        d.at = [x](double) { return std::array<float, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, 0, 0, 1}; };
        d.between = true;
        d.came = came;
        return d;
    };
    const auto widest = [](const StageRun& run, float x) {
        float off = 0;
        for (const PartVtx& v : run.sprites({1, 0, 0}, {0, 0, 1}, {0, -1, 0}).vtx) off = std::max(off, std::abs(v.x - x));
        return off;
    };
    for (const int rate : {30, 60, 144}) {
        StageRun goes(effect), walks(effect);
        float x = 0;
        for (int i = 0; i <= 2 * rate; ++i) {
            x = 240.f * float(i) / float(rate);
            goes.go(at(i, rate, x));
            if (i) walks.drift({-240.f / float(rate), 0, 0});
            walks.go(at(i, rate, 0));
        }
        CHECK(goes.live() > 30 && walks.live() > 30);
        CHECK(widest(goes, x) < 18);   // the ball, half a sprite, and a step
        CHECK(widest(walks, 0) < 18);
        // Set down 500 further: what lives stays where it was, what comes stands there.
        const auto on = [&](StageRun& run, float to, fxsim::Came came) {
            for (int i = 1; i <= rate; ++i) run.go(at(2 * rate + i, rate, to, i == 1 ? came : fxsim::Came::Moving));
        };
        on(goes, x + 500, fxsim::Came::Put);
        CHECK(widest(goes, x + 500) < 18);
        on(walks, 90, fxsim::Came::Again);
        CHECK(widest(walks, 90) < 40);
    }
}

// A picture that is not square, turned a quarter.
CM_TEST(stage_fx, a_picture_on_the_ground) {
    StageRing r;
    r.picture = 5;
    r.radius = 100, r.length = 20;
    std::vector<PartVtx> flat;
    const auto size = [&] {
        flat.clear();
        stage_ring_sprites(r, flat);
        float x = 0, y = 0;
        for (const PartVtx& v : flat) x = std::max(x, std::abs(v.x)), y = std::max(y, std::abs(v.y));
        return std::pair(x, y);
    };
    CHECK_NEAR(size().first, 100.f, 1e-3f);
    CHECK_NEAR(size().second, 20.f, 1e-3f);
    r.turn = 1.5707963f;
    CHECK_NEAR(size().first, 20.f, 1e-3f);
    CHECK_NEAR(size().second, 100.f, 1e-3f);
}

// A picture whose material doubles the floor by it: middle grey leaves the floor alone, dark grey darkens it.
CM_TEST(stage_fx, a_picture_mixes_as_its_material_says) {
    CineView v;
    if (!v.create()) SKIP_NO_DATA("no Direct3D 11 device");
    std::vector<std::shared_ptr<const CappedTexture>> pictures;
    for (const uint8_t grey : {128, 64}) {
        auto t = std::make_shared<CappedTexture>();
        t->fileId = grey;
        t->width = t->height = 4;
        t->mips.emplace_back(4 * 4 * 4, grey);
        for (size_t i = 3; i < t->mips[0].size(); i += 4) t->mips[0][i] = 255;
        pictures.push_back(std::move(t));
    }
    v.add_textures(pictures);
    CineFrame f;
    f.camera.pos[1] = -60, f.camera.pos[2] = -60;
    f.camera.fwd[0] = 0, f.camera.fwd[1] = f.camera.fwd[2] = 0.70710678f;
    f.camera.farDist = 1000;
    f.floor = true;
    const size_t at = (24 * 64 + 32) * 4;
    const auto middle = [&](uint32_t picture, uint64_t blend) {
        f.rings.clear();
        if (picture) {
            StageRing r{{0, 0, -0.35f}, 40, picture};
            r.blend = blend;
            f.rings = {r};
        }
        std::vector<uint8_t> out;
        CHECK(v.render(f, 64, 48, out));
        return float(out.at(at));
    };
    const float floor = middle(0, 0);
    CHECK(floor > 16);
    CHECK_NEAR(middle(128, 0x3939000), floor, 2.f);
    CHECK_NEAR(middle(64, 0x3939000), floor / 2, 2.f);
    CHECK_NEAR(middle(64, 0), 64.f, 2.f);   // no material: by its alpha
}
