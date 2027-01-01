/// @file
/// @brief The category tree's rows (shell_tree.h).

#include "shell_tree.h"
#include "shown_text.h"

#include <algorithm>
#include <chrono>

namespace castlemist::shell {

using std::chrono::milliseconds;

namespace {

/// Theme.expand (ui/theme.slint) and a frame to spare.
constexpr milliseconds kCollapse{170};

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

} // namespace

TreeRows::TreeRows(std::shared_ptr<slint::VectorModel<TreeNode>> model) : model_(std::move(model)) {}

TreeNode TreeRows::make_row(int id, const std::vector<bool>& expanded, bool shown) const {
    const cm::Node& n = cat_->nodes[static_cast<size_t>(id)];
    TreeNode t{};
    t.id = id;
    t.label = ss(n.label);
    if (n.special == cm::NodeSpecial::Favorites) t.count = ss(cm::format_count(favorites_count ? favorites_count() : 0));
    else t.count = ss(n.special != cm::NodeSpecial::None && !n.count ? std::string() : cm::format_count(n.count));
    t.depth = n.depth;
    t.expandable = n.has_children && id != 0;
    t.expanded = static_cast<size_t>(id) < expanded.size() && expanded[static_cast<size_t>(id)];
    t.shown = shown;
    t.cat = n.tone;
    t.icon = n.icon;
    return t;
}

void TreeRows::reset(std::shared_ptr<const cm::Catalog> cat, const std::vector<bool>& expanded) {
    open_timer_.stop();
    prune_timer_.stop();
    cat_ = std::move(cat);
    want_ = cm::visible_nodes(*cat_, [&](int i) { return static_cast<size_t>(i) < expanded.size() && expanded[i]; });
    wanted_.assign(cat_->nodes.size(), 0);
    std::vector<TreeNode> v;
    v.reserve(want_.size());
    for (int id : want_) {
        wanted_[static_cast<size_t>(id)] = 1;
        v.push_back(make_row(id, expanded, true));
    }
    model_->set_vector(std::move(v));
}

void TreeRows::sync(const std::vector<bool>& expanded) {
    if (!cat_) return;
    want_ = cm::visible_nodes(*cat_, [&](int i) { return static_cast<size_t>(i) < expanded.size() && expanded[i]; });
    wanted_.assign(cat_->nodes.size(), 0);
    for (int id : want_) wanted_[static_cast<size_t>(id)] = 1;

    // Merge: both runs are sorted by node id.
    bool inserted = false, hidden = false;
    size_t row = 0, w = 0;
    while (row < model_->row_count() || w < want_.size()) {
        const int have = row < model_->row_count() ? model_->row_data(row)->id : INT32_MAX;
        const int need = w < want_.size() ? want_[w] : INT32_MAX;
        if (have == need) {
            TreeNode t = *model_->row_data(row);
            const TreeNode fresh = make_row(have, expanded, t.shown);
            if (t.expanded != fresh.expanded) {
                t.expanded = fresh.expanded;
                model_->set_row_data(row, t);
            }
            inserted = inserted || !t.shown;  // a row closing earlier, wanted again
            ++row;
            ++w;
        } else if (have < need) {
            TreeNode t = *model_->row_data(row);
            if (t.shown) {
                t.shown = false;
                model_->set_row_data(row, t);
            }
            hidden = true;
            ++row;
        } else {
            model_->insert(row, make_row(need, expanded, false));
            inserted = true;
            ++row;
            ++w;
        }
    }
    // Open the new rows on the next turn of the loop, once they exist at height 0.
    if (inserted) open_timer_.start(slint::TimerMode::SingleShot, milliseconds(0), [this] { open_pending(); });
    if (hidden) prune_timer_.start(slint::TimerMode::SingleShot, kCollapse, [this] { prune(); });
}

void TreeRows::recount(cm::NodeSpecial special) {
    for (size_t row = 0; cat_ && row < model_->row_count(); ++row) {
        TreeNode t = *model_->row_data(row);
        if (cat_->nodes[static_cast<size_t>(t.id)].special != special) continue;
        const slint::SharedString count = make_row(t.id, {}, t.shown).count;
        if (t.count == count) continue;
        t.count = count;
        model_->set_row_data(row, t);
    }
}

void TreeRows::open_pending() {
    for (size_t row = 0; row < model_->row_count(); ++row) {
        TreeNode t = *model_->row_data(row);
        if (!t.shown && wanted_[static_cast<size_t>(t.id)]) {
            t.shown = true;
            model_->set_row_data(row, t);
        }
    }
}

void TreeRows::prune() {
    for (size_t row = model_->row_count(); row-- > 0;)
        if (!wanted_[static_cast<size_t>(model_->row_data(row)->id)]) model_->erase(row);
}

} // namespace castlemist::shell
