/// @file
/// @brief The text viewer's languages (castlemist/ui/shell_text.h): which language a
///        text reads as, and its coloured spans.
///
/// Small hand-written scanners, one per language, written for this viewer from the
/// languages' public grammars. They colour; they do not validate: a file that is
/// not well formed still gets the colours of what it looks like.

#include "castlemist/ui/shell_text.h"

#include <algorithm>
#include <iterator>

namespace castlemist::ui::shell {
namespace {

using Out = std::vector<TextToken>;

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool is_alnum(char c) { return is_alpha(c) || is_digit(c); }
bool is_ident_start(char c) { return is_alpha(c) || c == '_' || c == '$' || static_cast<unsigned char>(c) >= 0x80; }
bool is_ident(char c) { return is_ident_start(c) || is_digit(c); }
char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

/// Whether @p s holds @p word (lower case) at @p at, whatever its own case.
bool at_ci(std::string_view s, size_t at, std::string_view word) {
    if (at + word.size() > s.size()) return false;
    for (size_t k = 0; k < word.size(); ++k)
        if (lower(s[at + k]) != word[k]) return false;
    return true;
}
size_t find_ci(std::string_view s, std::string_view word, size_t from) {
    for (size_t i = from; i + word.size() <= s.size(); ++i)
        if (at_ci(s, i, word)) return i;
    return std::string_view::npos;
}

/// Collects the spans of one text; `base` is where that text starts in the whole.
struct Sink {
    Out& out;
    size_t base;
    void add(size_t from, size_t to, TextTone tone) {
        if (to > from && tone != TextTone::Plain)
            out.push_back({static_cast<uint32_t>(base + from), static_cast<uint32_t>(to - from), tone});
    }
};

/// The end of the quoted string that opens at @p i: past its closing quote, or the
/// line's end when it never closes (@p multiline: the text's end).
size_t string_end(std::string_view s, size_t i, bool multiline) {
    const char q = s[i];
    for (size_t j = i + 1; j < s.size(); ++j) {
        if (s[j] == '\\') {
            ++j;
            continue;
        }
        if (s[j] == q) return j + 1;
        if (s[j] == '\n' && !multiline) return j;
    }
    return s.size();
}

bool in_list(std::string_view word, const char* const* list, size_t n) {
    for (size_t i = 0; i < n; ++i)
        if (word == list[i]) return true;
    return false;
}

// ----------------------------------------------------- scripts (JS, AS, PHP) --

const char* const kJsWords[] = {
    "async",  "await",  "break",    "case",   "catch",  "class",  "const",      "continue", "debugger", "default",
    "delete", "do",     "else",     "export", "extends", "false", "finally",    "for",      "from",     "function",
    "get",    "if",     "import",   "in",     "instanceof", "let", "new",       "null",     "of",       "return",
    "set",    "static", "super",    "switch", "this",   "throw",  "true",       "try",      "typeof",   "undefined",
    "var",    "void",   "while",    "with",   "yield"};
const char* const kAsWords[] = {
    "as",       "break",    "case",      "catch",   "class",    "const",     "continue",  "default",  "delete",
    "do",       "dynamic",  "each",      "else",    "extends",  "false",     "final",     "finally",  "for",
    "function", "get",      "if",        "implements", "import", "in",       "include",   "instanceof", "interface",
    "internal", "is",       "namespace", "native",  "new",      "null",      "override",  "package",  "private",
    "protected", "public",  "return",    "set",     "static",   "super",     "switch",    "this",     "throw",
    "true",     "try",      "typeof",    "undefined", "use",    "var",       "void",      "while",    "with",
    // The built-in types read as keywords too.
    "Array",    "Boolean",  "Number",    "Object",  "String",   "int",       "uint",      "Void"};
const char* const kPhpWords[] = {
    "abstract", "and",      "array",    "as",        "break",    "case",     "catch",    "class",   "clone",
    "const",    "continue", "declare",  "default",   "die",      "do",       "echo",     "else",    "elseif",
    "empty",    "endfor",   "endforeach", "endif",   "endwhile", "exit",     "extends",  "false",   "final",
    "finally",  "for",      "foreach",  "function",  "global",   "if",       "implements", "include", "include_once",
    "instanceof", "interface", "isset", "list",      "namespace", "new",     "null",     "or",      "print",
    "private",  "protected", "public",  "require",   "require_once", "return", "static", "switch",  "throw",
    "true",     "try",      "unset",    "use",       "var",      "while",    "xor"};

struct Dialect {
    const char* const* words;
    size_t word_count;
    bool hash_comments;   ///< '#' starts a comment (PHP)
    bool dollar_vars;     ///< $name is a variable (PHP); elsewhere '$' is a letter
    bool regex;           ///< /.../ literals (JavaScript, ActionScript)
    bool backtick;        ///< `template` strings (JavaScript)
    bool any_case;        ///< keywords in any case (PHP)
};
const Dialect kJs = {kJsWords, std::size(kJsWords), false, false, true, true, false};
const Dialect kAs = {kAsWords, std::size(kAsWords), false, false, true, false, false};
const Dialect kPhp = {kPhpWords, std::size(kPhpWords), true, true, false, false, true};

void scan_script(std::string_view s, Sink sink, const Dialect& d) {
    // Whether a '/' here would open a regular expression: after an operator, an
    // opening bracket or a keyword, never after a value.
    bool value_before = false;
    size_t regex_fail_line_end = 0;  // a regex lookahead failed on the line ending here
    size_t regex_fail_until = 0;     // and a '/' before this fails without a scan
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        const char c = s[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        if ((c == '/' && i + 1 < n && s[i + 1] == '/') || (d.hash_comments && c == '#')) {
            size_t j = s.find('\n', i);
            if (j == std::string_view::npos) j = n;
            sink.add(i, j, TextTone::Comment);
            i = j;
            continue;
        }
        if (c == '/' && i + 1 < n && s[i + 1] == '*') {
            size_t j = s.find("*/", i + 2);
            j = j == std::string_view::npos ? n : j + 2;
            sink.add(i, j, TextTone::Comment);
            i = j;
            continue;
        }
        if (c == '"' || c == '\'' || (d.backtick && c == '`')) {
            const size_t j = string_end(s, i, c == '`' || d.dollar_vars);
            sink.add(i, j, TextTone::String);
            i = j;
            value_before = true;
            continue;
        }
        if (d.regex && c == '/' && !value_before) {
            // To the closing '/', not counting one inside a [class]; a line's end means
            // it was a division after all.
            //
            // A lookahead that failed from i to its line's end e says how every later
            // '/' k < e ends: past the first bracket after k its scan and i's agree
            // ('[' and ']' set the class state whatever it was), and i's never closed;
            // so k closes only before that bracket, and every '/' between k and it
            // fails too. Later lookaheads on the line stop at a bracket, and none
            // rescans a stretch: linear in the line, where a fresh scan per '/' was
            // quadratic ("/[/[/[..." on one 2M-character line).
            size_t j = i + 1;
            bool closed = false;
            const auto escape = [&](size_t at) { return s[at] == '\\' && at + 1 < n && s[at + 1] != '\n'; };
            if (i < regex_fail_until) {
                // Between this line's failed lookahead and a bracket it has passed.
            } else if (i < regex_fail_line_end) {
                for (; j < regex_fail_line_end; ++j) {
                    if (escape(j)) {
                        ++j;
                        continue;
                    }
                    if (s[j] == '[' || s[j] == ']') break;
                    if (s[j] == '/') {
                        closed = true;
                        break;
                    }
                }
                if (!closed) regex_fail_until = std::min(j, regex_fail_line_end);
            } else {
                bool in_class = false;
                size_t first_bracket = std::string_view::npos;
                for (; j < n && s[j] != '\n'; ++j) {
                    if (escape(j)) {
                        ++j;
                        continue;
                    }
                    if (s[j] == '[' || s[j] == ']') {
                        if (first_bracket == std::string_view::npos) first_bracket = j;
                        in_class = s[j] == '[';
                    } else if (s[j] == '/' && !in_class) {
                        closed = true;
                        break;
                    }
                }
                if (!closed) {
                    regex_fail_line_end = std::min(j, n);
                    regex_fail_until = std::min(first_bracket, regex_fail_line_end);
                }
            }
            if (closed && j > i + 1) {
                ++j;
                while (j < n && is_alpha(s[j])) ++j;  // flags
                sink.add(i, j, TextTone::String);
                i = j;
                value_before = true;
                continue;
            }
        }
        if (is_digit(c) || (c == '.' && i + 1 < n && is_digit(s[i + 1]))) {
            // 12, 1.5e-3, 0x1F, 1_000: an exponent's sign belongs to a decimal number only.
            const bool hex = c == '0' && i + 1 < n && (s[i + 1] == 'x' || s[i + 1] == 'X');
            size_t j = i + 1;
            while (j < n && (is_alnum(s[j]) || s[j] == '.' || s[j] == '_' ||
                             (!hex && (s[j] == '+' || s[j] == '-') && (s[j - 1] == 'e' || s[j - 1] == 'E'))))
                ++j;
            sink.add(i, j, TextTone::Number);
            i = j;
            value_before = true;
            continue;
        }
        if (d.dollar_vars && c == '$' && i + 1 < n && (is_alpha(s[i + 1]) || s[i + 1] == '_')) {
            size_t j = i + 1;
            while (j < n && (is_alnum(s[j]) || s[j] == '_')) ++j;
            sink.add(i, j, TextTone::Variable);
            i = j;
            value_before = true;
            continue;
        }
        if (is_ident_start(c)) {
            size_t j = i + 1;
            while (j < n && is_ident(s[j])) ++j;
            std::string_view word = s.substr(i, j - i);
            std::string folded;
            if (d.any_case) {
                folded.assign(word);
                for (char& ch : folded) ch = lower(ch);
                word = folded;
            }
            if (in_list(word, d.words, d.word_count)) {
                sink.add(i, j, TextTone::Keyword);
                // `this`, `true`, `null`, ... are values; `return`, `typeof`, ... are not.
                value_before = word == "this" || word == "true" || word == "false" || word == "null" ||
                               word == "undefined" || word == "super";
            } else {
                size_t k = j;
                while (k < n && (s[k] == ' ' || s[k] == '\t')) ++k;
                if (k < n && s[k] == '(') sink.add(i, j, TextTone::Name);
                value_before = true;
            }
            i = j;
            continue;
        }
        sink.add(i, i + 1, TextTone::Punct);
        value_before = c == ')' || c == ']' || c == '}';
        ++i;
    }
}

// --------------------------------------------------------------------- CSS --

void scan_css(std::string_view s, Sink sink) {
    // Each open block is either a rule's declarations or a group of rules (@media,
    // @keyframes, ...), whose content is selectors again.
    std::vector<bool> declarations;
    bool value = false;      // inside a declaration's value
    bool group_next = false; // the prelude in hand opens a group
    size_t i = 0;
    const size_t n = s.size();
    const auto in_declarations = [&] { return !declarations.empty() && declarations.back(); };
    while (i < n) {
        const char c = s[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        if (c == '/' && i + 1 < n && s[i + 1] == '*') {
            size_t j = s.find("*/", i + 2);
            j = j == std::string_view::npos ? n : j + 2;
            sink.add(i, j, TextTone::Comment);
            i = j;
            continue;
        }
        if (c == '"' || c == '\'') {
            const size_t j = string_end(s, i, false);
            sink.add(i, j, TextTone::String);
            i = j;
            continue;
        }
        if (c == '{') {
            sink.add(i, i + 1, TextTone::Punct);
            declarations.push_back(!group_next);
            group_next = false;
            value = false;
            ++i;
            continue;
        }
        if (c == '}') {
            sink.add(i, i + 1, TextTone::Punct);
            if (!declarations.empty()) declarations.pop_back();
            value = false;
            group_next = false;
            ++i;
            continue;
        }
        if (c == ';') {
            sink.add(i, i + 1, TextTone::Punct);
            value = false;
            group_next = false;
            ++i;
            continue;
        }
        if (c == '@') {
            size_t j = i + 1;
            while (j < n && (is_alnum(s[j]) || s[j] == '-')) ++j;
            const std::string_view rule = s.substr(i + 1, j - i - 1);
            sink.add(i, j, TextTone::Keyword);
            // Rules whose block holds rules, not declarations.
            group_next = rule == "media" || rule == "supports" || rule == "document" || rule == "layer" ||
                         rule == "container" || rule.find("keyframes") != std::string_view::npos;
            i = j;
            continue;
        }
        if (in_declarations()) {
            if (!value) {
                if (is_alpha(c) || c == '-' || c == '_' || c == '*') {
                    size_t j = i + 1;
                    while (j < n && (is_alnum(s[j]) || s[j] == '-' || s[j] == '_')) ++j;
                    sink.add(i, j, TextTone::Attribute);
                    i = j;
                    continue;
                }
                if (c == ':') value = true;
                sink.add(i, i + 1, TextTone::Punct);
                ++i;
                continue;
            }
            // A value: numbers with their units, colours, !important, url(...).
            if (is_digit(c) || ((c == '.' || c == '-' || c == '+') && i + 1 < n && (is_digit(s[i + 1]) || s[i + 1] == '.'))) {
                size_t j = i + 1;
                while (j < n && (is_alnum(s[j]) || s[j] == '.' || s[j] == '%')) ++j;
                sink.add(i, j, TextTone::Number);
                i = j;
                continue;
            }
            if (c == '#') {
                size_t j = i + 1;
                while (j < n && is_alnum(s[j])) ++j;
                sink.add(i, j, TextTone::Number);
                i = j;
                continue;
            }
            if (c == '!') {
                size_t j = i + 1;
                while (j < n && is_alpha(s[j])) ++j;
                sink.add(i, j, TextTone::Keyword);
                i = j;
                continue;
            }
            if (at_ci(s, i, "url(")) {
                sink.add(i, i + 3, TextTone::Name);
                sink.add(i + 3, i + 4, TextTone::Punct);
                size_t j = i + 4;
                while (j < n && is_space(s[j])) ++j;
                if (j < n && s[j] != '"' && s[j] != '\'') {
                    size_t k = j;
                    while (k < n && s[k] != ')' && s[k] != '\n') ++k;
                    sink.add(j, k, TextTone::String);
                    j = k;
                }
                i = j;
                continue;
            }
            if (is_alpha(c) || c == '-' || c == '_') {
                size_t j = i + 1;
                while (j < n && (is_alnum(s[j]) || s[j] == '-' || s[j] == '_')) ++j;
                // A function's name; a plain word (none, right, solid) stays plain.
                if (j < n && s[j] == '(') sink.add(i, j, TextTone::Name);
                i = j;
                continue;
            }
            sink.add(i, i + 1, TextTone::Punct);
            ++i;
            continue;
        }
        // A selector (or an at-rule's prelude).
        if (is_alnum(c) || c == '.' || c == '#' || c == '*' || c == '-' || c == '_' || c == '%' ||
            static_cast<unsigned char>(c) >= 0x80) {
            size_t j = i + 1;
            while (j < n && (is_alnum(s[j]) || s[j] == '-' || s[j] == '_' || s[j] == '.' || s[j] == '#' || s[j] == '%' ||
                             static_cast<unsigned char>(s[j]) >= 0x80))
                ++j;
            sink.add(i, j, TextTone::Name);
            i = j;
            continue;
        }
        sink.add(i, i + 1, TextTone::Punct);
        ++i;
    }
}

// -------------------------------------------------------------------- JSON --

void scan_json(std::string_view s, Sink sink) {
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        const char c = s[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        if (c == '"') {
            const size_t j = string_end(s, i, false);
            size_t k = j;
            while (k < n && is_space(s[k])) ++k;
            sink.add(i, j, k < n && s[k] == ':' ? TextTone::Attribute : TextTone::String);
            i = j;
            continue;
        }
        if (is_digit(c) || (c == '-' && i + 1 < n && is_digit(s[i + 1]))) {
            size_t j = i + 1;
            while (j < n && (is_digit(s[j]) || s[j] == '.' || s[j] == 'e' || s[j] == 'E' || s[j] == '+' || s[j] == '-')) ++j;
            sink.add(i, j, TextTone::Number);
            i = j;
            continue;
        }
        if (is_alpha(c)) {
            size_t j = i + 1;
            while (j < n && is_alpha(s[j])) ++j;
            const std::string_view word = s.substr(i, j - i);
            if (word == "true" || word == "false" || word == "null") sink.add(i, j, TextTone::Keyword);
            i = j;
            continue;
        }
        if (c == '/' && i + 1 < n && s[i + 1] == '/') {  // not JSON, but found in hand-written files
            size_t j = s.find('\n', i);
            if (j == std::string_view::npos) j = n;
            sink.add(i, j, TextTone::Comment);
            i = j;
            continue;
        }
        if (c == '{' || c == '}' || c == '[' || c == ']' || c == ',' || c == ':') sink.add(i, i + 1, TextTone::Punct);
        ++i;
    }
}

// ------------------------------------------------------------ HTML and XML --

void scan_markup(std::string_view s, Sink sink) {
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        const char c = s[i];
        if (c == '&') {
            // A character reference: &amp; &#160; &#xA0;
            size_t j = i + 1;
            while (j < n && j < i + 12 && (is_alnum(s[j]) || s[j] == '#')) ++j;
            if (j < n && s[j] == ';' && j > i + 1) {
                sink.add(i, j + 1, TextTone::Meta);
                i = j + 1;
            } else {
                ++i;
            }
            continue;
        }
        if (c != '<') {
            ++i;
            continue;
        }
        if (s.compare(i, 4, "<!--") == 0) {
            size_t j = s.find("-->", i + 4);
            j = j == std::string_view::npos ? n : j + 3;
            sink.add(i, j, TextTone::Comment);
            i = j;
            continue;
        }
        if (s.compare(i, 9, "<![CDATA[") == 0) {
            size_t j = s.find("]]>", i + 9);
            const size_t body_end = j == std::string_view::npos ? n : j;
            sink.add(i, i + 9, TextTone::Meta);
            sink.add(i + 9, body_end, TextTone::String);
            if (j != std::string_view::npos) sink.add(j, j + 3, TextTone::Meta);
            i = j == std::string_view::npos ? n : j + 3;
            continue;
        }
        if (at_ci(s, i, "<?php") || s.compare(i, 3, "<?=") == 0) {
            const size_t open = s[i + 2] == '=' ? 3 : 5;
            size_t j = s.find("?>", i + open);
            const size_t body_end = j == std::string_view::npos ? n : j;
            sink.add(i, i + open, TextTone::Meta);
            scan_script(s.substr(i + open, body_end - i - open), Sink{sink.out, sink.base + i + open}, kPhp);
            if (j != std::string_view::npos) sink.add(j, j + 2, TextTone::Meta);
            i = j == std::string_view::npos ? n : j + 2;
            continue;
        }
        if (i + 1 < n && s[i + 1] == '?') {  // <?xml ... ?> and other processing instructions
            size_t j = s.find("?>", i + 2);
            j = j == std::string_view::npos ? n : j + 2;
            sink.add(i, j, TextTone::Meta);
            i = j;
            continue;
        }
        if (i + 1 < n && s[i + 1] == '!') {  // <!DOCTYPE ...>
            size_t j = s.find('>', i + 2);
            j = j == std::string_view::npos ? n : j + 1;
            sink.add(i, j, TextTone::Meta);
            i = j;
            continue;
        }
        const bool closing = i + 1 < n && s[i + 1] == '/';
        const size_t name_at = i + (closing ? 2 : 1);
        if (name_at >= n || !(is_alpha(s[name_at]) || s[name_at] == '_')) {
            ++i;  // a bare '<' in text
            continue;
        }
        sink.add(i, name_at, TextTone::Punct);
        size_t j = name_at;
        while (j < n && (is_alnum(s[j]) || s[j] == ':' || s[j] == '_' || s[j] == '-' || s[j] == '.')) ++j;
        const std::string_view tag = s.substr(name_at, j - name_at);
        sink.add(name_at, j, TextTone::Name);
        // Attributes, to the tag's '>'.
        bool self_closed = false;
        while (j < n && s[j] != '>') {
            if (is_space(s[j])) {
                ++j;
                continue;
            }
            if (s[j] == '/') {
                sink.add(j, j + 1, TextTone::Punct);
                self_closed = true;
                ++j;
                continue;
            }
            if (s[j] == '<') break;  // the tag never closed: let the next one start
            self_closed = false;
            if (s[j] == '=') {
                sink.add(j, j + 1, TextTone::Punct);
                ++j;
                while (j < n && is_space(s[j])) ++j;
                if (j < n && (s[j] == '"' || s[j] == '\'')) {
                    const char q = s[j];
                    size_t k = s.find(q, j + 1);
                    k = k == std::string_view::npos ? n : k + 1;
                    sink.add(j, k, TextTone::String);
                    j = k;
                } else {
                    size_t k = j;
                    while (k < n && !is_space(s[k]) && s[k] != '>') ++k;
                    sink.add(j, k, TextTone::String);
                    j = k;
                }
                continue;
            }
            size_t k = j;
            while (k < n && !is_space(s[k]) && s[k] != '=' && s[k] != '>' && s[k] != '/') ++k;
            if (k == j) ++k;
            sink.add(j, k, TextTone::Attribute);
            j = k;
        }
        if (j < n && s[j] == '>') {
            sink.add(j, j + 1, TextTone::Punct);
            ++j;
        }
        i = j;
        // What a script or a style element holds is its own language.
        const bool script = tag.size() == 6 && at_ci(tag, 0, "script");
        const bool style = tag.size() == 5 && at_ci(tag, 0, "style");
        if (!closing && !self_closed && (script || style)) {
            size_t end = find_ci(s, script ? "</script" : "</style", i);
            if (end == std::string_view::npos) end = n;
            const std::string_view body = s.substr(i, end - i);
            if (script)
                scan_script(body, Sink{sink.out, sink.base + i}, kJs);
            else
                scan_css(body, Sink{sink.out, sink.base + i});
            i = end;
        }
    }
}

} // namespace

const char* text_lang_label(TextLang lang) {
    switch (lang) {
    case TextLang::Css: return "CSS";
    case TextLang::Markup: return "HTML / XML";
    case TextLang::JavaScript: return "JavaScript";
    case TextLang::Json: return "JSON";
    case TextLang::ActionScript: return "ActionScript";
    case TextLang::Php: return "PHP";
    default: return "";
    }
}

std::vector<TextToken> text_highlight(std::string_view text, TextLang lang) {
    std::vector<TextToken> out;
    if (text.size() > 0xFFFFFFF0u) return out;
    const Sink sink{out, 0};
    switch (lang) {
    case TextLang::Css: scan_css(text, sink); break;
    case TextLang::Markup: scan_markup(text, sink); break;
    case TextLang::JavaScript: scan_script(text, sink, kJs); break;
    case TextLang::Json: scan_json(text, sink); break;
    case TextLang::ActionScript: scan_script(text, sink, kAs); break;
    case TextLang::Php:
        // A PHP file is markup around <?php blocks; one with no opening tag is code.
        if (find_ci(text, "<?", 0) != std::string_view::npos)
            scan_markup(text, sink);
        else
            scan_script(text, sink, kPhp);
        break;
    default: break;
    }
    return out;
}

} // namespace castlemist::ui::shell
