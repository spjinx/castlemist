/// @file
/// @brief What the open archive's paged pictures are (castlemist/format/map_pictures.h) as the
///        app shows it: read once per archive on a worker, kept in map_pictures.tsv beside the exe.
/// @ingroup ui
///
/// Nothing is read at start but that small file. The first paged picture or world map page on
/// show, or a search by name, asks for the rest (want_map_pictures). Never online.
///
/// Every function runs on the UI thread, except where it says otherwise.

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "castlemist/format/map_pictures.h"

namespace castlemist::ui::shell {

/// Reads them in the background unless they are here, on their way, or failed for this
/// archive. NamesChanged (shell_bridge.h) says when they arrive; the drawing code gets them
/// from format::loaded_map_pictures().
void want_map_pictures();
/// Changes whenever they do.
uint64_t map_pictures_serial();
/// "" when they are here; else why not, in plain words ("Reading what this picture is...").
std::string map_pictures_status();

/// Whether water is painted as the game does it (the viewer's "Game's water") or world map
/// pictures show their stored colours. Drawing, saving and exporting follow it. On at every
/// start. Safe from any thread.
bool map_game_water();
void set_map_game_water(bool on);

// ---- pure: tested in tests/test_ui_shell_map_pictures.cpp

/// The Name cell of a paged picture's row; "" for other files.
std::string map_picture_row_name(const castlemist::format::MapPictures& pictures, const std::vector<uint32_t>& file_ids);
/// What a viewer says of the file: the picture's name, or "a page of <name>" for a texture that
/// is a page of one; "" for other files.
std::string map_picture_note(const castlemist::format::MapPictures& pictures, const std::vector<uint32_t>& file_ids);
/// Whether the file is a world map picture, or a page of one, whose alpha is water.
bool map_picture_water(const castlemist::format::MapPictures& pictures, const std::vector<uint32_t>& file_ids);
/// The pictures whose name @p matches.
std::vector<uint32_t> map_pictures_matching(const castlemist::format::MapPictures& pictures,
                                            const std::function<bool(const std::string&)>& matches);

} // namespace castlemist::ui::shell
