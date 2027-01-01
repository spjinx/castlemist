/// @file
/// @brief Tests for a bone scale file on its model (castlemist/ui/shell_bone_play.h): the
///        slider values, the pose they make, the reset, the model search, and why nothing
///        shows. The pose is composed by the code the renderer composes with.

#include "test_framework.h"

#include "castlemist/native/granny_pose.hpp"
#include "castlemist/native/gw2model_types.hpp"
#include "castlemist/ripper/physique.h"
#include "castlemist/ui/shell_bone_play.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace cm = castlemist::model;
namespace ex = castlemist::extract;
namespace gr = castlemist::granny;
using namespace castlemist::ui::shell;

namespace {

uint64_t tok(const char* s) { return cm::tokenizeBoneName(s); }

ex::BoneScaleBone bone(const char* name, uint8_t flags, std::array<float, 3> scale, std::array<float, 3> rotate = {},
                       std::array<float, 3> move = {}, float min = -1, float max = 1) {
    ex::BoneScaleBone b;
    b.name = tok(name);
    b.flags = flags;
    b.min = min;
    b.max = max;
    b.rotate = rotate;
    b.scale = scale;
    b.translate = move;
    return b;
}

ex::BoneScaleDoc doc(std::vector<ex::BoneScaleBone> bones, float value = 1) {
    ex::BoneScaleDoc d;
    d.ok = true;
    d.version = 20;
    d.regions.push_back({tok("upper"), value, std::move(bones)});
    d.bones = d.regions[0].bones.size();
    return d;
}

/// root - spine - armL and armR, each 10 further along x; the bind has no rotation.
ModelPreview rig() {
    ModelPreview m;
    const struct { const char* name; int parent; float x, y; } joints[] = {
        {"bone:Root", -1, 0, 0}, {"bone:Spine", 0, 10, 0}, {"bone:ArmL", 1, 10, 5}, {"bone:ArmR", 1, 10, -5}, {"bone:HandL", 2, 10, 0}};
    for (const auto& j : joints) {
        ModelJoint o;
        o.name = j.name;
        o.parent = j.parent;
        o.localPos[0] = j.x;
        o.localPos[1] = j.y;
        for (int k = 0; k < 3; ++k) o.pos[k] = o.localPos[k] + (j.parent < 0 ? 0 : m.joints[size_t(j.parent)].pos[k]);
        for (int k = 0; k < 3; ++k) o.invWorld[12 + k] = -o.pos[k];
        m.joints.push_back(o);
    }
    return m;
}

std::vector<gr::PoseXform> compose(const ModelPreview& body, const ModelPreview* carrier) {
    std::vector<gr::PoseBone> bones;
    for (const ModelJoint& j : body.joints) bones.push_back({j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld});
    std::vector<gr::PoseXform> out;
    gr::composePose(bones, carrier ? &carrier->animClips.at(0) : nullptr, 0.0f, out);
    return out;
}

bool near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

} // namespace

CM_TEST(shell_bone_play, a_bone_starts_at_its_share_of_the_region) {
    BoneScaleEdit e(doc({bone("spine", 1, {0.5f, 0, 0}), bone("arml", 3, {1, 0, 0}, {}, {}, -1, 0.5f), bone("root", 0, {0, 0, 0}, {}, {}, -0.2f, 1)},
                        0.8f));
    CHECK_EQ(e.bones().size(), size_t(3));
    CHECK_EQ(e.bones()[0].name, std::string("spine"));
    CHECK(near(e.bones()[0].amount, 0.8f) && near(e.bones()[1].amount, 0.4f));
    CHECK(!e.changed());
    e.set_region(0, -0.7f);
    CHECK(near(e.bones()[0].amount, -0.7f) && near(e.bones()[1].amount, -0.7f) && near(e.bones()[2].amount, -0.14f));
    CHECK(e.changed());
    e.set_region(0, 50);  // the slider's end
    CHECK(near(e.regions()[0].value, 1.0f));
}

