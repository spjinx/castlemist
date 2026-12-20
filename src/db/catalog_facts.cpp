/// @file
/// @brief Implementation of the catalogue's byte readers (catalog_facts.h).
///
/// What the text rules were checked against: the 2,694 text entries of the 2026-12-17
/// archive (tests/test_catalog_facts_dat.cpp prints the census).

#include "castlemist/db/catalog_facts.h"

#include <algorithm>
#include <cstring>
#include <string_view>

namespace castlemist::db {
namespace {

struct Bytes {
    std::span<const uint8_t> d;
    size_t size() const { return d.size(); }
    bool has(size_t off, size_t n) const { return off <= d.size() && n <= d.size() - off; }
    bool eq(size_t off, const char* m, size_t n) const { return has(off, n) && std::memcmp(d.data() + off, m, n) == 0; }
    uint32_t u16le(size_t p) const { return has(p, 2) ? uint32_t(d[p] | (d[p + 1] << 8)) : 0; }
    uint32_t u24le(size_t p) const { return has(p, 3) ? uint32_t(d[p] | (d[p + 1] << 8) | (d[p + 2] << 16)) : 0; }
    uint32_t u32le(size_t p) const { return has(p, 4) ? u24le(p) | (uint32_t(d[p + 3]) << 24) : 0; }
    uint32_t u16be(size_t p) const { return has(p, 2) ? uint32_t((d[p] << 8) | d[p + 1]) : 0; }
    uint32_t u32be(size_t p) const { return has(p, 4) ? (u16be(p) << 16) | u16be(p + 2) : 0; }
};

ImageSize jpeg_size(const Bytes& b) {
    // Segments after SOI: FF, marker, big-endian length that counts itself. A frame
    // header is {precision u8, height u16, width u16}. Stop at the scan: the frame
    // header comes before it.
    size_t p = 2;
    for (int guard = 0; guard < 4096 && b.has(p, 4); ++guard) {
        if (b.d[p] != 0xFF) return {};
        const uint8_t m = b.d[p + 1];
        if (m == 0xFF) { ++p; continue; }  // fill bytes
        if (m == 0xD8 || (m >= 0xD0 && m <= 0xD7) || m == 0x01) { p += 2; continue; }  // no length
        if (m == 0xDA || m == 0xD9) return {};
        const uint32_t len = b.u16be(p + 2);
        if (len < 2 || !b.has(p + 2, len)) return {};
        // A frame header is at least {length, precision, height, width, component count}:
        // 8 bytes. A shorter one has no size, whatever bytes follow it.
        if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC)
            return len >= 8 ? ImageSize{b.u16be(p + 7), b.u16be(p + 5)} : ImageSize{};
        p += 2 + len;
    }
    return {};
}

ImageSize webp_size(const Bytes& b) {
    // RIFF size "WEBP", then chunks {fourcc, u32 size, payload}; the first one says
    // which kind of file it is.
    if (!b.eq(0, "RIFF", 4) || !b.eq(8, "WEBP", 4) || !b.has(12, 8)) return {};
    const size_t at = 20;
    // What is read lies inside the first chunk, as its size declares, and in the data.
    const uint32_t chunk = b.u32le(16);
    auto inside = [&](size_t n) { return chunk >= n && b.has(at, n); };
    if (b.eq(12, "VP8X", 4))  // flags u8, 3 reserved, canvas width - 1 and height - 1 (24 bits each)
        return inside(10) ? ImageSize{b.u24le(at + 4) + 1, b.u24le(at + 7) + 1} : ImageSize{};
    if (b.eq(12, "VP8 ", 4))  // 3-byte frame tag, start code 9D 01 2A, 14-bit width and height
        return inside(10) && b.d[at + 3] == 0x9D && b.d[at + 4] == 0x01 && b.d[at + 5] == 0x2A
                   ? ImageSize{b.u16le(at + 6) & 0x3FFF, b.u16le(at + 8) & 0x3FFF}
                   : ImageSize{};
    if (b.eq(12, "VP8L", 4)) {  // signature 2F, then 14 bits width - 1, 14 bits height - 1
        if (!inside(5) || b.d[at] != 0x2F) return {};
        const uint32_t v = b.u32le(at + 1);
        return {(v & 0x3FFF) + 1, ((v >> 14) & 0x3FFF) + 1};
    }
    return {};
}

// ---- text

using sv = std::string_view;

char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; }

