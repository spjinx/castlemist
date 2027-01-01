/// @file
/// @brief What the types of the game's content database are called. The one list for the
///        program and the command line.
/// @ingroup format

#pragma once

#include <cstdint>
#include <span>
#include <string>

namespace castlemist::cschema {

struct ContentTypeName {
    uint32_t type;
    const char* name;
    /// True: the game's client, the web API or two findings that do not depend on each
    /// other say so (docs/research/gw2-content-objects.md). False: our best reading, and
    /// every list that shows it says that.
    bool proven;
};

/// All of them, by number. A type that is not here has no name we could support.
std::span<const ContentTypeName> content_type_names();
/// The type's row, else null.
const ContentTypeName* find_content_type_name(uint32_t type);

/// Its name ("Skill"), proven or not, else null.
const char* known_content_type_name(uint32_t type);
/// known_content_type_name, or "Type 87".
std::string content_type_label(uint32_t type);
/// The same, with " (?)" after a name that is not proven: for lists that show it as text.
std::string content_type_text(uint32_t type);

} // namespace castlemist::cschema
