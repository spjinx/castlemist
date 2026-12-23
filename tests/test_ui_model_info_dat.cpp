/// @file
/// @brief Real-data checks for a model's skeleton: which file it points to, what its nodes
///        are, how a rig alone is framed, the clips a model with meshes lists, and the models
///        the index files under one skeleton.
///
/// Skips without GW2_TEST_DAT or a struct template; the last case also needs
/// GW2_TEST_INDEX_DB. Base ids of the archive of 2026-12.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/skeleton_nodes.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/ui/shell_anim.h"
#include "castlemist/ui/shell_catalog.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace ex = castlemist::extract;
namespace gw2 = castlemist::test::gw2;
namespace shell = castlemist::ui::shell;

namespace {

Gw2Dat& info_dat() {
    static Gw2Dat dat;
    static bool tried = false, ok = false;
    if (!tried) {
        tried = true;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            try {
                load_dat_file(dat, path);
                ok = !dat.mft_data_list.empty();
            } catch (const std::exception&) {
            }
        }
    }
    if (!ok) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    return dat;
}

std::shared_ptr<ModelPreview> host_of(Gw2Dat& dat, uint32_t base) {
    return ex::build_anim_host(gw2::row_bytes(dat, base - 1), dat, *castlemist::tpl::get());
}

} // namespace

// 820747 is an animation file with no rig of its own: it names file 15212, a human body.
CM_TEST(model_info_dat, a_file_names_the_file_that_holds_its_skeleton) {
    Gw2Dat& dat = info_dat();
    const ex::AnimFileView view = ex::read_anim_file(gw2::row_bytes(dat, 820746), *castlemist::tpl::get());
    CHECK_FALSE(view.hasSkeleton);
    CHECK_EQ(view.externalSkeleton, 15212u);
    const uint32_t rig = get_by_base_id(dat, view.externalSkeleton);
    CHECK_EQ(rig, 22363u);
    CHECK(ex::read_anim_file(gw2::row_bytes(dat, rig - 1), *castlemist::tpl::get()).hasSkeleton);

    const std::shared_ptr<ModelPreview> m = host_of(dat, 820747);
    CHECK(m != nullptr);
    if (!m) return;
    CHECK_EQ(m->externalSkeletonRef, 15212u);
    const ex::RigNodeCounts n = ex::rig_node_counts(ex::rig_node_kinds(*m));
    std::printf("    820747: %d bones, %d attach points, %d helpers; centre z %.1f, radius %.1f\n", n.bones, n.attach, n.helpers,
                m->center[2], m->radius);
    CHECK_EQ(n.bones, 119);
    CHECK_EQ(n.attach, 26);
    CHECK_EQ(n.helpers, 1);
    // Framed on the body (72 units tall, up is -z), not on the camera points 230 units off it.
    CHECK(std::fabs(m->center[1]) < 10.0f);
    CHECK(m->center[2] < -25.0f && m->center[2] > -47.0f);
    CHECK(m->radius > 36.0f && m->radius < 70.0f);
}

// 730655 has meshes, a rig with untagged nodes the mesh hangs on, and one clip beside the rest clip.
CM_TEST(model_info_dat, a_model_with_meshes_lists_its_own_clips) {
    Gw2Dat& dat = info_dat();
    const auto m = ex::build_anim_model_full(gw2::row_bytes(dat, 730654), dat, *castlemist::tpl::get());
    CHECK(m != nullptr);
    if (!m) return;
    CHECK_FALSE(m->meshes.empty());
    const ex::RigNodeCounts n = ex::rig_node_counts(ex::rig_node_kinds(*m));
    std::printf("    730655: %d bones, %d attach points, %d helpers, %zu clips\n", n.bones, n.attach, n.helpers, m->animClips.size());
    CHECK_EQ(n.bones + n.attach + n.helpers, 112);
    CHECK_EQ(n.attach, 17);
    CHECK(n.bones >= 66);
    const auto view = shell::anim_model_clips(*m);
    CHECK(view != nullptr);
    if (!view) return;
    CHECK_EQ(view->clips.size(), m->animClips.size());
    bool sprint = false;
    for (const shell::AnimClipRow& r : shell::anim_clip_rows(*view, "")) {
        std::printf("    [%d] %s | %s | %s | %s\n", r.clip, r.name.c_str(), r.direction.c_str(), r.speed.c_str(), r.detail.c_str());
        if (r.name.rfind("ugmsprint", 0) == 0) sprint = r.direction == "Forward";
    }
    CHECK(sprint);
    CHECK_FALSE(shell::anim_blend_of(*view)->tree.children.empty());
}

// Links without a tag that carry tagged bones, and nodes only an effect hangs on.
CM_TEST(model_info_dat, a_link_that_carries_bones_is_not_a_helper) {
    Gw2Dat& dat = info_dat();
    for (uint32_t base : {524350u, 738870u}) {
        const auto m = ex::build_anim_model_full(gw2::row_bytes(dat, base - 1), dat, *castlemist::tpl::get());
        CHECK(m != nullptr);
        if (!m) continue;
        const auto kinds = ex::rig_node_kinds(*m);
        const ex::RigNodeCounts n = ex::rig_node_counts(kinds);
        std::printf("    %u: %d bones, %d attach points, %d helpers\n", base, n.bones, n.attach, n.helpers);
        for (size_t i = 0; i < kinds.size(); ++i) {
            const int p = m->joints[i].parent;
            if (kinds[i] != ex::RigNodeKind::Helper && p >= 0 && m->joints[p].parent >= 0) CHECK(kinds[p] != ex::RigNodeKind::Helper);
        }
        CHECK(n.bones > 0);
    }
}

CM_TEST(model_info_dat, the_index_lists_every_model_on_a_skeleton) {
    Gw2Dat& dat = info_dat();
    const char* idx = std::getenv("GW2_TEST_INDEX_DB");
    if (!idx || !*idx) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB");
    const std::string s = idx;
    std::string err;
    if (!castlemist::db::open(std::wstring(s.begin(), s.end()), err)) SKIP_NO_DATA("GW2_TEST_INDEX_DB did not open: " + err);
    castlemist::db::bind_archive(castlemist::db::archive_identity_of(dat).to_string());
    const auto c = shell::load_catalog_from_index([](const char*, float) {});
    castlemist::db::bind_archive("");
    castlemist::db::close();
    if (c->rig_rows.empty()) SKIP_NO_DATA("this index has no skeleton links");
    // A dragon's rig: 144557 names it, and so do the models listed with it.
    const auto dragon = shell::models_of_rig(*c, {1818795}, 144557);
    const auto human = shell::models_of_rig(*c, {15212}, 0);
    std::printf("    %zu links; %zu others on 144557's skeleton, %zu on the human one\n", c->rig_rows.size(), dragon.size(), human.size());
    CHECK(dragon.size() >= 10);
    CHECK(std::find(dragon.begin(), dragon.end(), 144557u) == dragon.end());
    CHECK(std::find(human.begin(), human.end(), 820747u) != human.end());
    // The index says what the files say.
    for (size_t i = 0; i < dragon.size(); i += 5)
        CHECK_EQ(ex::read_anim_file(gw2::row_bytes(dat, dragon[i] - 1), *castlemist::tpl::get()).externalSkeleton, 1818795u);
}
