/// @file
/// @brief Text classification shared by the catalogue and web resources.
#pragma once

#include <cstdint>
#include <span>

namespace castlemist::core {

enum class TextKind {
    ActionScript, Css, Documentation, Html, JavaScript, Json, License, Php, Plain, Xml, Count
};

/// Indexed by TextKind. These names are stored in entry_facts.kind.
inline constexpr const char* kTextKinds[] = {
    "actionscript", "css", "documentation", "html", "javascript", "json", "license", "php", "plain", "xml",
};

/// What a "text" payload (valid UTF-8, sniff.h) holds, as one of kTextKinds.
///
/// Decided from the text itself, in this order:
///   - "php": it opens a PHP tag (`<?php`);
///   - "xml": it starts with an XML declaration, or its first tag is not an HTML one
///     and it has no HTML document tags;
///   - "html": a doctype or an `<html>`, `<head>`, `<body>` tag, or markup made of HTML
///     tags;
///   - "json": one object or array, quoted keys, brackets balanced to the end;
///   - "license": the words of a software licence (MIT, BSD, Apache, GPL/LGPL, MPL
///     grants) and no code;
///   - "actionscript": a `package` block with a class, or flash.* imports;
///   - "css": rule blocks of `property: value;` declarations, or at-rules, and no
///     script statements;
///   - "javascript": script statements (function, var/let/const, =>, calls ending in
///     `;`);
///   - "documentation": prose with document structure (Markdown or wiki headings,
///     lists, a README / changelog opening);
///   - "plain": anything else.
/// These are this function's own rules, not a format's: a file is whatever its text
/// reads as, and a short or mixed one can fall to "plain".
TextKind classify_text(std::span<const uint8_t> d);

static_assert(sizeof(kTextKinds) / sizeof(*kTextKinds) == static_cast<int>(TextKind::Count));

} // namespace castlemist::core
