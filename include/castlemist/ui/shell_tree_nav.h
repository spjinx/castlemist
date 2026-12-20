/// @file
/// @brief What the category tree's keys, chevrons and reloads do to what is open and
///        what is selected (the shell's CategoryTree, src/shell/shell_tree.h).
///
/// Plain functions of a catalogue, its open nodes (by node id) and the selected node,
/// so the rules are tested without a window: the selection is never left inside a
/// closed branch, the arrow keys walk the rows on show, and a reload keeps what was
/// open without reopening a branch the user closed.

#pragma once

#include <string>
#include <vector>

#include "castlemist/ui/shell_catalog.h"

namespace castlemist::ui::shell {

/// True when @p node is @p ancestor or lies below it.
bool is_within(const Catalog& c, int node, int ancestor);

/// The rows on show: the nodes whose ancestors are all open in @p expanded.
std::vector<int> shown_nodes(const Catalog& c, const std::vector<bool>& expanded);

/// What a tree action changed.
struct TreeStep {
    int select = -1;  ///< the node to select; -1: the selection stays
    int toggled = -1; ///< the node whose open state changed; -1: none
};

/// The chevron of @p id was clicked with @p selected selected: @p id opens or closes
/// in @p expanded. Closing a branch that holds the selection selects the branch, so
/// the list never stays filtered to a node no row shows.
TreeStep toggle_node(const Catalog& c, std::vector<bool>& expanded, int id, int selected);

/// An arrow key on the tree with @p selected selected: @p key -1 up, 1 down (the rows
/// on show), -2 left (close an open node, else go to its parent), 2 right (open a
/// closed node, else go to its first child). A selection that is not on show (it
/// should not be) moves to its nearest shown ancestor first.
TreeStep tree_key(const Catalog& c, std::vector<bool>& expanded, int selected, int key);

/// The paths (Catalog::path_of_node) of the open nodes of @p c.
std::vector<std::string> open_paths(const Catalog& c, const std::vector<bool>& expanded);

/// Which nodes of @p c start open: those whose path is in @p paths, and the ancestors
/// of @p current so the category on show can be seen. With @p first (the first
/// catalogue, no paths yet) the top categories Models and Textures.
std::vector<bool> initial_expansion(const Catalog& c, const std::vector<std::string>& paths, bool first,
                                    int current);

} // namespace castlemist::ui::shell
