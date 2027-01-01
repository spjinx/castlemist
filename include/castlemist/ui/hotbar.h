/// @file
/// @brief The hotbar's list of windows, and the way of the arrow keys through the cards of
///        the start page. Pure: no window, no registry (tests/test_shell_ui_windows.cpp).
/// @ingroup ui

#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::ui::shell {

/// Where the hotbar is kept, and which windows there are.
struct HotbarHost {
    std::function<std::string()> read;                 ///< "" when the user never changed it
    std::function<void(const std::string&)> write;
    std::function<bool()> read_shown;                  ///< on when nothing is kept
    std::function<void(bool)> write_shown;
    std::function<bool(std::string_view)> known;       ///< is there a window with this command
};

/// The program's own: kept beside the other window settings (src/ui/hotbar_host.cpp). A test
/// or picture run starts from what a new user has and keeps nothing.
HotbarHost app_hotbar_host();

/// The user's own row of windows, by command.
class Hotbar {
public:
    explicit Hotbar(HotbarHost host);

    /// The windows on it, in order. A kept window this version does not know is left out
    /// here, and stays in the kept list.
    std::vector<std::string> items() const;
    bool has(std::string_view id) const;
    bool add(std::string_view id);       ///< at the end; false: unknown, or on it already
    bool remove(std::string_view id);
    /// Move the window at @p from to where the one at @p to is (places in items()).
    bool move(int from, int to);

    bool shown() const { return shown_; }
    void show(bool on);

    /// What a new user has on it.
    static const std::vector<std::string>& first_items();

private:
    void save() const;

    HotbarHost host_;
    std::vector<std::string> ids_;
    bool shown_ = true;
};

/// A way through cards in groups, each group @p cols cards wide.
enum class GridKey { Left, Right, Up, Down, First, Last };
/// The card one key on from @p at, counted over all groups of @p sizes; -1: up from the top
/// row. Up and down keep the column, or take the last card of a shorter row.
int grid_step(const std::vector<int>& sizes, int at, GridKey key, int cols);

} // namespace castlemist::ui::shell
