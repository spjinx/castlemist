/// @file
/// @brief The stock controls of the preview pane as the browser shell shows them:
///        list views with the shell's header and no grid, no sunken edges, and
///        the Structure tab's Chunk list drawn in the palette.
///
/// @warning Not a public header -- internal to `src/ui/`.

#pragma once

#include <windows.h>

namespace castlemist::ui {

/// Dresses the children of @p core, the classic window embedded in the shell, after
/// refresh_theme() pushed the palette into them. Safe to call again (a theme change).
/// Never called in the classic window: its controls stay as they are.
void theme_embedded_pane(HWND core);

} // namespace castlemist::ui
