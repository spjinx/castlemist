/// @file
/// @brief Implementation of the category tree's navigation rules (shell_tree_nav.h).

#include "castlemist/ui/shell_tree_nav.h"

#include <algorithm>
#include <set>

namespace castlemist::ui::shell {
namespace {

bool valid(const Catalog& c, int node) { return node >= 0 && static_cast<size_t>(node) < c.nodes.size(); }

/// @p node, or its nearest ancestor whose ancestors are all open (0, All, at worst).
int nearest_shown(const Catalog& c, const std::vector<bool>& expanded, int node) {
    if (!valid(c, node)) return 0;
    int shown = node;
    for (int p = c.nodes[static_cast<size_t>(node)].parent; p > 0; p = c.nodes[static_cast<size_t>(p)].parent)
        if (static_cast<size_t>(p) >= expanded.size() || !expanded[static_cast<size_t>(p)]) shown = p;
    return shown;
}

} // namespace

bool is_within(const Catalog& c, int node, int ancestor) {
    if (!valid(c, node) || !valid(c, ancestor)) return false;
    for (int n = node; n > 0; n = c.nodes[static_cast<size_t>(n)].parent)
        if (n == ancestor) return true;
    return node == ancestor;
}

std::vector<int> shown_nodes(const Catalog& c, const std::vector<bool>& expanded) {
    return visible_nodes(c, [&](int n) { return static_cast<size_t>(n) < expanded.size() && expanded[static_cast<size_t>(n)]; });
}

TreeStep toggle_node(const Catalog& c, std::vector<bool>& expanded, int id, int selected) {
    TreeStep s;
    if (!valid(c, id) || static_cast<size_t>(id) >= expanded.size()) return s;
    expanded[static_cast<size_t>(id)] = !expanded[static_cast<size_t>(id)];
    s.toggled = id;
    if (!expanded[static_cast<size_t>(id)] && selected != id && is_within(c, selected, id)) s.select = id;
    return s;
}

TreeStep tree_key(const Catalog& c, std::vector<bool>& expanded, int selected, int key) {
    TreeStep s;
    if (c.nodes.empty()) return s;
    int cur = nearest_shown(c, expanded, selected);
    const Node& at = c.nodes[static_cast<size_t>(cur)];
    const bool can_open = cur != 0 && at.has_children && static_cast<size_t>(cur) < expanded.size();
    if (key == -1 || key == 1) {
        const std::vector<int> shown = shown_nodes(c, expanded);
        const auto it = std::find(shown.begin(), shown.end(), cur);
        const long pos = it == shown.end() ? 0 : static_cast<long>(it - shown.begin()) + key;
        if (pos >= 0 && pos < static_cast<long>(shown.size())) cur = shown[static_cast<size_t>(pos)];
    } else if (key == -2) {
        if (can_open && expanded[static_cast<size_t>(cur)]) {
            expanded[static_cast<size_t>(cur)] = false;
            s.toggled = cur;
        } else if (at.parent > 0) {
            cur = at.parent;
        }
    } else if (key == 2) {
        if (can_open && !expanded[static_cast<size_t>(cur)]) {
            expanded[static_cast<size_t>(cur)] = true;
            s.toggled = cur;
        } else if (can_open && static_cast<size_t>(cur) + 1 < c.nodes.size()) {
            cur = cur + 1;  // a node is followed by its first child
        }
    }
    if (cur != selected) s.select = cur;
    return s;
}

std::vector<std::string> open_paths(const Catalog& c, const std::vector<bool>& expanded) {
    std::vector<std::string> out;
    for (size_t i = 0; i < expanded.size() && i < c.nodes.size(); ++i)
        if (expanded[i]) out.push_back(c.path_of_node(static_cast<int>(i)));
    return out;
}

std::vector<bool> initial_expansion(const Catalog& c, const std::vector<std::string>& paths, bool first,
                                    int current) {
    std::vector<bool> open(c.nodes.size(), false);
    if (first) {
        for (size_t i = 0; i < c.nodes.size(); ++i)
            if (c.nodes[i].depth == 0 && (c.nodes[i].label == "Models" || c.nodes[i].label == "Textures"))
                open[i] = true;
    } else {
        const std::set<std::string> want(paths.begin(), paths.end());
        for (size_t i = 0; i < c.nodes.size(); ++i)
            if (c.nodes[i].has_children && want.count(c.path_of_node(static_cast<int>(i)))) open[i] = true;
    }
    if (valid(c, current))
        for (int p = c.nodes[static_cast<size_t>(current)].parent; p > 0; p = c.nodes[static_cast<size_t>(p)].parent)
            open[static_cast<size_t>(p)] = true;
    return open;
}

} // namespace castlemist::ui::shell
