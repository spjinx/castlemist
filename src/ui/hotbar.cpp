/// @file
/// @brief The hotbar's list and the arrow keys of the start page (castlemist/ui/hotbar.h).

#include "castlemist/ui/hotbar.h"

#include <algorithm>
#include <utility>

namespace castlemist::ui::shell {
namespace {

// What is kept for a hotbar the user emptied: "" means it was never changed.
constexpr std::string_view kEmpty = "-";

std::vector<std::string> split(const std::string& s) {
    std::vector<std::string> out;
    size_t at = 0;
    while (at <= s.size()) {
        const size_t end = std::min(s.find(' ', at), s.size());
        std::string id = s.substr(at, end - at);
        if (!id.empty() && id != kEmpty && std::find(out.begin(), out.end(), id) == out.end()) out.push_back(std::move(id));
        at = end + 1;
    }
    return out;
}

} // namespace

const std::vector<std::string>& Hotbar::first_items() {
    static const std::vector<std::string> first = {"tools.character-editor", "tools.map-window", "tools.collectibles",
                                                   "tools.favorites"};
    return first;
}

Hotbar::Hotbar(HotbarHost host) : host_(std::move(host)) {
    const std::string kept = host_.read ? host_.read() : std::string();
    ids_ = kept.empty() ? first_items() : split(kept);
    shown_ = !host_.read_shown || host_.read_shown();
}

std::vector<std::string> Hotbar::items() const {
    std::vector<std::string> out;
    for (const std::string& id : ids_)
        if (!host_.known || host_.known(id)) out.push_back(id);
    return out;
}

bool Hotbar::has(std::string_view id) const { return std::find(ids_.begin(), ids_.end(), id) != ids_.end(); }

bool Hotbar::add(std::string_view id) {
    if (id.empty() || has(id) || (host_.known && !host_.known(id))) return false;
    ids_.emplace_back(id);
    save();
    return true;
}

bool Hotbar::remove(std::string_view id) {
    const auto it = std::find(ids_.begin(), ids_.end(), id);
    if (it == ids_.end()) return false;
    ids_.erase(it);
    save();
    return true;
}

bool Hotbar::move(int from, int to) {
    const std::vector<std::string> seen = items();
    const int n = static_cast<int>(seen.size());
    if (from < 0 || to < 0 || from >= n || to >= n || from == to) return false;
    // By the window at the target, so kept windows that are not known stay where they are.
    ids_.erase(std::find(ids_.begin(), ids_.end(), seen[from]));
    auto at = std::find(ids_.begin(), ids_.end(), seen[to]);
    if (to > from) ++at;
    ids_.insert(at, seen[from]);
    save();
    return true;
}

void Hotbar::show(bool on) {
    if (on == shown_) return;
    shown_ = on;
    if (host_.write_shown) host_.write_shown(on);
}

void Hotbar::save() const {
    if (!host_.write) return;
    std::string kept;
    for (const std::string& id : ids_) kept += (kept.empty() ? "" : " ") + id;
    host_.write(kept.empty() ? std::string(kEmpty) : kept);
}

int grid_step(const std::vector<int>& sizes, int at, GridKey key, int cols) {
    int total = 0;
    for (int n : sizes) total += n;
    if (total <= 0) return -1;
    cols = std::max(cols, 1);
    at = std::clamp(at, 0, total - 1);
    if (key == GridKey::First) return 0;
    if (key == GridKey::Last) return total - 1;
    if (key == GridKey::Left) return std::max(at - 1, 0);
    if (key == GridKey::Right) return std::min(at + 1, total - 1);

    int g = 0, start = 0;   // the group it is in
    while (at >= start + sizes[g]) start += sizes[g++];
    const int in = at - start, col = in % cols, row = in / cols;
    if (key == GridKey::Down) {
        const int last_row = (sizes[g] - 1) / cols;
        if (row < last_row) return start + std::min(in + cols, sizes[g] - 1);
        start += sizes[g++];
        while (g < static_cast<int>(sizes.size()) && sizes[g] <= 0) ++g;
        if (g >= static_cast<int>(sizes.size())) return at;   // the bottom row
        return start + std::min(col, sizes[g] - 1);
    }
    if (row > 0) return at - cols;
    do {
        if (g == 0) return -1;
        start -= sizes[--g];
    } while (sizes[g] <= 0);
    const int above = (sizes[g] - 1) / cols * cols;   // the first card of its last row
    return start + std::min(above + col, sizes[g] - 1);
}

} // namespace castlemist::ui::shell