CM_TEST(shell_bone_play, values_are_kept_in_range_and_reset) {
    BoneScaleEdit e(doc({bone("spine", 1, {0.5f, 0, 0}), bone("arml", 3, {5, 3, 5})}));
    e.set_amount(0, 9);
    CHECK(near(e.bones()[0].amount, 1.0f));
    CHECK(!e.changed());
    e.set_amount(0, 0.25f);
    e.set_value(0, 3, 1.5f);
    e.set_value(0, 0, 400);
    e.set_value(1, 8, 2);
    CHECK(e.bones()[0].changed() && near(e.bones()[0].values[3], 1.5f) && near(e.bones()[0].values[0], 180.0f));
    CHECK(e.value_limit(1, 3).second >= 5.0f);  // a stored value is always on the slider
    e.set_value(0, 3, std::nanf(""));
    e.set_amount(0, INFINITY);
    e.set_value(7, 3, 1);
    e.set_value(0, 9, 1);
    CHECK(near(e.bones()[0].values[3], 1.5f) && near(e.bones()[0].amount, 0.25f));
    e.reset_bone(0);
    CHECK(!e.bones()[0].changed() && e.bones()[1].changed() && e.changed());
    e.set_region(0, 0);
    e.reset_all();
    CHECK(!e.changed() && near(e.bones()[1].amount, 1.0f));
}

CM_TEST(shell_bone_play, a_file_of_bad_numbers_makes_no_bad_pose) {
    ex::BoneScaleDoc d = doc({bone("spine", 0, {std::nanf(""), INFINITY, -1}), bone("arml", 1, {-5, -5, -5}, {}, {}, 2, -2)}, std::nanf(""));
    BoneScaleEdit e(d);
    e.set_region(0, 1);
    const ModelPreview body = rig();
    const BonePose p = bone_scale_pose(body, e);
    for (const auto& x : compose(body, p.carrier.get()))
        for (int k = 0; k < 9; ++k) CHECK(std::isfinite(x.lin[k]) && std::isfinite(x.pos[k % 3]));
    BoneScaleEdit none{ex::BoneScaleDoc{}};
    CHECK(none.bones().empty() && !none.changed());
}

CM_TEST(shell_bone_play, no_change_is_the_rest_pose) {
    const ModelPreview body = rig();
    BoneScaleEdit e(doc({bone("spine", 0, {0.5f, 0, 0})}, 0));
    const BonePose p = bone_scale_pose(body, e);
    CHECK_EQ(p.moved, size_t(0));
    CHECK_EQ(p.carrier->animClips.size(), size_t(1));
    CHECK(p.carrier->animClips[0].tracks.empty());
    CHECK(p.carrier->meshes.empty() && p.carrier->textures.empty());  // nothing to upload
}

CM_TEST(shell_bone_play, a_scale_of_the_bone_only_leaves_its_children) {
    const ModelPreview body = rig();
    BoneScaleEdit e(doc({bone("spine", kBoneScaleOwnOnly, {1, 0, 0})}));
    const auto rest = compose(body, nullptr);
    const auto w = compose(body, bone_scale_pose(body, e).carrier.get());
    CHECK(near(w[1].lin[0], 2) && near(w[1].lin[4], 1));
    for (size_t j : {size_t(2), size_t(3), size_t(4)}) {
        CHECK(near(w[j].pos[0], rest[j].pos[0]) && near(w[j].pos[1], rest[j].pos[1]));
        CHECK(near(w[j].lin[0], 1) && near(w[j].lin[4], 1));
    }
}

CM_TEST(shell_bone_play, a_scale_without_the_flag_carries_down) {
    const ModelPreview body = rig();
    BoneScaleEdit e(doc({bone("root", 0, {-0.5f, -0.5f, -0.5f})}));
    const auto rest = compose(body, nullptr);
    const auto w = compose(body, bone_scale_pose(body, e).carrier.get());
    for (size_t j = 0; j < w.size(); ++j) CHECK(near(w[j].lin[0], 0.5f) && near(w[j].pos[0], rest[j].pos[0] * 0.5f));
}

CM_TEST(shell_bone_play, both_kinds_of_scale_on_one_chain) {
    const ModelPreview body = rig();
    // root carries x2, spine is its own x3, the hand its own x0.5.
    BoneScaleEdit e(doc({bone("root", 0, {1, 1, 1}), bone("spine", 1, {2, 2, 2}), bone("handl", 1, {-0.5f, -0.5f, -0.5f})}));
    const auto w = compose(body, bone_scale_pose(body, e).carrier.get());
    CHECK(near(w[1].lin[0], 6) && near(w[2].lin[0], 2) && near(w[4].lin[0], 1));
    CHECK(near(w[4].pos[0], 60));
}

