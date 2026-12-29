/// @file
/// @brief One picture of an archive entry, a texture's or a model's, for a tool window's
///        preview (What's new, Manifests). Workers only.
///
/// @warning Not a public header -- internal to `src/ui/`.
#pragma once

#include <cstdint>
#include <string>

#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/atlas.h"

namespace castlemist::ui {

struct EntryPicture {
    ripper::ImageRgba picture;   ///< at most the side asked for; empty when there is none
    std::string pixels;          ///< the texture's own size, "512 x 512"
};

/// The entry's picture. @p file_id 0: only the bytes are left (a file an update took away).
EntryPicture draw_entry_picture(Gw2Dat& dat, const MftData& entry, uint32_t file_id, bool model, int side);
/// The same for a file of the archive as it is now; empty when it is not there.
EntryPicture draw_file_picture(Gw2Dat& dat, uint32_t file_id, bool model, int side);

} // namespace castlemist::ui
