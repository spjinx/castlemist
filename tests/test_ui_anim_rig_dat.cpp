/// @file
/// @brief Real-data checks for what the animation viewer says of a file's rig and its
///        own animations (castlemist/ui/shell_anim.h: anim_self_host_label,
///        anim_own_animations, anim_file_summary), on the files the owner named
///        (2026-12-19), read from the archive as the viewer reads them.
///
/// Skips without GW2_TEST_DAT or a struct template (GW2_TEST_TEMPLATE). The files are
/// base ids of the archive revision of 2026-12-16; another archive only has to read.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/anim_view.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/ui/shell_anim.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace ex = castlemist::extract;
namespace gw2 = castlemist::test::gw2;
namespace shell = castlemist::ui::shell;

namespace {

Gw2Dat& shared_dat() {
    static Gw2Dat dat;
    static int state = 0;  // 0 untried, 1 open, 2 absent
    if (state == 0) {
        state = 2;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            try {
                load_dat_file(dat, path);
                if (!dat.mft_data_list.empty()) state = 1;
            } catch (const std::exception&) {
            }
        }
    }
    if (state != 1) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

/// The file at @p base as the viewer reads it, and what it says of it.
struct Said {
    ex::AnimFileView view;
    std::string picker, summary;
    std::vector<std::string> own;  ///< the own clips' names
};

Said read_rig(Gw2Dat& dat, uint32_t base) {
    Said s;
    s.view = ex::read_anim_file(gw2::row_bytes(dat, base - 1), *castlemist::tpl::get());
    s.picker = shell::anim_self_host_label(s.view, false, nullptr);
    s.summary = shell::anim_file_summary(s.view);
    for (size_t i = 0; i < s.view.ownClips && i < s.view.clips.size(); ++i) s.own.push_back(s.view.clips[i].name);
    std::fprintf(stderr, "  base %u: skeleton %s, external rig %u, own clips %zu, own animations %zu: \"%s\" / \"%s\"\n", base,
                 s.view.hasSkeleton ? "own" : "none", s.view.externalSkeleton, s.view.ownClips, shell::anim_own_animations(s.view),
                 s.picker.c_str(), s.summary.c_str());
    return s;
}

bool has(const std::vector<std::string>& names, const char* name) {
    return std::find(names.begin(), names.end(), std::string(name)) != names.end();
}

} // namespace

// A file that names another file's rig is not said to have its own (the owner's
// report: 49921 read "This file's own rig").
CM_TEST(anim_rig_dat, a_referenced_rig_is_named_not_called_own) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    for (uint32_t base : {49921u, 48971u}) {
        const Said s = read_rig(dat, base);
        CHECK(s.view.isModel);
        CHECK_FALSE(s.view.hasSkeleton);
        CHECK(s.view.externalSkeleton != 0);
        CHECK(s.picker.rfind("Referenced rig: file " + std::to_string(s.view.externalSkeleton), 0) == 0);
        CHECK(s.picker.find("own rig") == std::string::npos);
        CHECK_EQ(shell::anim_own_animations(s.view), size_t(0));
        CHECK(s.summary.find("of its own") == std::string::npos || s.summary.rfind("No ", 0) == 0);
    }
}

// Every model and rig carries the rest clip; only some have animations of their own.
CM_TEST(anim_rig_dat, own_animations_are_claimed_only_beyond_the_rest_clip) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const Said a = read_rig(dat, 5185);
    CHECK(a.view.hasSkeleton);
    CHECK_EQ(a.picker, std::string("This file's own rig"));
    CHECK(has(a.own, "stoweda04"));
    CHECK(has(a.own, "drawna04"));
    CHECK(has(a.own, "stowinga"));
    CHECK(shell::anim_own_animations(a.view) >= 3);
    CHECK(a.summary.find("of its own") != std::string::npos && a.summary.rfind("No ", 0) != 0);

    for (uint32_t base : {6672u, 19803u}) {
        const Said s = read_rig(dat, base);
        CHECK_EQ(shell::anim_own_animations(s.view), size_t(0));
        CHECK_EQ(s.view.ownClips, size_t(1));
        if (!s.view.clips.empty()) CHECK_EQ(s.view.clips[0].token, shell::kAnimRestClipToken);
        CHECK(s.summary.rfind("No animations of its own (the rest clip only)", 0) == 0);
    }
}
