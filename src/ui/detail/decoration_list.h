/// @file
/// @brief The game's lists of homestead and guild hall decorations for the model on show: whose sounds it makes,
///        and a door's own dyes. Read once per archive, on a thread.
/// @warning Not a public header -- internal to `src/ui/`.
#pragma once

#include <cstdint>
#include <memory>

#include "castlemist/format/decorations.h"

namespace castlemist::ui {

/// The lists of the open archive. The first call starts the reading: null until it is done, and then the main window
/// gets WM_APP_DECORATIONS_READ. UI thread.
std::shared_ptr<const castlemist::cschema::DecorationTable> known_decorations();

/// The sound script of the decoration whose model file is @p model, else of the one that shows it in the list; 0: none.
uint32_t decoration_sound(const castlemist::cschema::DecorationTable& table, uint32_t model);

/// The same for entry @p mft_index of the open archive; 0 while the lists are read.
uint32_t decoration_sound_of_entry(uint32_t mft_index);
/// The look of the homestead's door that is entry @p mft_index; null for any other.
const castlemist::cschema::DoorSkin* door_of_entry(uint32_t mft_index);

/// WM_APP_DECORATIONS_READ: the model on show gets its door's dyes and its sounds.
void on_decorations_read();

} // namespace castlemist::ui
