/// @file
/// @brief Keeping a list's selection and view on their entries (castlemist/ui/list_anchor.h).

#include "castlemist/ui/list_anchor.h"

#include <algorithm>
#include <unordered_map>

namespace castlemist::ui::anchor {

int64_t clamp_scroll(int64_t scroll, size_t rows, int row_h, int viewport_h) {
    const int64_t content = static_cast<int64_t>(rows) * std::max(1, row_h);
    const int64_t top = std::max<int64_t>(0, content - std::max(0, viewport_h));
    return std::clamp<int64_t>(scroll, 0, top);
}

bool new_search(const std::string& before, const std::string& now) { return !now.empty() && now != before; }

Result reanchor(const std::vector<uint32_t>& before, const std::vector<uint32_t>& after, uint32_t selected,
                const View& view) {
    const int h = std::max(1, view.row_h);
    const int64_t scroll = std::max<int64_t>(0, view.scroll);
    // The rows on screen before (a partly shown row counts), in order.
    const int64_t first = std::min<int64_t>(scroll / h, static_cast<int64_t>(before.size()));
    const int64_t last = std::min<int64_t>((scroll + std::max(0, view.viewport_h) + h - 1) / h, static_cast<int64_t>(before.size()));

    // Only these keys are looked for in the new rows: one pass, whatever its length.
    std::unordered_map<uint32_t, int> wanted;
    wanted.reserve(static_cast<size_t>(last - first) + 1);
    for (int64_t r = first; r < last; ++r) wanted.emplace(before[static_cast<size_t>(r)], -1);
    if (selected != kNoKey) wanted.emplace(selected, -1);
    size_t found = 0;
    for (size_t r = 0; r < after.size() && found < wanted.size(); ++r) {
        auto it = wanted.find(after[r]);
        if (it != wanted.end() && it->second < 0) {
            it->second = static_cast<int>(r);
            ++found;
        }
    }
    auto new_row = [&](uint32_t key) {
        auto it = wanted.find(key);
        return it == wanted.end() ? -1 : it->second;
    };

    Result out;
    out.selected_row = selected == kNoKey ? -1 : new_row(selected);
    out.scroll = scroll;
    out.by = Result::By::Offset;

    // The selected row on screen before, and still listed: it keeps its screen offset.
    int old_sel = -1;
    if (selected != kNoKey)
        for (int64_t r = first; r < last; ++r)
            if (before[static_cast<size_t>(r)] == selected) {
                old_sel = static_cast<int>(r);
                break;
            }
    if (old_sel >= 0 && out.selected_row >= 0) {
        const int64_t offset = static_cast<int64_t>(old_sel) * h - scroll;
        out.scroll = static_cast<int64_t>(out.selected_row) * h - offset;
        out.by = Result::By::Selection;
    } else {
        // Otherwise the first entry on screen that is still listed keeps its offset.
        for (int64_t r = first; r < last; ++r) {
            const int nr = new_row(before[static_cast<size_t>(r)]);
            if (nr < 0) continue;
            out.scroll = static_cast<int64_t>(nr) * h - (r * h - scroll);
            out.by = Result::By::TopEntry;
            break;
        }
    }
    out.scroll = clamp_scroll(out.scroll, after.size(), h, view.viewport_h);
    return out;
}

} // namespace castlemist::ui::anchor
