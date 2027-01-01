/// @file
/// @brief Where a pasted chat link opens (castlemist/ui/link_places.h).

#include "castlemist/ui/link_places.h"

#include "castlemist/ui/shell_collectibles.h"

namespace castlemist::ui::shell {
namespace {
constexpr const char* kDot = " \xC2\xB7 ";
}

std::optional<LinkPlace> place_of_link(const LinkSearch& link) {
    using By = LinkSearch::By;
    if (link.by == By::OtherLink && link.link.ok && link.link.build)
        return LinkPlace{.what = std::string("Build") + (chat::profession_name(link.link.build->profession) ? std::string(" for ") + chat::profession_name(link.link.build->profession) : ""), .build = true};
    if (link.by == By::OtherLink && link.link.ok) return LinkPlace{.what = link.other.empty() ? "Chat link" : link.other + " link"};
    if (link.by != By::Link) return std::nullopt;
    const chat::LinkKind& k = chat::link_kinds()[static_cast<size_t>(link.kind)];
    LinkPlace out;
    out.kind = favorite_kind_of_link(link.kind);
    out.id = favorite_id(link.id);
    out.what = std::string(k.name) + " " + std::to_string(link.id);
    out.type = k.type;
    out.home = favorite_home(out.kind);
    return out;
}

std::string link_line(const LinkSearch& link, const std::string& name) {
    if (link.by == LinkSearch::By::OtherLink && !link.link.ok) return "This is not a chat link that can be read.";
    const auto place = place_of_link(link);
    if (!place) return {};
    return (name.empty() ? std::string() : name + kDot) + place->what + kDot + "Enter opens it in " + (place->build ? "Builds" : favorite_home_name(place->home));
}

} // namespace castlemist::ui::shell