CM_TEST(shell_bone_play, turn_and_place_carry_and_the_right_side_follows) {
    const ModelPreview body = rig();
    BoneScaleEdit turn(doc({bone("spine", 1, {}, {0, 0, 90})}));
    const auto w = compose(body, bone_scale_pose(body, turn).carrier.get());
    CHECK(near(w[2].pos[0], 5) && near(w[2].pos[1], 10));  // (10, 5) about the spine at x 10, a quarter turn
    BoneScaleEdit twin(doc({bone("arml", kBoneScaleBothSides, {1, 0, 0}, {}, {0, 0.5f, 4})}));
    const BonePose p = bone_scale_pose(body, twin);
    CHECK_EQ(p.moved, size_t(2));
    const auto t = compose(body, p.carrier.get());
    // Half as far again from the spine, each on its own side; z was 0 and stays 0.
    CHECK(near(t[2].pos[1], 7.5f) && near(t[3].pos[1], -7.5f) && near(t[4].pos[1], 7.5f) && near(t[3].lin[0], 2));
    CHECK(near(t[2].pos[2], 0) && near(t[3].pos[2], 0));
    BoneScaleEdit left(doc({bone("arml", 0, {1, 0, 0})}));
    CHECK_EQ(bone_scale_pose(body, left).moved, size_t(1));
}

// Where only flagged bones scale, the slider's pose is the Character Ripper's physique.
CM_TEST(shell_bone_play, the_pose_is_the_rippers_where_no_scale_carries) {
    ModelPreview body = rig();
    ModelMeshCPU mesh;
    mesh.hasSkin = true;
    for (size_t j = 0; j < body.joints.size(); ++j) {
        GVertex v{};
        v.px = body.joints[j].pos[0] + 1;
        v.py = body.joints[j].pos[1] + 2;
        v.pz = 3;
        v.nz = 1;
        v.bidx[0] = static_cast<uint8_t>(j);
        v.bwt[0] = 1;
        mesh.vertices.push_back(v);
    }
    body.meshes.push_back(mesh);
    const ex::BoneScaleDoc d = doc({bone("spine", 1, {0.5f, -0.2f, 0.1f}, {10, 20, 30}, {1, 2, 3}),
                                    bone("arml", 3, {-0.3f, 0.4f, 0.2f}, {-15, 5, 40}, {0.5f, 0, 1}, -1, 0.5f)}, 0.8f);
    castlemist::composite::BoneScalePreset preset;
    preset.groups.emplace_back();
    preset.groups[0].weight = d.regions[0].value;
    for (const ex::BoneScaleBone& b : d.regions[0].bones) {
        castlemist::composite::BoneScaleSub s;
        s.bone = b.name;
        s.flag = b.flags;
        s.min = b.min;
        s.max = b.max;
        for (size_t k = 0; k < 3; ++k) s.values[k] = b.rotate[k], s.values[3 + k] = b.scale[k], s.values[6 + k] = b.translate[k];
        preset.groups[0].subs.push_back(s);
    }
    ModelPreview baked = body;
    CHECK_EQ(castlemist::ripper::apply_physique(baked, preset), size_t(3));
    const auto w = compose(body, bone_scale_pose(body, BoneScaleEdit(d)).carrier.get());
    for (size_t j = 0; j < w.size(); ++j) {
        const float v[3] = {1, 2, 3};  // the vertex in its bone
        float p[3];
        gr::detail::poseM3Vec(w[j].lin, v, p);
        const GVertex& want = baked.meshes[0].vertices[j];
        CHECK(near(p[0] + w[j].pos[0], want.px, 2e-3f) && near(p[1] + w[j].pos[1], want.py, 2e-3f) && near(p[2] + w[j].pos[2], want.pz, 2e-3f));
    }
}

CM_TEST(shell_bone_play, bones_the_body_lacks_are_told_apart) {
    const ModelPreview body = rig();
    BoneScaleEdit e(doc({bone("spine", 1, {1, 0, 0}), bone("wingl", 1, {1, 0, 0})}));
    const std::vector<bool> on = bones_on_body(body, e);
    CHECK(on.size() == 2 && on[0] && !on[1]);
    CHECK_EQ(bone_scale_pose(body, e).moved, size_t(1));
}

