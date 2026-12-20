/// @file
/// @brief The avatar export into a Unity project (ripper/unity_export.h): when it may be
///        committed, and the plain words for a missing .fbx.

#include "test_framework.h"

#include "castlemist/ripper/unity_export.h"

#include <string>

using namespace castlemist::ripper;

CM_TEST(ripper_unity, a_failed_animator_plan_keeps_the_last_export) {
    std::string why;
    // A first export: committed with or without its moves (there is no older .animator.json).
    CHECK(unity_avatar_can_commit(false, false, "no animator for this race", why));
    CHECK(why.empty());
    // A replace with its moves: committed.
    CHECK(unity_avatar_can_commit(true, true, "", why));
    // A replace whose moves were not asked for: committed.
    CHECK(unity_avatar_can_commit(true, false, "not asked", why));
    // A replace whose moves failed: not committed, so the earlier avatar and its matching
    // .animator.json stay together; the message says so.
    CHECK_FALSE(unity_avatar_can_commit(true, false, "no animator for this race", why));
    CHECK(why.find("no animator for this race") != std::string::npos);
    CHECK(why.find("Your last export is unchanged.") != std::string::npos);
}

CM_TEST(ripper_unity, blender_reasons_in_plain_words) {
    CHECK_EQ(unity_blender_why("Blender not found -- open the .glb in Blender"), std::string("Blender wasn't found"));
    CHECK_EQ(unity_blender_why("conversion script missing: x.py"), std::string("Castlemist's Blender script is missing"));
    CHECK_EQ(unity_blender_why("Blender stopped: export cancelled (log: x)"), std::string("the export was stopped"));
    CHECK_EQ(unity_blender_why("Blender exited with 1 (log: x)"), std::string("Blender failed (its log is in the folder)"));
    CHECK_EQ(unity_blender_why("not asked"), std::string("the .fbx step was turned off"));
}
