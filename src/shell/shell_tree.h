/// @file
/// @brief The category tree's rows (ui/shell.slint CategoryTree): only the nodes on
///        show are rows, so a tree of hundreds of size nodes costs what its open part
///        costs.
///
/// The catalogue's nodes are in display order (a node is followed by its children), so
/// the rows are always a sorted run of node ids and a change of what is open is a
/// merge: rows that appear are inserted collapsed and then opened, so their height
/// animates like before; rows that go are closed first and removed once the animation
/// (Theme.expand) is over. UI thread only.

#pragma once

#include <memory>
#include <string>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint (TreeNode)

#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_tree_nav.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;

class TreeRows {
public:
    explicit TreeRows(std::shared_ptr<slint::VectorModel<TreeNode>> model);

    /// A new catalogue: the rows of its nodes open in @p expanded (by node id), at once.
    void reset(std::shared_ptr<const cm::Catalog> cat, const std::vector<bool>& expanded);
    /// What is open changed: merge the rows towards @p expanded, animated.
    void sync(const std::vector<bool>& expanded);

    /// The number of a branch changed (the Favorites): its row again.
    void recount(cm::NodeSpecial special);
    std::function<size_t()> favorites_count;   ///< how many starred files the archive has

    /// The node ids on show, in display order (what the arrow keys walk).
    const std::vector<int>& visible() const { return want_; }

private:
    TreeNode make_row(int id, const std::vector<bool>& expanded, bool shown) const;
    void open_pending();
    void prune();

    std::shared_ptr<slint::VectorModel<TreeNode>> model_;
    std::shared_ptr<const cm::Catalog> cat_;
    std::vector<int> want_;      ///< node ids that should be on show
    std::vector<uint8_t> wanted_;  ///< node id -> in want_
    slint::Timer open_timer_, prune_timer_;
};

// What is open across a reload, and the keys' and chevrons' rules: ui/shell_tree_nav.h.
using cm::initial_expansion;
using cm::open_paths;

class App;
/// CASTLEMIST_SHELL_TOUR_SET=catalogue with CASTLEMIST_SHELL_TOUR=<dir>: screenshots of
/// the category tree (shell_tour_catalogue.cpp); null for any other set.
std::shared_ptr<void> make_catalogue_tour(App& app, const std::string& dir);

} // namespace castlemist::shell