/// Case-insensitive find of an ASCII needle (given in lower case).
size_t ifind(sv hay, sv needle, size_t from = 0) {
    if (needle.empty() || hay.size() < needle.size()) return sv::npos;
    const auto it = std::search(hay.begin() + std::min(from, hay.size()), hay.end(), needle.begin(), needle.end(),
                                [](char a, char b) { return lower(a) == b; });
    return it == hay.end() ? sv::npos : size_t(it - hay.begin());
}
bool ihas(sv hay, sv needle) { return ifind(hay, needle) != sv::npos; }
bool istarts(sv hay, sv needle) {
    return hay.size() >= needle.size() && ifind(hay.substr(0, needle.size()), needle) == 0;
}
size_t count(sv hay, sv needle) {
    size_t n = 0;
    for (size_t p = hay.find(needle); p != sv::npos; p = hay.find(needle, p + needle.size())) ++n;
    return n;
}
bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f'; }
bool is_word(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

/// @p word as a whole word (not inside an identifier), case-sensitive.
size_t count_word(sv hay, sv word) {
    size_t n = 0;
    for (size_t p = hay.find(word); p != sv::npos; p = hay.find(word, p + 1)) {
        const bool left = p == 0 || !is_word(hay[p - 1]);
        const bool right = p + word.size() >= hay.size() || !is_word(hay[p + word.size()]);
        if (left && right) ++n;
    }
    return n;
}

/// The text with its /* */ and // comments blanked, so a licence header does not
/// decide what the code under it is. Strings are left alone (a URL's "//" inside a
/// quoted string is kept by checking the character before it).
std::string without_comments(sv t) {
    std::string out(t);
    for (size_t i = 0; i + 1 < out.size(); ++i) {
        if (out[i] == '/' && out[i + 1] == '*') {
            const size_t end = out.find("*/", i + 2);
            const size_t stop = end == std::string::npos ? out.size() : end + 2;
            std::fill(out.begin() + i, out.begin() + stop, ' ');
            i = stop ? stop - 1 : 0;
        } else if (out[i] == '/' && out[i + 1] == '/' && (i == 0 || out[i - 1] != ':')) {
            size_t end = out.find('\n', i);
            if (end == std::string::npos) end = out.size();
            std::fill(out.begin() + i, out.begin() + end, ' ');
            i = end ? end - 1 : 0;
        }
    }
    return out;
}

/// One JSON value from the start to the end of @p t: an object or an array, strings
/// closed, brackets balanced, nothing after it. Not a validator: enough to tell data
/// from script.
bool looks_like_json(sv t) {
    if (t.size() < 2 || (t.front() != '{' && t.front() != '[')) return false;
    const bool object = t.front() == '{';
    if (t.back() != (object ? '}' : ']')) return false;

    auto next = [&](size_t i) {
        while (i < t.size() && is_space(t[i])) ++i;
        return i;
    };
    size_t first = next(1);
    if (first == t.size() - 1) return true;
    if (object) {
        // A quoted first key followed by a colon distinguishes an object from a block.
        if (t[first++] != '"') return false;
        for (; first < t.size() && t[first] != '"'; ++first)
            if (t[first] == '\\') ++first;
        first = next(first + 1);
        if (first >= t.size() || t[first] != ':') return false;
        first = next(first + 1);
        if (first >= t.size() - 1) return false;
    }
    if (sv("{[\"-0123456789tfn").find(t[first]) == sv::npos) return false;
    if (!object && ((t[first] == 't' && t.substr(first, 4) != "true") ||
                    (t[first] == 'f' && t.substr(first, 5) != "false") ||
                    (t[first] == 'n' && t.substr(first, 4) != "null"))) return false;

    const size_t last = t.find_last_not_of(" \t\r\n\f", t.size() - 2);
    const bool nested_object = object && (t[first] == '{' || t[first] == '[') &&
                               (t[last] == '}' || t[last] == ']');
    std::string stack;
    bool in_string = false;
    bool unescaped_quote = false;
    for (size_t i = 0; i < t.size(); ++i) {
        const char c = t[i];
        if (in_string) {
            if (c == '\\') ++i;
            else if (c == '"') {
                const size_t after = next(i + 1);
                in_string = after < t.size() && (is_word(t[after]) || t[after] == '>' || t[after] == '<');
                unescaped_quote |= in_string;
            }
            continue;
        }
        if (c == '"') in_string = true;
        else if (c == '{' || c == '[') stack.push_back(c);
        else if (c == '}' || c == ']') {
            if (stack.empty() || stack.back() != (c == '}' ? '{' : '[')) break;
            stack.pop_back();
            if (stack.empty()) return i + 1 == t.size();
        } else if (c == ';' || c == '=' || c == '(') {
            if (stack.size() == 1) return false;
            break;
        }
    }
    // The archive has nested JSON objects whose unescaped quotes expose punctuation
    // in descriptions. Use the object framing as a type hint after detecting that defect.
    return nested_object && unescaped_quote;
}

/// The name of the first tag of @p t that is an element ("div" for "<div class=..."),
/// in lower case; "" when the text does not open with markup.
std::string first_tag(sv t) {
    size_t p = 0;
    while (p < t.size()) {
        while (p < t.size() && is_space(t[p])) ++p;
        if (p >= t.size() || t[p] != '<') return {};
        if (t.compare(p, 4, "<!--") == 0) {
            const size_t end = t.find("-->", p + 4);
            if (end == sv::npos) return {};
            p = end + 3;
            continue;
        }
        if (p + 1 < t.size() && (t[p + 1] == '?' || t[p + 1] == '!')) {
            const size_t end = t.find('>', p);
            if (end == sv::npos) return {};
            p = end + 1;
            continue;
        }
        std::string name;
        for (size_t i = p + 1; i < t.size() && (is_word(t[i]) || t[i] == ':' || t[i] == '-'); ++i) name += lower(t[i]);
        return name;
    }
    return {};
}

bool is_html_tag(sv name) {
    static constexpr sv tags[] = {
        "a", "b", "body", "br", "button", "center", "div", "em", "font", "footer", "form", "h1", "h2", "h3",
        "h4", "h5", "h6", "head", "header", "hr", "html", "i", "iframe", "img", "input", "label", "li", "link",
        "meta", "nav", "noscript", "ol", "option", "p", "pre", "script", "section", "select", "small", "span",
        "strong", "style", "table", "tbody", "td", "textarea", "th", "thead", "title", "tr", "u", "ul",
    };
    return std::find(std::begin(tags), std::end(tags), name) != std::end(tags);
}

/// Words that grant or restate a software licence.
bool has_license_words(sv t) {
    static constexpr sv phrases[] = {
        "permission is hereby granted",
        "redistribution and use in source and binary forms",
        "gnu general public license",
        "gnu lesser general public license",
        "apache license",
        "mozilla public license",
        "licensed under the",
        "this software is provided",
        "the software is provided \"as is\"",
    };
    for (sv p : phrases)
        if (ihas(t, p)) return true;
    return false;
}

/// How much of @p code (comments removed) reads as script statements.
size_t script_score(sv code) {
    return count_word(code, "function") + count_word(code, "var") + count_word(code, "return") +
           count_word(code, "let") + count_word(code, "const") + count(code, "=>") + count(code, "===") +
           count(code, ");") + count_word(code, "typeof") + count_word(code, "new");
}

/// Rule blocks of declarations: "{ name: value; ... }" with no statement inside.
size_t css_score(sv code) {
    size_t rules = 0;
    for (size_t open = code.find('{'); open != sv::npos; open = code.find('{', open + 1)) {
        const size_t close = code.find_first_of("{}", open + 1);
        if (close == sv::npos) break;
        if (code[close] == '{') continue;  // a nested block (@media): its inner rules count
        // A rule has a selector, which does not end in an operator: "x = {", "f({",
        // "return {" open script objects, and a brace at the very start opens data.
        const size_t before = open == 0 ? sv::npos : code.find_last_not_of(" \t\r\n\f", open - 1);
        if (before == sv::npos) continue;
        const char p = code[before];
        if (p == '=' || p == '(' || p == ',' || p == ':' || p == '[' || p == '?' ||
            (before >= 5 && code.substr(before - 5, 6) == "return"))
            continue;
        const sv body = code.substr(open + 1, close - open - 1);
        const size_t colon = body.find(':');
        const bool empty = std::all_of(body.begin(), body.end(), is_space);
        if (empty || (colon != sv::npos && body.find('(') == sv::npos) ||
            (colon != sv::npos && body.find('=') == sv::npos && body.find("function") == sv::npos))
            ++rules;
    }
    return rules;
}

/// @p t without the four bytes some text entries carry after their text: when the last
/// four bytes hold a control character or are not UTF-8, they are no part of it.
sv without_trailer(sv t) {
    if (t.size() < 8) return t;
    const size_t tail = t.size() - 4;
    bool bad = false;
    for (size_t i = tail; i < t.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(t[i]);
        if ((c < 0x20 && c != '\t' && c != '\r' && c != '\n') || c == 0x7F) bad = true;
    }
    // UTF-8 from the character boundary at or before the tail.
    size_t i = tail;
    while (i > tail - 3 && (static_cast<unsigned char>(t[i]) & 0xC0) == 0x80) --i;
    while (!bad && i < t.size()) {
        const unsigned char c = static_cast<unsigned char>(t[i]);
        const size_t n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
        if (n == 0 || i + n > t.size()) {
            bad = true;
            break;
        }
        for (size_t k = 1; k < n; ++k)
            if ((static_cast<unsigned char>(t[i + k]) & 0xC0) != 0x80) bad = true;
        i += n;
    }
    return bad ? t.substr(0, tail) : t;
}

/// Prose rather than code: fewer than three braces or semicolons per thousand bytes.
bool reads_as_prose(sv t) { return (count(t, "{") + count(t, ";")) * 1000 < 3 * t.size() + 1000; }

/// A Markdown document: a setext heading (a line of text over a line of three or more
/// '=' or '-') or an ATX heading ("# Title") within its first kilobyte.
bool reads_as_markdown(sv t) {
    const sv head = t.substr(0, std::min<size_t>(t.size(), 1024));
    sv prev;
    for (size_t p = 0; p < head.size();) {
        size_t e = head.find('\n', p);
        if (e == sv::npos) e = head.size();
        sv line = head.substr(p, e - p);
        while (!line.empty() && is_space(line.back())) line.remove_suffix(1);
        if (line.size() >= 2 && line[0] == '#' && (line[1] == ' ' || (line[1] == '#' && line.size() > 2)))
            return reads_as_prose(t);
        const bool rule = line.size() >= 3 && (line.find_first_not_of('=') == sv::npos ||
                                                line.find_first_not_of('-') == sv::npos);
        // An opening Setext title is enough even when a short changelog quotes code.
        if (rule && !prev.empty() && prev.find_first_not_of("=- ") != sv::npos)
            return p == head.find('\n') + 1 || reads_as_prose(t);
        prev = line;
        p = e + 1;
    }
    return false;
}

} // namespace

