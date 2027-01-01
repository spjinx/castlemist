/// @file
/// @brief Where a pasted chat link opens: which window shows the thing it names best.
/// @ingroup ui
///
/// The main search field takes a chat link too. A line under it says what the link is, and Enter opens
/// it (src/shell/search_link.h). A recipe opens in Recipes, an achievement in Achievements, a skill in
/// Skill preview, an outfit in Collectibles and a build in Builds; everything else in All chat links.
#pragma once

#include "castlemist/ui/favorite_things.h"
#include "castlemist/ui/shell_chat_links.h"

#include <cstdint>
#include <optional>
#include <string>

namespace castlemist::ui::shell {

struct LinkPlace {
    FavoriteHome home = FavoriteHome::ChatLinks;
    std::string kind;          ///< as a favorite's (favorite_things.h); "" for a link without a list
    int64_t id = 0;
    std::string what;          ///< "Recipe 6074", "Coins"
    uint32_t type = 0;         ///< content type, to ask for the name; 0: it has none
    bool build = false;        ///< a build: Tools > Builds shows it
};
/// Nothing for a text that is no chat link, or one that does not read.
std::optional<LinkPlace> place_of_link(const LinkSearch& link);

/// The line under the search field: "Gift of Metal · Recipe 6074 · Enter opens it in Recipes".
/// @p name "" while it is not known. "" for a text that is no chat link.
std::string link_line(const LinkSearch& link, const std::string& name);

} // namespace castlemist::ui::shell
