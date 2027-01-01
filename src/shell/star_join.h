/// @file
/// @brief A window's star: joins ui/star.slint to the favorites (shell_stars.h).
///
/// A window exports the Star global of ui/star.slint and has a TitleStar before the title of what it
/// shows. In C++ it keeps a StarJoin, tells it when something else is on show, and lets it leave when
/// it closes.
#pragma once

#include "shell_stars.h"

#include <slint.h>

#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace castlemist::shell {

/// @p Global: the window's Star, "cmbooks::Star". @p kAbout: the button to the thing's page stands beside it.
template <class Global, bool kAbout = true>
class StarJoin {
public:
    StarJoin() = default;
    ~StarJoin() { leave(); }
    StarJoin(const StarJoin&) = delete;
    StarJoin& operator=(const StarJoin&) = delete;

    /// @p ui is the window's, which outlives this or its leave(). @p say gets the words after a click.
    void join(const Global& ui, StarHook::Thing what, std::function<void(const std::string&)> say) {
        leave();
        if constexpr (kAbout) {
            about_ = [&ui, what] { ui.set_about(has_page(what())); };
            ui.on_about_clicked([here = std::weak_ptr<Look>(look_ = std::make_shared<Look>(what))] {
                slint::invoke_from_event_loop([here] {
                    if (const auto look = here.lock()) open_page_of((*look)());
                });
            });
        }
        hook_ = std::make_shared<StarHook>(std::move(what), [&ui](int state) { ui.set_state(state); });
        // Not inside the click: the list of favorites tells every window.
        ui.on_clicked([hook = std::weak_ptr<StarHook>(hook_), say = std::move(say)] {
            slint::invoke_from_event_loop([hook, say] {
                if (const auto here = hook.lock()) say(here->click());
            });
        });
    }
    /// Something else may be on show. Cheap: also for the same thing again.
    void refresh() {
        if (hook_) hook_->refresh();
        if (about_) about_();
    }
    void leave() {
        hook_.reset();
        look_.reset();
        about_ = nullptr;
    }

private:
    using Look = StarHook::Thing;
    std::function<void()> about_;
    std::shared_ptr<Look> look_;   ///< while the window is there
    std::shared_ptr<StarHook> hook_;
};

} // namespace castlemist::shell
