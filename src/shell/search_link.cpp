/// @file
/// @brief A chat link in the main search field (search_link.h).

#include "search_link.h"

#include "open_thing.h"
#include "shell_app.h"
#include "shown_text.h"
#include "tool_windows.h"

#include "castlemist/ui/link_places.h"
#include "castlemist/ui/one_page.h"

#include <chrono>

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;

SearchLink::SearchLink(App& app) : app_(app) {
    // Not inside the key: opening a window runs messages.
    app_.ui->global<LinkHint>().on_enter([this] {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive_)] {
            if (weak.lock()) open();
        });
    });
    app_.ui->global<LinkHint>().on_about([this] {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive_)] {
            if (!weak.lock()) return;
            if (const cm::PageThing thing = page()) open_one_page_window(thing);
        });
    });
}

SearchLink::~SearchLink() = default;

bool SearchLink::on_search(const std::string& typed) {
    typed_ = typed;
    link_ = cm::parse_link_search(typed);
    using By = cm::LinkSearch::By;
    const bool is = link_.by == By::Link || link_.by == By::OtherLink;
    looks_ = 0;
    name_timer_.stop();
    if (!is) link_ = {};
    show();
    return is;
}

void SearchLink::show() {
    static const cm::ChatLinkTool::Host names = cm::ChatLinkTool::app_host();   // for the names alone
    std::string name;
    const auto place = cm::place_of_link(link_);
    if (place && place->type) {
        const auto id = link_.id;
        const auto known = names.name(place->type, id);
        name = known.value_or(std::string());
        if (!known && !looks_ && !names.dat_path().empty()) {
            names.want_names({{place->type, id}});
            name_timer_.start(slint::TimerMode::Repeated, std::chrono::milliseconds(200), [this] { show(); });
        }
        if (known || ++looks_ > 50) name_timer_.stop();   // it is locked, or needs what is not there
    }
    app_.ui->global<LinkHint>().set_has_page(static_cast<bool>(page()));
    app_.ui->global<LinkHint>().set_text(shown_text(cm::link_line(link_, name)));
}

cm::PageThing SearchLink::page() const {
    const auto place = cm::place_of_link(link_);
    if (!place) return {};
    if (!place->kind.empty()) return cm::page_of(cm::favorite_thing(place->kind.c_str(), place->id, {})).value_or(cm::PageThing{});
    return place->type ? cm::page_of_content(place->type, static_cast<uint32_t>(place->id)) : cm::PageThing{};
}

void SearchLink::open() {
    const auto place = cm::place_of_link(link_);
    if (!place) return;
    if (place->build && take_build_link(typed_)) return;
    std::string why;
    // All chat links takes the link itself: it may have more in it than the thing's number.
    if (place->home == cm::FavoriteHome::ChatLinks) return open_chat_link(typed_);
    open_thing(app_, cm::favorite_thing(place->kind.c_str(), place->id, {}), 0, why);
}

} // namespace castlemist::shell
