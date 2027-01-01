/// @file
/// @brief The looks one model file holds (castlemist/extract/model_looks.h).

#include "test_framework.h"

#include "castlemist/extract/model_lod_view.h"
#include "castlemist/extract/model_looks.h"
#include "castlemist/native/granny_anim.hpp"
#include "castlemist/native/gw2model.hpp"

#include "nlohmann/json.hpp"

#include <initializer_list>
#include <string>
#include <vector>

namespace ex = castlemist::extract;
using castlemist::model::tokenizeBoneName;

namespace {

struct Clip {
    std::string name;
    std::vector<std::pair<const char*, std::vector<float>>> keys;   ///< bone, and when it toggles
    float travel = 0;                                               ///< 0: a pose
    uint32_t bank = 0;
};

/// A clip that shows only the bones of @p on.
Clip shows(const std::string& name, std::initializer_list<const char*> on, float travel = 0) {
    Clip c{name, {}, travel, 0};
    for (const char* bone : {"red", "green", "blue"}) {
        bool visible = false;
        for (const char* o : on) visible = visible || std::string(o) == bone;
        if (!visible) c.keys.push_back({bone, {0.0f}});
    }
    return c;
}

ModelMeshCPU mesh(const char* bone) {
    ModelMeshCPU m;
    m.indices = {0, 1, 2};
    m.visBone = bone ? tokenizeBoneName(bone) : 0;
    return m;
}

/// Three parts on three bones, and the clips.
ModelPreview model(const std::vector<Clip>& clips) {
    ModelPreview m;
    m.materials.emplace_back();
    for (const char* bone : {"red", "green", "blue"}) m.meshes.push_back(mesh(bone));
    for (const Clip& c : clips) {
        castlemist::granny::Anim a;
        a.valid = true;
        a.name = c.name;
        a.duration = 1;
        castlemist::granny::Track t;
        t.name = "lid";
        t.pos.fmt = castlemist::granny::F_DaK16uC16u;
        t.pos.dim = 3;
        t.pos.degree = 1;
        t.pos.knots = {0, 1};
        t.pos.controls = {0, 0, 0, c.travel, 0, 0};
        a.tracks.push_back(t);
        m.animClips.push_back(a);
        m.animClipTokens.push_back(tokenizeBoneName(c.name));
        m.animClipBank.push_back(c.bank);
        m.animClipVis.emplace_back();
        for (const auto& [bone, keys] : c.keys) m.animClipVis.back().push_back({tokenizeBoneName(bone), keys});
    }
    return m;
}
std::string names(const ex::PartLooks& l) {
    std::string s;
    for (const auto& k : l.looks) s += (s.empty() ? "" : "|") + k.name;
    return s;
}

} // namespace

CM_TEST(model_looks, one_look_for_each_set_of_parts) {
    const auto l = ex::part_looks(model({shows("zeropose", {"red"}), shows("off", {"green"}), shows("idle", {"red"}), shows("on", {"red", "blue"})}));
    CHECK_EQ(names(l), std::string("Off|On"));   // "idle" is what it shows at rest
    CHECK(l.rest == (std::vector<int>{0, 2}));
    CHECK(l.looks[0].clip == 1 && l.looks[0].detail == "off" && l.looks[1].clip == 3);
}

CM_TEST(model_looks, a_colour_is_named_by_its_parts) {
    // Put away and in the hand it shows the same part.
    const auto l = ex::part_looks(model({shows("zeropose", {"red"}), shows("stoweda", {"red"}), shows("drawna", {"red"}), shows("stowedb", {"green"}),
                                         shows("drawnb", {"green"}), shows("stowedc", {"blue"}), shows("drawnc", {"blue"})}));
    CHECK_EQ(names(l), std::string("Green|Blue"));
    CHECK_EQ(l.looks[0].detail, std::string("drawnb"));   // in the hand rather than put away
    CHECK(l.looks[0].clips == (std::vector<int>{3, 4}));
}

CM_TEST(model_looks, letters_and_numbers_tell_equal_names_apart) {
    CHECK_EQ(names(ex::part_looks(model({shows("zeropose", {"red"}), shows("stowedb", {"green"}), shows("stowedc", {"blue"})}))),
             std::string("Stowed B|Stowed C"));
    CHECK_EQ(names(ex::part_looks(model({shows("zeropose", {"red"}), shows("damage", {"green"}), shows("dmg", {"blue"})}))),
             std::string("Damaged|Damaged 2"));
    CHECK_EQ(names(ex::part_looks(model({shows("zeropose", {"red"}), shows("b", {"green"}), shows("sna", {"blue"})}))), std::string("Look B|Sna"));
}

CM_TEST(model_looks, a_passing_moment_is_no_look) {
    Clip blinks = shows("open", {"green"});
    blinks.keys.push_back({"green", {0.5f}});                             // goes away on the way
    Clip foreign = shows("on", {"blue"});
    foreign.bank = 77;                                                    // another file's
    const auto l = ex::part_looks(model({shows("zeropose", {"red"}), blinks, foreign, shows("destroy", {"green"}, 90),   // moves, and stays there
                                         shows("half04", {"green"}), shows("half12", {"green"}),                         // the start and the end of a state
                                         shows("hitdamage", {"green"}), shows("navmesh", {"blue"}), shows("empty", {})}));
    CHECK(l.looks.empty());
    CHECK(l.rest == std::vector<int>{0});
}

