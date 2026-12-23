/// @file
/// @brief Keeping a list's selection and view on their entries while its rows
///        change underneath (castlemist::ui::anchor).
/// @ingroup ui
///
/// While a list fills, re-sorts or re-filters, its rows move: rows arrive before the
/// selected one, a sort puts it elsewhere, a filter drops the rows around it. A row
/// number then names another entry. Both lists (the classic MFT ListView and the
/// shell's Slint list) keep two things by *entry* instead:
///
///   - the selection: the selected entry stays selected at its new row, or is no
///     longer selected when it left the list;
///   - the view: when the selected row is on screen, it stays at the same screen
///     offset; otherwise the first entry on screen that is still listed stays where
///     it was. New rows never push the view.
///
/// The view is anchored to what the user sees now, so a list never scrolls against
/// the user: whatever they scrolled to is what is kept. Nothing here selects or opens
/// an entry; the callers move the selection without the side effects of a click.
///
/// Pure: rows are keys (an entry's id), the view is a scroll offset in pixels.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::ui::anchor {

/// No entry selected.
inline constexpr uint32_t kNoKey = 0xffffffffu;

/// Where the view stands: its scroll offset (pixels from the top of the first row),
/// the height of a row and of the viewport.
struct View {
    int64_t scroll = 0;
    int row_h = 1;
    int viewport_h = 0;
};

struct Result {
    int selected_row = -1;   ///< the selected entry's new row, or -1 when it left the list
    int64_t scroll = 0;      ///< the new scroll offset, within the new list's range
    /// How the view was kept: on the selected row, on the first entry on screen that
    /// is still listed, or neither (no row on screen is still listed: the offset is
    /// kept as it was, clamped).
    enum class By { Selection, TopEntry, Offset } by = By::Offset;
};

/// The selection and view after the rows went from @p before to @p after.
/// @p selected is the selected entry's key (kNoKey for none); it need not be in
/// @p before (an entry opened from elsewhere). Keys are unique within a list.
Result reanchor(const std::vector<uint32_t>& before, const std::vector<uint32_t>& after, uint32_t selected,
                const View& view);

/// Whether the rows of search @p now start at the top instead of keeping the view of search
/// @p before: they do when other words were typed. A cleared search keeps the view, so the
/// entry it found stays on screen in the whole list.
bool new_search(const std::string& before, const std::string& now);

/// The scroll offset that keeps the view within a list of @p rows.
int64_t clamp_scroll(int64_t scroll, size_t rows, int row_h, int viewport_h);

} // namespace castlemist::ui::anchor
