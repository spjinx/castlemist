/// @file
/// @brief The words favorites keep for the kinds of collectibles (castlemist/ui/shell_collectibles.h).

#include "castlemist/ui/shell_collectibles.h"

namespace castlemist::ui::shell {

const char* collectible_favorite_kind(collect::Kind kind) {
    static constexpr const char* kWords[collect::kKinds] = {"mount-skin", "mini", "novelty", "glider", "outfit"};
    return kWords[static_cast<size_t>(kind)];
}

std::optional<collect::Kind> collectible_of_favorite(const std::string& word) {
    for (size_t k = 0; k < collect::kKinds; ++k)
        if (word == collectible_favorite_kind(static_cast<collect::Kind>(k))) return static_cast<collect::Kind>(k);
    return std::nullopt;
}

} // namespace castlemist::ui::shell
