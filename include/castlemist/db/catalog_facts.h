/// @file
/// @brief What the index records about an entry so the browser can file it without
///        reading it again: the pure byte readers behind the `entry_facts` table.
///
/// sniff.h says what a payload is ("text", "png"). These say which kind of it: the
/// dimensions an image's own header gives, and what a text file holds. Each is a pure function of the bytes, so the index
/// builder (through the clue reader, index_builder.h), the tests and a real-data census
/// all run exactly this code. None decodes pixels or strings.
///
/// The kinds stored in `entry_facts.kind` (index_builder.h lists every writer):
///   - text: one of kTextKinds;
///   - the rest are written above this layer (castlemist::extract::read_index_clues).

#pragma once

#include <cstdint>
#include <span>
#include <string>

namespace castlemist::db {

/// An image's size from its header; 0x0 when the header does not give one.
struct ImageSize {
    uint32_t width = 0, height = 0;
    bool known() const { return width != 0 && height != 0; }
};

/// The size in the header of a "dds", "png", "jpeg" or "webp" payload (sniff.h types):
///   - DDS: dwHeight / dwWidth of the 124-byte DDS_HEADER;
///   - PNG: the IHDR chunk, which the format puts first;
///   - JPEG: the first frame header (SOF0-SOF15, but DHT, JPG and DAC) of the segment chain;
///   - WebP: the VP8X canvas, or the VP8 / VP8L frame when it is the first chunk.
/// Any other type, a truncated header or a zero dimension: 0x0.
ImageSize image_size(const std::string& type, std::span<const uint8_t> d);

/// The code of a GameLanguage (core/packfile.h language_name()) as the catalogue files
/// string tables by it: "en", "ko", "fr", "de", "es", "zh" for 0-5; "" for anything else.
const char* language_code(int language);

/// The kinds text_kind() tells apart.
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
const char* text_kind(std::span<const uint8_t> d);

} // namespace castlemist::db