CM_TEST(model_looks, a_loop_is_one_even_when_it_moves) {
    const auto l = ex::part_looks(model({shows("zeropose", {"red"}), shows("half08", {"green"}, 90), shows("half04", {"green"})}));
    CHECK_EQ(names(l), std::string("Half"));
    CHECK(l.looks[0].clip == 1 && l.looks[0].clips == (std::vector<int>{1, 2}));   // the start shows it too
}

CM_TEST(model_looks, a_rest_that_hides_everything_shows_everything) {
    // As the views do, or the model would open empty.
    const auto l = ex::part_looks(model({shows("zeropose", {}), shows("on", {"red", "green", "blue"}), shows("off", {"red"})}));
    CHECK_EQ(names(l), std::string("Off"));
    CHECK(l.rest == std::vector<int>{1});
}

CM_TEST(model_looks, far_copies_and_bare_meshes_do_not_count) {
    ModelPreview m = model({shows("zeropose", {"red"}), shows("off", {"red", "green"}), shows("on", {"red", "blue"})});
    m.meshes[1].meshFlags = ex::kMeshFlagLodProxy;
    m.meshes[2].materialIndex = 1;   // none
    CHECK(ex::part_looks(m).looks.empty());
    CHECK(ex::mesh_without_material(m, m.meshes[2]) && !ex::mesh_without_material(m, m.meshes[0]));
    m.materials.clear();
    CHECK(!ex::mesh_without_material(m, m.meshes[2]));   // none has one: it is drawn plain
    CHECK(ex::part_looks(ModelPreview{}).looks.empty());
    // A mesh on no bone is always there: hiding the others is a look then.
    m = model({shows("zeropose", {"red"}), shows("empty", {})});
    m.meshes.push_back(mesh(nullptr));
    CHECK_EQ(names(ex::part_looks(m)), std::string("Empty"));
}

CM_TEST(model_looks, names_in_words) {
    CHECK_EQ(ex::look_words("damageclose"), std::string("Damaged, closed"));
    CHECK_EQ(ex::look_words("halfopen"), std::string("Half open"));
    CHECK_EQ(ex::look_words("areasgreen"), std::string("Areas, green"));
    CHECK_EQ(ex::look_words("redflash"), std::string("Red flash"));
    CHECK_EQ(ex::look_words("lefthead"), std::string("Left head"));
    CHECK_EQ(ex::look_words("cinematic"), std::string("Cutscenes"));
    char letter = 0;
    CHECK_EQ(ex::look_words("drawnb", &letter), std::string("Drawn"));
    CHECK(letter == 'b');
    CHECK_EQ(ex::look_words("off01", &letter), std::string("Off"));
    CHECK(letter == 0);
    CHECK_EQ(ex::look_words("sna"), std::string());
    CHECK_EQ(ex::look_words(""), std::string());
}

CM_TEST(model_looks, a_file_that_cannot_be_read_has_no_sets) {
    CHECK(ex::material_sets({1, 2, 3}, nlohmann::json::object()).empty());
}

CM_TEST(model_looks, a_clip_that_hides_a_part_of_the_rest_does_not_show_it_whole) {
    using enum ex::ClipShows;
    // "blink" hides red for a moment, "late" only after its end.
    Clip blink{"blink", {{"red", {0.4f, 0.5f}}}}, late{"late", {{"red", {1.0f}}}};
    ModelPreview m = model({shows("zeropose", {"red", "green"}), shows("demolish", {"blue"}), shows("on", {"red", "green", "blue"}), blink, late,
                            shows("hita", {"red", "green"}), shows("navmesh", {"red", "green", "blue"}), shows("off", {"red", "green"})});
    CHECK(ex::what_clips_show(m) == (std::vector<ex::ClipShows>{Some, Some, Whole, Some, Whole, Some, Some, Whole}));
    // Nothing of it follows a clip: every clip will do.
    for (ModelMeshCPU& mesh : m.meshes) mesh.visBone = 0;
    CHECK(ex::what_clips_show(m).empty());
}

CM_TEST(model_looks, without_a_rest_a_clip_has_to_show_something) {
    using enum ex::ClipShows;
    using Shows = std::vector<ex::ClipShows>;
    CHECK(ex::what_clips_show(model({shows("on", {"red"}), shows("off", {}), shows("open", {"green", "blue"})})) == (Shows{Whole, Nothing, Whole}));
    // A rest that hides everything is none.
    CHECK(ex::what_clips_show(model({shows("zeropose", {}), shows("on", {"red"}), shows("off", {})})) == (Shows{Nothing, Whole, Nothing}));
    // A hidden far copy is no loss.
    ModelPreview m = model({shows("zeropose", {"red", "green", "blue"}), shows("on", {"red", "green"})});
    CHECK(ex::what_clips_show(m) == (Shows{Some, Some}));
    m.meshes[2].meshFlags = 0x1;
    CHECK(ex::what_clips_show(m) == (Shows{Some, Whole}));
}
