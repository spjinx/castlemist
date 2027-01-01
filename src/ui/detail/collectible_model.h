/// @file
/// @brief The model of a collectible (castlemist/format/collectibles.h) as the game shows it: a
///        file with the dyes the object names, a mini dressed from its look, an outfit on a body.

#pragma once

#include "castlemist/ripper/assemble.h"
#include "castlemist/ui/shell_collectibles.h"

#include <optional>
#include <string>

namespace castlemist::ui {

/// Keeps what every dressed one needs. One thread at a time. With Ask::map the caller holds
/// the content map.
class CollectibleModels {
public:
    shell::CollectibleTool::Answer load(Gw2Dat& dat, const shell::CollectibleTool::Ask& ask);

private:
    shell::CollectibleTool::Answer dressed(Gw2Dat& dat, const shell::CollectibleTool::Ask& ask);

    std::string archive_;   // the path and the state of the file: a key, never opened
    std::optional<composite::Composite> comp_;
    ripper::CharacterComposer composer_;
};

} // namespace castlemist::ui
