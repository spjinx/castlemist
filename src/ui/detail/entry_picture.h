/// @file
/// @brief One picture of an archive entry, a texture's or a model's, for a tool window's
///        preview (What's new, Manifests). Workers only.
///
/// @warning Not a public header -- internal to `src/ui/`.
#pragma once

#include <cstdint>
#include <string>

#include "castlemist/media/audio_player.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/thumbnail.h"

namespace castlemist::ui {

struct EntryPicture {
    ripper::ImageRgba picture;   ///< at most the side asked for; empty when there is none
    std::string pixels;          ///< the texture's own size, "512 x 512"
};

/// The entry's picture. @p file_id 0: only the bytes are left (a file an update took away).
/// @p head: which models show their head, when they have the game's own portrait points (ripper::render_list_picture).
/// @p ask_holes: the game's shaders say which materials have holes (ModelMaterialCPU::neverCut). Slower;
/// without it a skin that keeps something else in its alpha has holes that are none.
EntryPicture draw_entry_picture(Gw2Dat& dat, const MftData& entry, uint32_t file_id, bool model, int side, ripper::ListHead head = ripper::ListHead::NotMounts, bool ask_holes = false);
/// The same for a file of the archive as it is now; empty when it is not there.
EntryPicture draw_file_picture(Gw2Dat& dat, uint32_t file_id, bool model, int side, ripper::ListHead head = ripper::ListHead::NotMounts, bool ask_holes = false);

/// An icon of the archive with its see-through parts, for a list; at least @p side when it is that large.
ripper::ImageRgba draw_file_icon(Gw2Dat& dat, uint32_t file_id, int side);

/// What a preview has of an entry that is no picture: a text's first lines, or a sound.
struct EntryLook {
    std::string caption;   ///< "MP3, 2.4 seconds"
    std::string text;
    snd::Pcm sound;        ///< empty when it cannot be played here
};
EntryLook look_at_entry(Gw2Dat& dat, uint32_t row, bool sound);

} // namespace castlemist::ui
