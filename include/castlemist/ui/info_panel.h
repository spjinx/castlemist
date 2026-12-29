#ifndef GW2_INFO_PANEL_H
#define GW2_INFO_PANEL_H

#include <cstdint>
#include <string>
#include <windows.h>

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/native/gw2dat.h"

namespace castlemist::info {

/// Creates a read-only, scrollable details panel (a plain multi-line Edit
/// control -- gives free scrolling/selection/copy with no custom drawing).
HWND create(HWND parent, HINSTANCE instance, int control_id);

/// Shows the archive-level header info. Call once right after a successful load_dat_file().
void show_dat_info(HWND panel, const Gw2Dat& data_gw2);

/// Appends the selected MFT entry's fields (and, if it's an image, its decoded
/// dimensions/format) below the archive info set by show_dat_info(), then `extra`.
void show_entry_info(HWND panel, const Gw2Dat& data_gw2, uint32_t mft_index, const ExtractedEntry& entry,
                     const std::wstring& extra = {});

/// A file opened from disk (File > Open file): its name, path, size and detected type,
/// plus what an image or model reports. Nothing from the archive is shown, so no
/// field of the last archive entry stays behind.
void show_loose_info(HWND panel, const ExtractedEntry& entry, const std::wstring& path, uint64_t file_bytes);

/// A model a tool made, not a file: its name, what it is, and what the model reports.
void show_made_info(HWND panel, const ExtractedEntry& entry, const std::wstring& title, const std::wstring& note);

} // namespace castlemist::info

#endif // GW2_INFO_PANEL_H
