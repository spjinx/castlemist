/// @file
/// @brief The text viewer's languages (castlemist/ui/shell_text.h): the coloured spans
///        of a text read as each of them.
///
/// Small hand-written scanners, one per language, written for this viewer from the
/// languages' public grammars. They colour; they do not validate: a file that is
/// not well formed still gets the colours of what it looks like.
///
/// Every scanner reads the whole text once, front to back, so a comment or a string that
/// runs over many lines is right on each of them. Each stays linear in the text whatever
/// it holds: a look ahead is bounded, or remembered, or skips what it read.

#include "castlemist/ui/shell_text.h"

#include <algorithm>
#include <iterator>

namespace castlemist::ui::shell {
namespace {

using Out = std::vector<TextToken>;
constexpr size_t npos = std::string_view::npos;

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
bool is_blank(char c) { return c == ' ' || c == '\t'; }
bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_upper(char c) { return c >= 'A' && c <= 'Z'; }
bool is_alpha(char c) { return (c >= 'a' && c <= 'z') || is_upper(c); }
bool is_alnum(char c) { return is_alpha(c) || is_digit(c); }
bool is_ident_start(char c) { return is_alpha(c) || c == '_' || c == '$' || static_cast<unsigned char>(c) >= 0x80; }
bool is_ident(char c) { return is_ident_start(c) || is_digit(c); }
char lower(char c) { return is_upper(c) ? static_cast<char>(c + 32) : c; }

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
    return npos;
}
/// The first character at or after @p i that is not white space (the end: s.size()).
size_t skip_space(std::string_view s, size_t i) {
    while (i < s.size() && is_space(s[i])) ++i;
    return i;
}

/// Collects the spans of one text; `base` is where that text starts in the whole.
struct Sink {
    Out& out;
    size_t base;
    void add(size_t from, size_t to, TextTone tone) {
        if (to <= from || tone == TextTone::Plain) return;
        const uint32_t start = static_cast<uint32_t>(base + from), length = static_cast<uint32_t>(to - from);
        // Punctuation in a row ("});") is one span: half the spans of a minified script.
        if (tone == TextTone::Punct && !out.empty() && out.back().tone == tone &&
            out.back().start + out.back().length == start) {
            out.back().length += length;
            return;
        }
        out.push_back({start, length, tone});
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
    "abstract", "and",      "array",    "as",        "break",    "callable", "case",     "catch",   "class",
    "clone",    "const",    "continue", "declare",   "default",  "die",      "do",       "echo",    "else",
    "elseif",   "empty",    "endfor",   "endforeach", "endif",   "endswitch", "endwhile", "enum",   "exit",
    "extends",  "false",    "final",    "finally",   "fn",       "for",      "foreach",  "function", "global",
    "goto",     "if",       "implements", "include", "include_once", "instanceof", "insteadof", "interface", "isset",
    "list",     "match",    "namespace", "new",      "null",     "or",       "parent",   "print",   "private",
    "protected", "public",  "readonly", "require",   "require_once", "return", "self",   "static",  "switch",
    "throw",    "trait",    "true",     "try",       "unset",    "use",      "var",      "while",   "xor",
    "yield"};
/// Words that are keywords in one place and ordinary names everywhere else.
const char* const kSoftWords[] = {"as", "async", "dynamic", "each", "enum", "from", "get", "include", "is", "match",
                                  "namespace", "native", "of", "set", "use"};
constexpr size_t kLongestWord = 12;   // "include_once", "require_once"

struct Dialect {
    const char* const* words;
    size_t word_count;
    bool php;     ///< '#' comments, $variables, heredocs, keywords in any case; a string may hold line ends
    bool regex;   ///< /.../ literals and object keys (JavaScript, ActionScript)
    bool backtick;        ///< `template` strings (JavaScript)
};
const Dialect kJs = {kJsWords, std::size(kJsWords), false, true, true};
const Dialect kAs = {kAsWords, std::size(kAsWords), false, true, false};
const Dialect kPhp = {kPhpWords, std::size(kPhpWords), true, false, false};

/// A PHP string that reads $names inside it: the names are variables, the rest string.
void add_php_string(std::string_view s, size_t from, size_t to, Sink& sink) {
    size_t run = from;
    for (size_t i = from; i < to; ++i) {
        if (s[i] == '\\') {
            ++i;
            continue;
        }
        if (s[i] != '$' || i + 1 >= to || !(is_alpha(s[i + 1]) || s[i + 1] == '_')) continue;
        size_t j = i + 1;
        while (j < to && (is_alnum(s[j]) || s[j] == '_')) ++j;
        sink.add(run, i, TextTone::String);
        sink.add(i, j, TextTone::Variable);
        run = j;
        i = j - 1;
    }
    sink.add(run, to, TextTone::String);
}

/// The end of the heredoc that opens at @p i ("<<<NAME" and a line's end, up to the line
/// that starts with NAME), or @p i when none opens there. @p raw: <<<'NAME', no variables.
size_t heredoc_end(std::string_view s, size_t i, bool& raw) {
    if (s.compare(i, 3, "<<<") != 0) return i;
    const size_t n = s.size();
    size_t j = i + 3;
    while (j < n && is_blank(s[j])) ++j;
    const char quote = j < n && (s[j] == '\'' || s[j] == '"') ? s[j] : '\0';
    if (quote) ++j;
    const size_t name_at = j;
    while (j < n && (is_alnum(s[j]) || s[j] == '_')) ++j;
    const std::string_view name = s.substr(name_at, j - name_at);
    if (name.empty() || is_digit(name[0])) return i;
    if (quote && (j >= n || s[j++] != quote)) return i;
    if (j < n && s[j] != '\n') return i;
    raw = quote == '\'';
    for (size_t at = s.find(name, j); at != npos; at = s.find(name, at + 1)) {
        const size_t end = at + name.size();
        if (end < n && (is_alnum(s[end]) || s[end] == '_')) continue;
        size_t k = at;
        while (k > j && is_blank(s[k - 1])) --k;
        if (k > j && s[k - 1] == '\n') return end;
    }
    return n;
}

/// Colours @p s from @p i on. @p region: the PHP of a page, which ends at its "?>"; the
/// result is where that is (the text's end when it never comes).
size_t scan_script(std::string_view s, Sink sink, const Dialect& d, size_t i = 0, bool region = false) {
    const size_t n = s.size();
    // Whether a '/' here would open a regular expression: after an operator, an
    // opening bracket or a keyword, never after a value.
    bool value_before = false;
    size_t regex_fail_line_end = 0;  // a regex lookahead failed on the line ending here
    size_t regex_fail_until = 0;     // and a '/' before this fails without a scan
    // The brackets open here: '{' '(' '[', 'b' a block's brace (after a ')'), '$' the
    // "${" of a template string, whose '}' goes back into the string.
    std::vector<char> open;
    char prev = '\0';                // the last character of the last token
    bool member = false;             // that token was a '.', "->" or "::": a name follows
    const auto value = [&](bool is_value) {
        value_before = is_value;
        prev = 'a';
        member = false;
    };
    // An object's key stands after its '{' or a ',' and before a ':'.
    const auto is_key = [&](size_t after) {
        if (!d.regex || open.empty() || open.back() != '{' || (prev != '{' && prev != ',')) return false;
        after = skip_space(s, after);
        return after < n && s[after] == ':' && !(after + 1 < n && s[after + 1] == ':');
    };
    // A template string from its text at j on, to its end or its next "${"; the span
    // starts at from (the opening '`', or j again after a "${...}").
    const auto template_text = [&](size_t from, size_t j) {
        for (; j < n; ++j) {
            if (s[j] == '\\') {
                ++j;
                continue;
            }
            if (s[j] == '`') {
                sink.add(from, j + 1, TextTone::String);
                value(true);
                return j + 1;
            }
            if (s[j] == '$' && j + 1 < n && s[j + 1] == '{') {
                sink.add(from, j, TextTone::String);
                sink.add(j, j + 2, TextTone::Meta);
                open.push_back('$');
                value(false);
                return j + 2;
            }
        }
        sink.add(from, n, TextTone::String);
        return n;
    };
    if (i == 0 && s.substr(0, 2) == "#!") {   // the "#!/usr/bin/env node" line
        i = std::min(s.find('\n'), n);
        sink.add(0, i, TextTone::Comment);
    }
    while (i < n) {
        const char c = s[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        if (region && c == '?' && i + 1 < n && s[i + 1] == '>') return i;
        if ((c == '/' && i + 1 < n && s[i + 1] == '/') || (d.php && c == '#' && !(i + 1 < n && s[i + 1] == '['))) {
            size_t j = std::min(s.find('\n', i), n);
            // A page's PHP ends inside a line comment too.
            if (const size_t stop = region ? s.substr(i, j - i).find("?>") : npos; stop != npos) j = i + stop;
            sink.add(i, j, TextTone::Comment);
            i = j;
            continue;
        }
        if (c == '/' && i + 1 < n && s[i + 1] == '*') {
            size_t j = s.find("*/", i + 2);
            j = j == npos ? n : j + 2;
            sink.add(i, j, TextTone::Comment);
            i = j;
            continue;
        }
        if (d.backtick && c == '`') {
            i = template_text(i, i + 1);
            continue;
        }
        if (c == '"' || c == '\'') {
            const size_t j = string_end(s, i, d.php);
            if (d.php && c == '"')
                add_php_string(s, i, j, sink);
            else
                sink.add(i, j, is_key(j) ? TextTone::Attribute : TextTone::String);
            i = j;
            value(true);
            continue;
        }
        if (d.php && c == '<') {
            bool raw = false;
            const size_t j = heredoc_end(s, i, raw);
            if (j > i) {
                if (raw)
                    sink.add(i, j, TextTone::String);
                else
                    add_php_string(s, i, j, sink);
                i = j;
                value(true);
                continue;
            }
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
                value(true);
                continue;
            }
        }
        if (is_digit(c) || (c == '.' && i + 1 < n && is_digit(s[i + 1]))) {
            // 12, 1.5e-3, 0x1F, 1_000: an exponent's sign belongs to a decimal number
            // only, and the dot of "5..toFixed" or "1.toString" to what follows.
            const bool hex = c == '0' && i + 1 < n && (s[i + 1] == 'x' || s[i + 1] == 'X');
            size_t j = i + 1;
            while (j < n && (is_alnum(s[j]) || s[j] == '_' || (s[j] == '.' && j + 1 < n && is_digit(s[j + 1])) ||
                             (!hex && (s[j] == '+' || s[j] == '-') && (s[j - 1] == 'e' || s[j - 1] == 'E'))))
                ++j;
            sink.add(i, j, TextTone::Number);
            i = j;
            value(true);
            continue;
        }
        if (d.php && c == '$' && i + 1 < n && (is_alpha(s[i + 1]) || s[i + 1] == '_')) {
            size_t j = i + 1;
            while (j < n && (is_alnum(s[j]) || s[j] == '_')) ++j;
            sink.add(i, j, TextTone::Variable);
            i = j;
            value(true);
            continue;
        }
        if (is_ident_start(c)) {
            size_t j = i + 1;
            while (j < n && is_ident(s[j])) ++j;
            std::string_view word = s.substr(i, j - i);
            char folded[kLongestWord];
            if (d.php && word.size() <= kLongestWord) {
                std::transform(word.begin(), word.end(), folded, lower);
                word = {folded, word.size()};
            }
            size_t k = j;
            while (k < n && is_blank(s[k])) ++k;
            const char next = k < n ? s[k] : '\0';
            bool keyword = !member && word.size() <= kLongestWord && in_list(word, d.words, d.word_count);
            if (is_key(j)) {
                sink.add(i, j, TextTone::Attribute);
                keyword = false;
            } else {
                // "get", "of", "from": keywords only where a name, a string or a bracket
                // of their own follows ("get size()", "import x from 'y'").
                if (keyword && in_list(word, kSoftWords, std::size(kSoftWords)))
                    keyword = is_ident_start(next) || next == '"' || next == '\'' || next == '[' || next == '{' || next == '*' ||
                              (next == '(' && word != "get" && word != "set" && word != "of" && word != "from" && word != "is");
                if (keyword)
                    sink.add(i, j, TextTone::Keyword);
                else if (next == '(')
                    sink.add(i, j, TextTone::Name);
            }
            // `this`, `true`, `null`, ... are values; `return`, `typeof`, ... are not.
            value(!keyword || word == "this" || word == "true" || word == "false" || word == "null" || word == "undefined" ||
                  word == "super");
            i = j;
            continue;
        }
        if (c == '{') {
            open.push_back(prev == ')' ? 'b' : '{');
        } else if (c == '(' || c == '[') {
            open.push_back(c);
        } else if (c == ')' || c == ']') {
            if (!open.empty() && open.back() == (c == ')' ? '(' : '[')) open.pop_back();
        } else if (c == '}') {
            // A bracket left open inside the braces ends with them.
            while (!open.empty() && (open.back() == '(' || open.back() == '[')) open.pop_back();
            const char was = open.empty() ? '\0' : open.back();
            if (was) open.pop_back();
            if (was == '$') {
                sink.add(i, i + 1, TextTone::Meta);
                i = template_text(i + 1, i + 1);   // the string goes on
                continue;
            }
        }
        sink.add(i, i + 1, TextTone::Punct);
        const bool twice = i > 0 && s[i - 1] == c;
        // "i++ / 2" divides; "a + /b/" does not.
        if (!((c == '+' || c == '-') && twice && value_before)) {
            const bool sign = (c == '+' || c == '-') && i + 1 < n && s[i + 1] == c;
            if (!sign) value_before = c == ')' || c == ']' || c == '}';
        }
        member = d.php ? (c == '>' && i > 0 && s[i - 1] == '-') || (c == ':' && twice)
                       : c == '.' && !twice && !(i + 1 < n && s[i + 1] == '.');
        prev = c;
        ++i;
    }
    return n;
}

// --------------------------------------------------------------------- CSS --

void scan_css(std::string_view s, Sink sink) {
    // Each open block is either a rule's declarations or a group of rules (@media,
    // @keyframes, ...), whose content is selectors again.
    std::vector<bool> declarations;
    bool value = false;       // inside a declaration's value
    bool prelude = false;     // between an at-rule's name and its block or ';'
    bool names = false;       // that prelude names something (@keyframes blink)
    bool group_next = false;  // and opens a group
    bool started = false;     // inside a statement of a declaration block
    bool nested = false;      // which is a rule of its own ("&:hover { ... }")
    int bracket = 0;          // in a selector's "[name=value]": 1 at the name, 2 past the '='
    size_t delimiter = 0;     // the next '{', '}' or ';' from here, kept while it is ahead
    size_t i = 0;
    const size_t n = s.size();
    const auto in_declarations = [&] { return !declarations.empty() && declarations.back(); };
    const auto word_end = [&](size_t j) {
        while (j < n && (is_alnum(s[j]) || s[j] == '-' || s[j] == '_' || static_cast<unsigned char>(s[j]) >= 0x80)) ++j;
        return j;
    };
    const auto next_statement = [&] { value = prelude = names = group_next = started = nested = false; bracket = 0; };
    while (i < n) {
        const char c = s[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        if (c == '/' && i + 1 < n && s[i + 1] == '*') {
            size_t j = s.find("*/", i + 2);
            j = j == npos ? n : j + 2;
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
        if (c == '{' || c == '}' || c == ';') {
            sink.add(i, i + 1, TextTone::Punct);
            if (c == '{')
                declarations.push_back(!group_next || in_declarations());
            else if (c == '}' && !declarations.empty())
                declarations.pop_back();
            next_statement();
            ++i;
            continue;
        }
        if (c == '@') {
            const size_t j = word_end(i + 1);
            const std::string_view rule = s.substr(i + 1, j - i - 1);
            sink.add(i, j, TextTone::Keyword);
            // Rules whose block holds rules, not declarations.
            names = rule.find("keyframes") != npos;
            group_next = names || rule == "media" || rule == "supports" || rule == "document" || rule == "layer" ||
                         rule == "container" || rule == "scope" || rule == "starting-style";
            prelude = true;
            i = j;
            continue;
        }
        if (in_declarations() && !prelude && !started) {
            started = true;
            if (delimiter < i) {   // not one in a string or a comment
                delimiter = i;
                while (delimiter < n && s[delimiter] != '{' && s[delimiter] != '}' && s[delimiter] != ';') {
                    if (s[delimiter] == '"' || s[delimiter] == '\'') {
                        delimiter = string_end(s, delimiter, false);
                    } else if (s.compare(delimiter, 2, "/*") == 0) {
                        const size_t end = s.find("*/", delimiter + 2);
                        delimiter = end == npos ? n : end + 2;
                    } else {
                        ++delimiter;
                    }
                }
            }
            nested = delimiter < n && s[delimiter] == '{' && s.compare(i, 2, "--") != 0;
        }
        if (prelude || (in_declarations() && !nested)) {
            if (!prelude && !value) {
                if (is_alpha(c) || c == '-' || c == '_' || c == '*') {
                    const size_t j = word_end(i + 1);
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
            if (is_digit(c) || ((c == '.' || c == '-' || c == '+') && i + 1 < n &&
                                (is_digit(s[i + 1]) || (s[i + 1] == '.' && i + 2 < n && is_digit(s[i + 2]))))) {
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
                size_t j = skip_space(s, i + 4);
                if (j < n && s[j] != '"' && s[j] != '\'') {
                    size_t k = j;
                    while (k < n && s[k] != ')' && s[k] != '\n') ++k;
                    sink.add(j, k, TextTone::String);
                    j = k;
                }
                i = j;
                continue;
            }
            const size_t j = word_end(i);
            if (j > i) {
                // A function's name; a plain word (none, right, solid) stays plain. In a
                // prelude also a feature ("(min-width: 1px)"), "and", an animation's name.
                const std::string_view word = s.substr(i, j - i);
                if (prelude && names)
                    sink.add(i, j, TextTone::Name);
                else if (prelude && (word == "and" || word == "or" || word == "not" || word == "only"))
                    sink.add(i, j, TextTone::Keyword);
                else if (j < n && s[j] == '(')
                    sink.add(i, j, TextTone::Name);
                else if (prelude && j < n && s[j] == ':')
                    sink.add(i, j, TextTone::Attribute);
                i = j;
                continue;
            }
            sink.add(i, i + 1, TextTone::Punct);
            ++i;
            continue;
        }
        // A selector.
        const auto in_selector = [&](char x) {
            return is_alnum(x) || x == '.' || x == '#' || x == '-' || x == '_' || x == '%' || static_cast<unsigned char>(x) >= 0x80;
        };
        if (in_selector(c) || c == '*') {
            size_t j = i + 1;
            while (j < n && in_selector(s[j])) ++j;
            sink.add(i, j, bracket == 1 ? TextTone::Attribute : bracket == 2 ? TextTone::String : TextTone::Name);
            i = j;
            continue;
        }
        if (c == '[') bracket = 1;
        if (c == '=' && bracket) bracket = 2;
        if (c == ']') bracket = 0;
        sink.add(i, i + 1, TextTone::Punct);
        ++i;
    }
}

// -------------------------------------------------------------------- JSON --

/// Whether the '"' at @p at ends the value it stands in. Real files hold strings with
/// line ends and unescaped quotes (YUI's API data, base 700: descriptions full of code),
/// so what follows the quote must be what follows a value: a closing bracket, or a comma
/// and the next key (in an object) or value (in a list).
/// @p open: the brackets open here. @p doubtful: the string already ran over a line's end
/// or a quote, so the brackets that follow must also close the ones that are open.
bool json_value_ends(std::string_view s, size_t at, const std::vector<char>& open, bool doubtful) {
    const size_t n = s.size();
    const auto comment = [&](size_t k) {
        return !doubtful && s[k] == '/' && k + 1 < n && (s[k + 1] == '/' || s[k + 1] == '*');
    };
    size_t k = skip_space(s, at + 1);
    size_t depth = open.size();
    const auto object = [&] { return depth == 0 || open[depth - 1] == '{'; };
    for (int closed = 0; k < n && (s[k] == '}' || s[k] == ']'); ++closed) {
        if (doubtful && (depth == 0 || (s[k] == '}') != object())) return false;
        if (closed == 3) return true;
        if (depth > 0) --depth;
        k = skip_space(s, k + 1);
        if (!doubtful) return k >= n || comment(k) || std::string_view(",}]{[").find(s[k]) != npos;
    }
    if (k >= n || comment(k)) return true;
    // Between whole documents in one text ("a" "b"), and before a comma on the string's own
    // line, there is nothing to doubt, whatever loose thing comes next (a bare key, NaN).
    if (!doubtful && (open.empty() || s[k] == ',')) return true;
    if (s[k] != ',') return false;
    k = skip_space(s, k + 1);
    if (k >= n || s[k] == '}' || s[k] == ']' || comment(k)) return true;
    if (!object()) return std::string_view("\"{[-0123456789tfn").find(s[k]) != npos;
    if (s[k] != '"') return false;
    constexpr size_t kLongestKey = 256;
    for (size_t j = k + 1; j < std::min(n, k + kLongestKey); ++j) {
        if (s[j] == '\\') {
            ++j;
        } else if (s[j] == '\n') {
            return false;
        } else if (s[j] == '"') {
            j = skip_space(s, j + 1);
            return j >= n || s[j] == ':';
        }
    }
    return true;
}

void scan_json(std::string_view s, Sink sink) {
    std::vector<char> open;     // the '{' and '[' open here
    bool after_colon = false;   // what comes next is a key's value
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        const char c = s[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        if (c == '"') {
            const bool object = open.empty() || open.back() == '{';
            const auto closing = [&](size_t from) {   // the next quote no '\' escapes
                while (from < n && s[from] != '"') from += s[from] == '\\' ? 2 : 1;
                return std::min(from, n);
            };
            size_t j = closing(i + 1);
            bool key = false;
            if (object && !after_colon) {
                const size_t k = skip_space(s, std::min(j + 1, n));
                key = k < n && s[k] == ':';
            }
            if (!key) {
                bool doubtful = s.substr(i, j - i).find('\n') != npos;
                while (j < n && !json_value_ends(s, j, open, doubtful)) {
                    j = closing(j + 1);
                    doubtful = true;
                }
            }
            j = std::min(j + 1, n);
            sink.add(i, j, key ? TextTone::Attribute : TextTone::String);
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
        // Comments are not JSON, but found in hand-written files.
        if (c == '/' && i + 1 < n && (s[i + 1] == '/' || s[i + 1] == '*')) {
            const bool block = s[i + 1] == '*';
            size_t j = s.find(block ? "*/" : "\n", i + 2);
            j = j == npos ? n : j + (block ? 2 : 0);
            sink.add(i, j, TextTone::Comment);
            i = j;
            continue;
        }
        if (c == '{' || c == '[') open.push_back(c);
        if ((c == '}' || c == ']') && !open.empty()) open.pop_back();
        after_colon = c == ':';
        if (c == '{' || c == '}' || c == '[' || c == ']' || c == ',' || c == ':') sink.add(i, i + 1, TextTone::Punct);
        ++i;
    }
}

// ------------------------------------------------------------ HTML and XML --

/// @p inner: this is the markup a <script type="text/x-template"> holds. One level only,
/// so a chain of such tags cannot nest the calls. @p html: false for XML, where a <style>
/// or a <script> may be any element: it is code only when no tag comes first in it.
void scan_markup(std::string_view s, Sink sink, bool inner = false, bool html = true) {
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
            j = j == npos ? n : j + 3;
            sink.add(i, j, TextTone::Comment);
            i = j;
            continue;
        }
        if (s.compare(i, 9, "<![CDATA[") == 0) {
            const size_t j = s.find("]]>", i + 9);
            const size_t body_end = std::min(j, n);
            sink.add(i, i + 9, TextTone::Meta);
            sink.add(i + 9, body_end, TextTone::String);
            if (j != npos) sink.add(j, j + 3, TextTone::Meta);
            i = j == npos ? n : j + 3;
            continue;
        }
        if (i + 1 < n && s[i + 1] == '?') {  // <?xml ... ?> and other processing instructions
            size_t j = s.find("?>", i + 2);
            j = j == npos ? n : j + 2;
            sink.add(i, j, TextTone::Meta);
            i = j;
            continue;
        }
        if (i + 1 < n && s[i + 1] == '!') {  // <!DOCTYPE ...>
            size_t j = s.find('>', i + 2);
            j = j == npos ? n : j + 1;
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
        std::string_view attribute, type;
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
                j = skip_space(s, j + 1);
                size_t k = j;
                if (j < n && (s[j] == '"' || s[j] == '\'')) {
                    k = s.find(s[j], j + 1);
                    // A quote that never closes ends with its tag or its line, not with
                    // the text (at most twice in a text: no later quote is like it).
                    k = k == npos ? std::min(s.find_first_of(">\n", j), n) : k + 1;
                } else {
                    while (k < n && !is_space(s[k]) && s[k] != '>') ++k;
                }
                sink.add(j, k, TextTone::String);
                if (attribute.size() == 4 && at_ci(attribute, 0, "type")) type = s.substr(j, k - j);
                j = k;
                continue;
            }
            size_t k = j;
            while (k < n && !is_space(s[k]) && s[k] != '=' && s[k] != '>' && s[k] != '/') ++k;
            if (k == j) ++k;
            sink.add(j, k, TextTone::Attribute);
            attribute = s.substr(j, k - j);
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
        if (closing || self_closed || !(script || style)) continue;
        if (const size_t first = html ? npos : skip_space(s, i); first < n && s[first] == '<') continue;
        const size_t end = std::min(find_ci(s, script ? "</script" : "</style", i), n);
        const std::string_view body = s.substr(i, end - i);
        const Sink body_sink{sink.out, sink.base + i};
        const auto typed = [&](std::string_view word) { return find_ci(type, word, 0) != npos; };
        if (style)
            scan_css(body, body_sink);
        else if (typed("json") || typed("importmap"))
            scan_json(body, body_sink);
        else if (type.size() <= 2 || typed("javascript") || typed("ecmascript") || typed("module") || typed("babel") ||
                 typed("jsx"))
            scan_script(body, body_sink, kJs);
        else if (!inner)
            scan_markup(body, body_sink, true);   // a template: more markup
        i = end;
    }
}

/// Markup with PHP in it. PHP stands anywhere: between tags, inside an attribute's
/// value, in the middle of a script. So its blocks are found and coloured first; the page
/// is read with each block as one long word, and keeps the spans outside them.
/// @p short_tags: "<? " opens a block as well.
void scan_page(std::string_view s, Sink sink, bool short_tags) {
    struct Block {
        size_t from, to;
    };
    std::vector<Block> blocks;
    Out php;
    Sink inside{php, sink.base};
    const size_t n = s.size();
    for (size_t at = s.find("<?"); at != npos;) {
        const bool word = at_ci(s, at, "<?php") && (at + 5 >= n || !is_ident(s[at + 5]));
        const bool echo = at + 2 < n && s[at + 2] == '=';
        const bool tiny = short_tags && at + 2 < n && is_space(s[at + 2]);
        if (!word && !echo && !tiny) {
            at = s.find("<?", at + 2);
            continue;
        }
        const size_t body = at + (word ? 5 : echo ? 3 : 2);
        inside.add(at, body, TextTone::Meta);
        const size_t end = scan_script(s, inside, kPhp, body, true);
        const size_t to = std::min(end + 2, n);
        inside.add(end, to, TextTone::Meta);
        blocks.push_back({at, to});
        at = to >= n ? npos : s.find("<?", to);
    }
    if (blocks.empty()) {
        scan_markup(s, sink);
        return;
    }
    std::string page(s);
    for (const Block& b : blocks) std::fill(page.begin() + b.from, page.begin() + b.to, 'x');
    Out around;
    scan_markup(page, Sink{around, sink.base});
    // Both lists are in order: the page's spans, cut at the blocks, between the blocks'.
    size_t block = 0, k = 0;
    const auto blocks_before = [&](size_t offset) {   // the PHP spans that start before it
        for (; k < php.size() && php[k].start < offset; ++k) sink.out.push_back(php[k]);
    };
    for (const TextToken& t : around) {
        size_t from = t.start - sink.base;
        const size_t to = from + t.length;
        while (from < to) {
            while (block < blocks.size() && blocks[block].to <= from) ++block;
            if (block < blocks.size() && blocks[block].from <= from) {   // inside a block
                from = blocks[block].to;
                continue;
            }
            const size_t stop = block < blocks.size() ? std::min(to, blocks[block].from) : to;
            blocks_before(sink.base + from);
            sink.out.push_back({static_cast<uint32_t>(sink.base + from), static_cast<uint32_t>(stop - from), t.tone});
            from = stop;
        }
    }
    blocks_before(npos);
}

// ------------------------------------------------- documents, licences, text --

/// The end of the web address that starts at @p i of [@p i, @p to), or @p i.
size_t link_end(std::string_view s, size_t i, size_t to) {
    if (i > 0 && is_alnum(s[i - 1])) return i;
    size_t body = 0;
    for (const std::string_view start : {"http://", "https://", "ftp://", "www.", "mailto:"})
        if (at_ci(s, i, start)) body = i + start.size();
    if (body == 0 || body >= to || !is_alnum(s[body])) return i;
    if (at_ci(s, i, "www.") && is_digit(s[body])) return i;   // "www.9" is no address
    size_t j = body;
    int parens = 0;
    for (; j < to; ++j) {
        const char c = s[j];
        if (static_cast<unsigned char>(c) <= 0x20 || static_cast<unsigned char>(c) >= 0x7F ||
            std::string_view("<>\"'`|\\^{}[]").find(c) != npos)
            break;
        if (c == '(') ++parens;
        if (c == ')' && --parens < 0) break;   // the bracket around the address
    }
    while (j > body && std::string_view(".,;:!?*_").find(s[j - 1]) != npos) --j;   // the sentence's own
    return j;
}

/// Addresses in [@p from, @p to).
void scan_links(std::string_view s, size_t from, size_t to, Sink& sink) {
    for (size_t i = from; i < to;) {
        const char c = lower(s[i]);
        const size_t end = c == 'h' || c == 'f' || c == 'w' || c == 'm' ? link_end(s, i, to) : i;
        sink.add(i, end, TextTone::Link);
        i = std::max(end, i + 1);
    }
}

/// One line of a Markdown document that is neither a heading nor a block of code:
/// `code`, [text](address), addresses.
void scan_prose(std::string_view s, size_t from, size_t to, Sink& sink) {
    bool open_run[4] = {};   // a run of so many '`' never closes on this line
    size_t plain = from;     // the start of the text not looked at for addresses yet
    const auto take = [&](size_t at) {
        scan_links(s, plain, at, sink);
        plain = at;
    };
    for (size_t i = from; i < to;) {
        if (s[i] == '\\') {
            i += 2;
            continue;
        }
        if (s[i] == '`') {
            size_t run = i;
            while (run < to && s[run] == '`') ++run;
            const size_t count = run - i;
            size_t end = npos;
            if (count < std::size(open_run) && !open_run[count]) {
                for (size_t j = run; j < to && end == npos;) {
                    if (s[j] != '`') {
                        ++j;
                        continue;
                    }
                    size_t k = j;
                    while (k < to && s[k] == '`') ++k;
                    if (k - j == count) end = k;
                    j = k;
                }
                open_run[count] = end == npos;
            }
            if (end == npos) {
                i = run;
                continue;
            }
            take(i);
            sink.add(i, end, TextTone::String);
            i = plain = end;
            continue;
        }
        if (s[i] == '[') {
            const size_t close = s.find_first_of("[]\n", i + 1);
            if (close < to && s[close] == ']' && close + 1 < to && s[close + 1] == '(') {
                const size_t end = s.find_first_of(")\n (", close + 2);
                if (end < to && s[end] != '\n' && s[end] != '(') {
                    take(i);
                    sink.add(i + 1, close, TextTone::Name);
                    sink.add(close + 2, end, TextTone::Link);
                    i = plain = end;
                    continue;
                }
            }
            i = std::min(close, to);
            if (i < to && s[i] == ']') ++i;
            continue;
        }
        ++i;
    }
    take(to);
}

/// What a line of a document or a licence is made of.
struct DocLine {
    size_t from = 0, to = 0;   ///< without the white space at either end
    size_t indent = 0;         ///< columns before it
    bool blank() const { return from == to; }
};
DocLine doc_line(std::string_view s, size_t start, size_t end) {
    DocLine l{start, end, 0};
    for (; l.from < end && is_space(s[l.from]); ++l.from) l.indent += s[l.from] == '\t' ? 4 - l.indent % 4 : 1;
    while (l.to > l.from && is_space(s[l.to - 1])) --l.to;
    return l;
}
/// "=====" or "-----" under a title.
bool is_underline(std::string_view s, const DocLine& l) {
    if (l.to - l.from < 3 || l.indent > 3 || (s[l.from] != '=' && s[l.from] != '-')) return false;
    return s.substr(l.from, l.to - l.from).find_first_not_of(s[l.from]) == npos;
}
/// Past the marker of a list item ("* ", "- ", "12. ") that opens the line, or its start.
size_t past_bullet(std::string_view s, const DocLine& l) {
    size_t i = l.from;
    if (i < l.to && (s[i] == '*' || s[i] == '-' || s[i] == '+')) {
        ++i;
    } else {
        while (i < l.to && i < l.from + 9 && is_digit(s[i])) ++i;
        if (i == l.from || i >= l.to || (s[i] != '.' && s[i] != ')')) return l.from;
        ++i;
    }
    return i < l.to && is_blank(s[i]) ? i : l.from;
}
/// A licence's section title on a line of its own: capitals throughout ("TERMS AND
/// CONDITIONS"), or a number and a few words ("1. Definitions.").
bool is_section_title(std::string_view s, const DocLine& l) {
    if (l.to - l.from > 80) return false;
    const std::string_view line = s.substr(l.from, l.to - l.from);
    size_t capitals = 0, small = 0, words = 1;
    for (const char c : line) {
        capitals += is_upper(c);
        small += c >= 'a' && c <= 'z';
        words += c == ' ';
    }
    if (small == 0) return capitals >= 5 && line.back() != '.' && line.back() != ',';
    const size_t text = past_bullet(s, l);
    return is_digit(line.front()) && text > l.from && text + 1 < l.to && is_upper(s[text + 1]) && words <= 7;
}

/// @p markdown: a document (Markdown: headings, lists, code, links); else a licence, which
/// only has titles and addresses.
void scan_document(std::string_view s, Sink sink, bool markdown) {
    const size_t n = s.size();
    const auto line_at = [&](size_t start) { return doc_line(s, start, std::min(s.find('\n', start), n)); };
    const auto next_start = [&](size_t start) {
        const size_t e = s.find('\n', start);
        return e == npos ? n + 1 : e + 1;
    };
    char fence = '\0';         // inside a ``` or ~~~ block
    bool blank_before = true;  // the line before is empty
    bool list = false;         // inside a list: indented text is an item's, not code
    bool underline = false;    // this line underlines the title before it
    size_t start = 0;
    DocLine line = line_at(0);
    while (start <= n) {
        const size_t after = next_start(start);
        const DocLine next = after <= n ? line_at(after) : DocLine{n, n, 0};
        const bool blank = line.blank();
        const auto fence_of = [&]() -> char {
            const std::string_view t = s.substr(line.from, 3);
            return line.to - line.from >= 3 && line.indent <= 3 && (t == "```" || t == "~~~") ? t[0] : '\0';
        };
        if (blank) {
            // nothing to colour
        } else if (underline) {
            sink.add(line.from, line.to, TextTone::Heading);
            underline = false;
            list = false;
        } else if (fence) {
            if (fence_of() == fence) fence = '\0';
            sink.add(line.from, line.to, TextTone::String);
        } else if (const char opens = markdown ? fence_of() : '\0') {
            fence = opens;
            sink.add(line.from, line.to, TextTone::String);
        } else {
            const size_t text = past_bullet(s, line);
            const bool item = text > line.from;
            size_t hashes = line.from;
            while (hashes < line.to && s[hashes] == '#') ++hashes;
            const bool hash_title = markdown && line.indent <= 3 && hashes > line.from && hashes - line.from <= 6 &&
                                    hashes < line.to && is_blank(s[hashes]);
            // In a licence a rule often closes a paragraph: a title stands alone over it.
            const bool title = !item && line.indent <= 3 && is_underline(s, next) && (markdown || blank_before) &&
                               std::any_of(s.begin() + line.from, s.begin() + line.to,
                                           [](char c) { return is_alnum(c) || static_cast<unsigned char>(c) >= 0x80; });
            if (hash_title || title || (!markdown && blank_before && next.blank() && is_section_title(s, line))) {
                sink.add(line.from, line.to, TextTone::Heading);
                underline = title;
                list = false;
            } else if (!markdown) {
                scan_links(s, line.from, line.to, sink);
            } else if (item) {
                list = true;
                sink.add(line.from, text, TextTone::Keyword);
                scan_prose(s, text, line.to, sink);
            } else {
                if (line.indent == 0 && blank_before) list = false;
                if (!list && line.indent >= 4 && blank_before) {
                    sink.add(line.from, line.to, TextTone::String);   // a block of code
                    line = next;
                    start = after;
                    continue;   // the line after goes on with it
                }
                scan_prose(s, line.from, line.to, sink);
            }
        }
        blank_before = blank;
        line = next;
        start = after;
    }
}

} // namespace

const char* text_lang_label(TextLang lang) {
    switch (lang) {
    case TextLang::Css: return "CSS";
    case TextLang::Html: return "HTML";
    case TextLang::Xml: return "XML";
    case TextLang::JavaScript: return "JavaScript";
    case TextLang::Json: return "JSON";
    case TextLang::ActionScript: return "ActionScript";
    case TextLang::Php: return "PHP";
    case TextLang::Documentation: return "Documentation";
    case TextLang::License: return "License";
    case TextLang::Text: return "Plain text";
    default: return "";
    }
}

std::vector<TextToken> text_highlight(std::string_view text, TextLang lang) {
    std::vector<TextToken> out;
    if (text.size() > 0xFFFFFFF0u) return out;
    Sink sink{out, 0};
    switch (lang) {
    case TextLang::Css: scan_css(text, sink); break;
    case TextLang::Html: scan_page(text, sink, false); break;
    case TextLang::Xml: scan_markup(text, sink, false, false); break;
    case TextLang::JavaScript: scan_script(text, sink, kJs); break;
    case TextLang::Json: scan_json(text, sink); break;
    case TextLang::ActionScript: scan_script(text, sink, kAs); break;
    case TextLang::Php:
        // A PHP file is markup around <?php blocks; one with no opening tag is code, or
        // only markup.
        if (const size_t first = skip_space(text, 0); text.find("<?") != npos)
            scan_page(text, sink, true);
        else if (first < text.size() && text[first] == '<')
            scan_markup(text, sink);
        else
            scan_script(text, sink, kPhp);
        break;
    case TextLang::Documentation: scan_document(text, sink, true); break;
    case TextLang::License: scan_document(text, sink, false); break;
    case TextLang::Text: scan_links(text, 0, text.size(), sink); break;
    default: break;
    }
    return out;
}

} // namespace castlemist::ui::shell
