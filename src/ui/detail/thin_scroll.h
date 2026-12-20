/// @file
/// @brief The shell's thin scroll bars for the classic controls of the preview pane.
///
/// The text, hex, structure, string-table and content-browser controls and the model's
/// texture strip are native child windows inside the shell's window, so Slint cannot
/// draw over them and their scroll bars were the stock Win32 ones (white on an unthemed
/// edit, a wide dark one elsewhere). attach_thin_scroll() covers each native bar with a
/// small sibling window, exactly over it, that draws the bar as the shell's own
/// ScrollThumb does (widgets.slint): a thin rounded thumb in the theme's colours that
/// widens under the pointer, dragged or clicked to a place.
///
/// Covering instead of removing: the control keeps WS_VSCROLL / WS_HSCROLL, so its own
/// wheel, keyboard and range handling are untouched and nothing fights its layout (a
/// list or tree view puts a stripped bar back whenever its content changes). The
/// cover reads the range and position with GetScrollInfo and follows them.

#pragma once

#include <windows.h>

namespace castlemist::ui {

/// Covers @p target's scroll bars, from now until it is destroyed or detached. The
/// covers show and hide with the native bars. Safe to call twice.
void attach_thin_scroll(HWND target);
/// Removes the covers; the native bars show again.
void detach_thin_scroll(HWND target);

/// A registered message a control of our own answers to scroll straight to a thumb
/// position: wParam nonzero for the vertical bar, lParam the position (in the units of
/// its SCROLLINFO). It returns nonzero. Stock controls ignore it and are scrolled by
/// their own messages (LVM_SCROLL, EM_LINESCROLL, WM_VSCROLL).
UINT thin_scroll_set_pos_message();

/// Class name and window properties of a cover, for the shell's screenshot tour.
inline constexpr wchar_t kThinScrollClass[] = L"CmThinScroll";
inline constexpr wchar_t kThinScrollTargetProp[] = L"CmThinScrollTarget";      ///< the HWND it covers
inline constexpr wchar_t kThinScrollVerticalProp[] = L"CmThinScrollVertical";  ///< set on a vertical one

/// Where a bar's thumb is, in pixels along a track of @p track_len: the pure part of
/// the cover, shared by its painting and its hit test.
struct ThumbPlace {
    int start = 0;   ///< from the track's start
    int length = 0;  ///< 0: nothing to scroll, no thumb
};
/// @p page 0 is a bar without a proportional thumb: it gets the shortest one.
ThumbPlace thin_scroll_thumb(int track_len, int min_len, int range_min, int range_max, unsigned page, int pos);
/// The position a thumb whose start is dragged to @p start stands for.
int thin_scroll_pos_at(int track_len, int min_len, int range_min, int range_max, unsigned page, int start);

} // namespace castlemist::ui
