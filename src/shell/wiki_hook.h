/// @file
/// @brief A window's Wiki button: joins ui/wiki.slint to the lookup (castlemist/ui/wiki_pages.h).
///
/// A window exports the Wiki global of ui/wiki.slint, has a WikiButton beside the buttons of its
/// details and a WikiTip as its last child. In C++ it keeps a WikiHook, tells it what is picked, and
/// lets it leave when it closes.
#pragma once

#include "castlemist/ui/wiki_pages.h"

#include <slint.h>

#include <chrono>
#include <string_view>

namespace castlemist::shell {

/// Turns the lookup on while it has something to do. UI thread only.
inline void wake_wiki() {
    // Never destroyed: it may outlive Slint at the program's end.
    static slint::Timer& timer = *new slint::Timer;
    if (timer.running() || !castlemist::ui::shell::wiki_pages().busy()) return;
    timer.start(slint::TimerMode::Repeated, std::chrono::milliseconds(100), [] {
        auto& pages = castlemist::ui::shell::wiki_pages();
        pages.tick();
        if (!pages.busy()) timer.stop();
    });
}

/// @p Global: the window's Wiki, "cmbooks::Wiki".
template <class Global>
class WikiHook {
public:
    WikiHook() = default;
    ~WikiHook() { leave(); }
    WikiHook(const WikiHook&) = delete;
    WikiHook& operator=(const WikiHook&) = delete;

    /// @p ui is the window's, which outlives this or its leave().
    void join(const Global& ui) {
        leave();
        ui_ = &ui;
        place_ = castlemist::ui::shell::wiki_pages().join([this] { show(); });
        // Not inside the click: opening a page runs messages.
        ui.on_open([place = place_] {
            slint::invoke_from_event_loop([place] { castlemist::ui::shell::wiki_pages().open(place); });
        });
    }
    /// What the window shows now; WikiThing{} for nothing. Cheap: also for the same thing again.
    void pick(const castlemist::ui::shell::WikiThing& thing) {
        if (!place_) return;
        castlemist::ui::shell::wiki_pages().pick(place_, thing);
        wake_wiki();
    }
    void leave() {
        if (place_) castlemist::ui::shell::wiki_pages().leave(place_);
        place_ = 0;
        ui_ = nullptr;
    }

private:
    void show() {
        const std::string name = castlemist::ui::shell::wiki_page_name(castlemist::ui::shell::wiki_pages().page(place_));
        if (name.empty()) ui_->set_pointed(false);
        ui_->set_page(slint::SharedString(std::string_view(name)));
    }

    const Global* ui_ = nullptr;
    int place_ = 0;
};

} // namespace castlemist::shell