CM_TEST(shell_bone_play, the_values_copy_as_json) {
    BoneScaleEdit e(doc({bone("spine", 1, {0.2f, 0, 0}), bone("arml", 3, {1, 0, 0})}, 0.5f));
    e.set_value(0, 3, 0.35f);
    e.set_amount(1, -0.25f);
    const auto j = nlohmann::json::parse(bone_scale_json(e, 588412, 2269909));
    CHECK_EQ(j["file_id"].get<int>(), 2269909);
    CHECK(j["changed"].get<bool>());
    const auto& r = j["regions"][0];
    CHECK_EQ(r["name"].get<std::string>(), std::string("upper"));
    CHECK_EQ(r["bones"][0]["scale"][0].get<double>(), 0.35);
    CHECK(!r["bones"][0].contains("amount"));  // the region's share says it
    CHECK_EQ(r["bones"][1]["amount"].get<double>(), -0.25);
}

CM_TEST(shell_bone_play, the_model_most_objects_use_comes_first) {
    const std::set<uint32_t> models = {100, 200, 300};
    const auto is_model = [&](uint32_t f) { return models.count(f) != 0; };
    // {sound, model, bone file}; the first model of an object is its body.
    const std::vector<uint32_t> got = rank_bone_scale_models({{1, 200, 9}, {1, 300, 100, 9}, {200, 9}, {100, 9}, {5, 9}}, is_model);
    CHECK(got == (std::vector<uint32_t>{200, 100, 300}));
    CHECK(rank_bone_scale_models({}, is_model).empty());
    CHECK(rank_bone_scale_models({{1, 9}}, is_model).empty());
}

CM_TEST(shell_bone_play, one_short_line_says_why_no_model_shows) {
    EmotePlay ok, bad;
    bad.why = EmoteWhy::NoFile;
    bad.message = "Model file 7 could not be read.";
    CHECK_EQ(bone_no_model_line(BoneScaleModels::Ready, true, &ok), std::string());
    CHECK_EQ(bone_no_model_line(BoneScaleModels::Ready, true, nullptr), std::string());
    CHECK_EQ(bone_no_model_line(BoneScaleModels::Ready, true, &bad), std::string("No model to show: Model file 7 could not be read."));
    for (const std::string& s : {bone_no_model_line(BoneScaleModels::Ready, false, nullptr), bone_no_model_line(BoneScaleModels::NoIndex, false, nullptr),
                                 bone_no_model_line(BoneScaleModels::Building, false, nullptr)})
        CHECK(!s.empty() && s.size() < 100 && s.find('\n') == std::string::npos);
}

CM_TEST(shell_bone_play, a_slider_only_replaces_the_pose_in_the_shell) {
    const auto source_text = [](const char* relative) {
        std::ifstream in(std::filesystem::path(CM_SOURCE_DIR) / relative, std::ios::binary);
        std::stringstream s;
        s << in.rdbuf();
        return s.str();
    };
    const auto function_text = [](const std::string& src, const std::string& head) {
        const size_t at = src.find(head);
        return at == std::string::npos ? std::string() : src.substr(at, src.find("\n}", at) - at);
    };
    const auto has = [](const std::string& text, const char* what) { return text.find(what) != std::string::npos; };
    const std::string play = source_text("src/shell/shell_bone_play.cpp");
    // Every way to change a value ends in apply(), and none asks the worker for anything.
    for (const char* head : {"void BonePlayer::slide_row(", "void BonePlayer::slide_value(", "void BonePlayer::reset_row(",
                             "void BonePlayer::reset_all(", "void BonePlayer::set_before("}) {
        const std::string f = function_text(play, head);
        CHECK(has(f, "apply();"));
        CHECK(!has(f, "session_") && !has(f, "show_model") && !has(f, "set_model"));
    }
    const std::string apply = function_text(play, "void BonePlayer::apply()");
    CHECK(has(apply, "bone_scale_pose(") && !has(apply, "session_") && !has(apply, "set_model("));
    // The document viewer opens, places and closes it.
    const std::string docs = source_text("src/shell/shell_anim_docs.cpp");
    CHECK(has(function_text(docs, "void AnimDocsViewer::sync()"), "bone_player_->open("));
    CHECK(has(function_text(docs, "void AnimDocsViewer::place_view()"), "bone_player_->place_view()"));
    CHECK(has(function_text(docs, "void AnimDocsViewer::entry_opened()"), "bone_player_->close()"));
    CHECK(has(function_text(docs, "void AnimDocsViewer::shutdown()"), "bone_player_.reset()"));
}
