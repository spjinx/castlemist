/// @file
/// @brief The model of a transformation (castlemist/format/transformations.h): its creature, or
///        a character in the armor it puts on.

#pragma once

#include "castlemist/ui/shell_transformations.h"
#include "detail/collectible_model.h"

#include <optional>
#include <string>

namespace castlemist::ui {

/// One thread at a time. With Ask::map the caller holds the content map.
class TransformationModels {
public:
    shell::TransformationTool::Answer load(Gw2Dat& dat, const shell::TransformationTool::Ask& ask);

private:
    shell::TransformationTool::Answer in_armor(Gw2Dat& dat, const shell::TransformationTool::Ask& ask);

    CollectibleModels creatures_;   ///< a creature loads as a mini of it does
    std::string archive_;   // the path and the state of the file: a key, never opened
    std::optional<composite::Composite> comp_;
    ripper::CharacterComposer composer_;
};

} // namespace castlemist::ui
