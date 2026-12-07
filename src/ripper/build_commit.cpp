// The commit the ripper layer was built from, for the avatar manifest
// (avatar_manifest.h castlemist_build_commit). castlemist_build_commit.h is
// generated into the build tree by cmake/BuildCommit.cmake on every build and
// rewritten only when its content changes, so only this file recompiles.

#include "castlemist/ripper/avatar_manifest.h"

#if __has_include("castlemist_build_commit.h")
#include "castlemist_build_commit.h"
#endif
#ifndef CASTLEMIST_BUILD_COMMIT
#define CASTLEMIST_BUILD_COMMIT "unknown"
#endif
#ifndef CASTLEMIST_BUILD_DIRTY
#define CASTLEMIST_BUILD_DIRTY -1
#endif

namespace castlemist::ripper {

std::string castlemist_build_commit() { return CASTLEMIST_BUILD_COMMIT; }

std::optional<bool> castlemist_build_dirty() {
    const int dirty = CASTLEMIST_BUILD_DIRTY;
    if (dirty < 0) return std::nullopt;
    return dirty != 0;
}

} // namespace castlemist::ripper