ImageSize image_size(const std::string& type, std::span<const uint8_t> d) {
    const Bytes b{d};
    ImageSize s;
    if (type == "dds") {
        // DDS_HEADER follows the magic whole: dwSize 124, then dwFlags, dwHeight, dwWidth.
        if (b.eq(0, "DDS ", 4) && b.has(0, 4 + 124) && b.u32le(4) == 124) s = {b.u32le(16), b.u32le(12)};
    } else if (type == "png") {
        // The first chunk is IHDR, its length 13: width, height and five one-byte fields.
        if (b.eq(0, "\x89PNG\r\n\x1a\n", 8) && b.u32be(8) == 13 && b.eq(12, "IHDR", 4) && b.has(16, 13))
            s = {b.u32be(16), b.u32be(20)};
    } else if (type == "jpeg") {
        if (b.has(0, 2) && d[0] == 0xFF && d[1] == 0xD8) s = jpeg_size(b);
    } else if (type == "webp") {
        s = webp_size(b);
    }
    return s.known() ? s : ImageSize{};
}

const char* language_code(int language) {
    switch (language) {
    case 0: return "en";
    case 1: return "ko";
    case 2: return "fr";
    case 3: return "de";
    case 4: return "es";
    case 5: return "zh";
    default: return "";
    }
}

