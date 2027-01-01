/// @file
/// @brief Text on its way into a Slint window: the one place where what the game marks for the
///        eye alone is taken out (core::without_soft_hyphens).
#pragma once

#include "castlemist/core/text.h"

#include <slint.h>

#include <string_view>

namespace castlemist::shell {

/// @p utf8 for a window. Not for what is copied or saved.
inline slint::SharedString shown_text(std::string_view utf8) {
    if (utf8.find("\xC2\xAD") == std::string_view::npos) return slint::SharedString(utf8);
    return slint::SharedString(std::string_view(castlemist::core::without_soft_hyphens(utf8)));
}

} // namespace castlemist::shell
