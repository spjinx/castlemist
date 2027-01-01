/// @file
/// @brief The star of the browser shell: beside the opened file's title, on the rows, in their
///        menu and on Ctrl+D; and the "Favorites" branch of the tree (ui/shell_favorites.h).
#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/ui/shell_favorites.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;

class App;

/// The star of any other window: it shows the state of what the window has on show and follows
/// a star that is set elsewhere. One per window; the window's StarButton does the rest.
class StarHook {
public:
    using Thing = std::function<std::optional<cm::FavoriteThing>()>;   ///< what is on show; nothing: no star
    /// @p show gets StarButton.state: 0 nothing to star, 1 off, 2 on.
    StarHook(Thing what, std::function<void(int state)> show);
    ~StarHook();
    StarHook(const StarHook&) = delete;
    StarHook& operator=(const StarHook&) = delete;

    void refresh();         ///< something else is on show
    std::string click();    ///< words for the status line

private:
    Thing what_;
    std::function<void(int)> show_;
    int listener_ = 0;
};

/// The page of a thing in Tools > All about it (one_page_window.cpp). Not every kind has one.
bool has_page(const std::optional<cm::FavoriteThing>& thing);
void open_page_of(const std::optional<cm::FavoriteThing>& thing);

class Stars {
public:
    explicit Stars(App& app);
    ~Stars();

    /// The star beside the title: for a file of the archive only.
    void show_title();
    /// Ctrl+D: the entry the keys are on, else the one on show.
    void toggle_current();

    /// The end of a row's menu, and what was picked there. False: it is not one of these.
    void add_to_menu(HMENU menu, uint32_t base);
    bool picked_in_menu(UINT_PTR id, uint32_t base);

    /// What the list shows while the tree is on Favorites; null on any other branch.
    std::shared_ptr<const std::vector<uint32_t>> listed() const;
    std::string empty_text() const;
    /// The starred things that branch cannot list: "  ·  2 more in Tools > Favorites".
    std::string elsewhere() const;

private:
    bool on_branch() const;
    void toggle(uint32_t base, const std::string& list);
    void changed();

    App& app_;
    int listener_ = 0;
    std::vector<std::string> menu_lists_;   ///< the collections the open menu names
};

} // namespace castlemist::shell