const char* text_kind(std::span<const uint8_t> d) {
    sv t = without_trailer(sv(reinterpret_cast<const char*>(d.data()), d.size()));
    if (t.size() >= 3 && t.compare(0, 3, "\xEF\xBB\xBF") == 0) t.remove_prefix(3);
    while (!t.empty() && is_space(t.front())) t.remove_prefix(1);
    while (!t.empty() && is_space(t.back())) t.remove_suffix(1);
    if (t.empty()) return "plain";

    if (istarts(t, "<?php") || ihas(t.substr(0, std::min<size_t>(t.size(), 4096)), "<?php")) return "php";
    if (istarts(t, "<?xml")) {
        // An XHTML page declares itself XML first.
        return ihas(t.substr(0, std::min<size_t>(t.size(), 2048)), "<html") ? "html" : "xml";
    }
    if (istarts(t, "<!doctype html") || istarts(t, "<html")) return "html";
    if (t.front() == '<') {
        const std::string tag = first_tag(t);
        if (!tag.empty()) {
            if (is_html_tag(tag) || ihas(t, "<html") || ihas(t, "<body") || ihas(t, "<div")) return "html";
            if (t.back() == '>') return "xml";
        }
    }
    if (looks_like_json(t)) return "json";

    const std::string code_owned = without_comments(t);
    const sv code(code_owned);
    const bool any_code = std::any_of(code.begin(), code.end(), [](char c) { return !is_space(c); });
    // Calls ending a statement count for script, but not when deciding against CSS, whose
    // declarations end the same way ("url(a.png);").
    const size_t calls = count(code, ");");
    const size_t script = script_score(code), core = script - std::min(script, calls);
    const size_t css = css_score(code);
    if (!any_code) return has_license_words(t) ? "license" : "plain";

    // An ActionScript file opens with its package block.
    const sv opening = code.substr(code.find_first_not_of(" \t\r\n\f"));
    if (istarts(opening, "package") && opening.size() > 7 && (is_space(opening[7]) || opening[7] == '{') &&
        (count_word(code, "class") || ihas(code, "import flash.")))
        return "actionscript";
    // Licence texts and Markdown documents are prose: their words can look like script.
    if (has_license_words(t) && reads_as_prose(t)) return "license";
    if (reads_as_markdown(t)) return "documentation";

    const bool at_rule = istarts(opening, "@charset") || ihas(code, "@media") || ihas(code, "@font-face") ||
                         ihas(code, "@import") || ihas(code, "@keyframes");
    if (css > 0 && (css >= core || at_rule) && count_word(code, "function") == 0) return "css";
    if (script > 0) return "javascript";
    if (css > 0) return "css";

    // Markup inside other text (a template fragment, a page without its doctype).
    if (ihas(t, "</div>") || ihas(t, "</span>") || ihas(t, "</p>") || ihas(t, "</a>") || ihas(t, "</script>")) return "html";

    // Prose with document structure.
    size_t headings = 0, bullets = 0, lines = 0;
    for (size_t p = 0; p < t.size();) {
        size_t e = t.find('\n', p);
        if (e == sv::npos) e = t.size();
        sv line = t.substr(p, e - p);
        while (!line.empty() && is_space(line.back())) line.remove_suffix(1);
        ++lines;
        if (!line.empty()) {
            if (line.front() == '#' || (line.size() >= 3 && (line.find_first_not_of('=') == sv::npos ||
                                                             line.find_first_not_of('-') == sv::npos)))
                ++headings;
            size_t i = 0;
            while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
            if (i + 1 < line.size() && (line[i] == '-' || line[i] == '*') && line[i + 1] == ' ') ++bullets;
        }
        p = e + 1;
    }
    if (headings > 0 || bullets >= 3 || istarts(t, "readme") || istarts(t, "changelog") || istarts(t, "release notes"))
        return "documentation";
    if (has_license_words(t)) return "license";
    return "plain";
}

} // namespace castlemist::db
