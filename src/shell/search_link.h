/// @file
/// @brief A chat link in the main search field: the line under the field, and Enter
///        (ui/link_hint.slint over castlemist/ui/link_places.h).
#pragma once

#include "castlemist/ui/one_page.h"
#include "castlemist/ui/shell_chat_links.h"

#include <slint.h>

#include <memory>
#include <string>

namespace castlemist::shell {

class App;

class SearchLink {
public:
    explicit SearchLink(App& app);
    ~SearchLink();
    SearchLink(const SearchLink&) = delete;
    SearchLink& operator=(const SearchLink&) = delete;

    /// The field changed. True: a chat link is in it, so the list is not searched.
    bool on_search(const std::string& typed);

private:
    void show();
    void open();
    castlemist::ui::shell::PageThing page() const;   ///< of the link; none: it has none

    App& app_;
    std::string typed_;
    castlemist::ui::shell::LinkSearch link_;
    slint::Timer name_timer_;      ///< looks for the name that was asked for
    int looks_ = 0;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

} // namespace castlemist::shell
