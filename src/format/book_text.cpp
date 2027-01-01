/// @file
/// @brief The Markdown of the in-game books (castlemist/format/book_text.h).

#include "castlemist/format/book_text.h"

#include <algorithm>
#include <optional>

namespace castlemist::book {
namespace {

bool blank(std::string_view s) { return s.find_first_not_of(' ') == std::string_view::npos; }
bool digit(char c) { return c >= '0' && c <= '9'; }
/// A letter or number for the rules of "_"; a byte of a longer character counts as one.
bool wordy(char c) { return digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (static_cast<unsigned char>(c) & 0x80); }
bool space(char c) { return c == ' ' || c == '\n'; }

size_t indent_of(std::string_view s) { return std::min(s.find_first_not_of(' '), s.size()); }

/// Three or more of one of "*-_" and nothing else.
bool is_rule(std::string_view s) {
    char of = 0;
    size_t n = 0;
    for (const char c : s) {
        if (c == ' ') continue;
        if ((c != '*' && c != '-' && c != '_') || (of && c != of)) return false;
        of = c, ++n;
    }
    return n >= 3;
}

/// The level of a heading, and its text.
std::optional<std::pair<int, std::string_view>> heading(std::string_view s) {
    s.remove_prefix(indent_of(s));
    const size_t n = std::min(s.find_first_not_of('#'), s.size());
    if (n < 1 || n > 6 || (n < s.size() && s[n] != ' ')) return std::nullopt;
    s.remove_prefix(n);
    while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
    // "## Title ##": the marks at the end are not part of it.
    const size_t end = s.find_last_not_of('#');
    if (end == std::string_view::npos) s = {};
    else if (end + 1 < s.size() && s[end] == ' ') s = s.substr(0, end);
    s.remove_prefix(indent_of(s));
    return std::pair{static_cast<int>(n), s};
}

struct ListMark {
    size_t indent = 0;
    std::string mark;
    std::string_view text;
};
std::optional<ListMark> list_mark(std::string_view s) {
    ListMark m;
    m.indent = indent_of(s);
    s.remove_prefix(m.indent);
    if (s.empty()) return std::nullopt;
    size_t n = 1;
    if (s[0] == '-' || s[0] == '*' || s[0] == '+') {
        m.mark = "\xE2\x80\xA2";
    } else {
        n = 0;
        while (n < s.size() && n < 9 && digit(s[n])) ++n;
        if (n == 0 || n == s.size() || (s[n] != '.' && s[n] != ')')) return std::nullopt;
        m.mark = std::string(s.substr(0, n)) + ".";
        ++n;
    }
    if (n < s.size() && s[n] != ' ') return std::nullopt;
    s.remove_prefix(n);
    s.remove_prefix(indent_of(s));
    m.text = s;
    return m;
}

/// "[words](address)" at @p at: the words, the address, and where it ends.
struct Link {
    std::string_view words, url;
    size_t end = 0;
};
std::optional<Link> link_at(std::string_view s, size_t at) {
    if (at >= s.size() || s[at] != '[') return std::nullopt;
    const size_t close = s.find(']', at);
    if (close == std::string_view::npos || close + 1 >= s.size() || s[close + 1] != '(') return std::nullopt;
    const size_t end = s.find(')', close);
    if (end == std::string_view::npos) return std::nullopt;
    std::string_view url = s.substr(close + 2, end - close - 2);
    if (const size_t title = url.find(' '); title != std::string_view::npos) url = url.substr(0, title);   // ("a name")
    if (url.find('\n') != std::string_view::npos) return std::nullopt;
    return Link{s.substr(at + 1, close - at - 1), url, end + 1};
}

struct Token {
    std::string text;
    char mark = 0;                 ///< a run of '*', '_' or '~' that may start or end a look
    size_t left = 0;               ///< marks not used yet
    bool opens = false, closes = false, code = false;
    std::string picture;           ///< its address
    bool bold = false, italic = false, strike = false;
};

std::vector<Token> tokens_of(std::string_view s) {
    std::vector<Token> out;
    const auto plain = [&](std::string_view t) {
        if (out.empty() || out.back().mark || out.back().code || !out.back().picture.empty()) out.emplace_back();
        out.back().text += t;
    };
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == '\\' && i + 1 < s.size() && std::string_view("\\`*_{}[]()#+-.!~>|\"'<&/:").find(s[i + 1]) != std::string_view::npos) {
            plain(s.substr(i + 1, 1));
            i += 2;
        } else if (c == '`') {
            const size_t run = std::min(s.find_first_not_of('`', i), s.size()) - i;
            const std::string fence(run, '`');
            size_t close = s.find(fence, i + run);
            while (close != std::string_view::npos && close + run < s.size() && s[close + run] == '`')
                close = s.find(fence, std::min(s.find_first_not_of('`', close), s.size()));
            if (close == std::string_view::npos) {
                plain(s.substr(i, run));
                i += run;
            } else {
                Token t;
                t.code = true;
                t.text = s.substr(i + run, close - i - run);
                out.push_back(std::move(t));
                i = close + run;
            }
        } else if (c == '*' || c == '_' || c == '~') {
            const size_t end = std::min(s.find_first_not_of(c, i), s.size());
            const char before = i ? s[i - 1] : ' ', after = end < s.size() ? s[end] : ' ';
            Token t;
            t.mark = c, t.left = end - i;
            t.opens = !space(after), t.closes = !space(before);
            if (c == '_' && wordy(before)) t.opens = false;
            if (c == '_' && wordy(after)) t.closes = false;
            if (c == '~' && t.left != 2) t.opens = t.closes = false;
            out.push_back(std::move(t));
            i = end;
        } else if (const auto picture = c == '!' ? link_at(s, i + 1) : std::nullopt) {
            Token t;
            t.picture = picture->url.empty() ? "?" : std::string(picture->url), t.text = picture->words;
            out.push_back(std::move(t));
            i = picture->end;
        } else if (const auto link = link_at(s, i)) {
            plain(link->words);   // a page has nothing to click on
            i = link->end;
        } else {
            const size_t end = std::min(s.find_first_of("\\`*_~![", i + 1), s.size());
            plain(s.substr(i, end - i));
            i = end;
        }
    }
    return out;
}

/// Pairs the runs of marks, the nearest first: two marks are bold, one is italic.
void pair_marks(std::vector<Token>& t) {
    for (size_t close = 0; close < t.size(); ++close) {
        while (t[close].closes && t[close].left) {
            size_t open = close;
            while (open-- > 0)
                if (t[open].mark == t[close].mark && t[open].opens && t[open].left) break;
            if (open >= close) break;   // none
            const bool two = t[open].left >= 2 && t[close].left >= 2;
            const size_t n = two ? 2 : 1;
            for (size_t i = open + 1; i < close; ++i) {
                (t[close].mark == '~' ? t[i].strike : two ? t[i].bold : t[i].italic) = true;
                if (t[i].mark) t[i].opens = t[i].closes = false;   // what is left inside is text
            }
            t[open].left -= n, t[close].left -= n;
        }
    }
}

/// The spans of one block's text; the pictures in it go to @p pictures.
std::vector<Span> spans_of(std::string_view s, std::vector<Block>& pictures) {
    std::vector<Token> tokens = tokens_of(s);
    pair_marks(tokens);
    std::vector<Span> out;
    for (Token& t : tokens) {
        if (!t.picture.empty()) {
            Block b;
            b.kind = Block::Kind::Picture;
            b.url = std::move(t.picture);
            if (!t.text.empty()) b.spans.push_back({std::move(t.text)});
            pictures.push_back(std::move(b));
            continue;
        }
        Span span{t.mark ? std::string(t.left, t.mark) : std::move(t.text), t.bold, t.italic, t.strike, t.code};
        if (span.text.empty()) continue;
        if (!out.empty() && out.back().bold == span.bold && out.back().italic == span.italic && out.back().strike == span.strike &&
            out.back().code == span.code)
            out.back().text += span.text;
        else out.push_back(std::move(span));
    }
    return out;
}

class Reader {
public:
    std::vector<Block> read(std::string_view text) {
        std::vector<std::string> lines;
        for (size_t at = 0; at <= text.size();) {
            const size_t end = std::min(text.find('\n', at), text.size());
            std::string line;
            for (const char c : text.substr(at, end - at)) {
                if (c == '\t') line += "    ";
                else if (c != '\r') line += c;
            }
            lines.push_back(std::move(line));
            at = end + 1;
        }
        bool after_blank = true;
        for (size_t i = 0; i < lines.size(); ++i) {
            const std::string_view line = lines[i];
            if (blank(line)) {
                close();
                after_blank = true;
                continue;
            }
            const bool open_text = !text_.empty();
            // One line of text with a line of "---" or "===" under it is a heading.
            if (!open_text && i + 1 < lines.size() && !is_rule(line) && !heading(line) && !list_mark(line) && line[indent_of(line)] != '>') {
                std::string_view under = lines[i + 1];
                while (!under.empty() && under.back() == ' ') under.remove_suffix(1);
                if (!under.empty() && (under.find_first_not_of('=') == std::string_view::npos || under.find_first_not_of('-') == std::string_view::npos)) {
                    in_list_ = false;
                    add(Block::Kind::Heading, under[0] == '=' ? 1 : 2, line.substr(indent_of(line)));
                    ++i;
                    continue;
                }
            }
            if (is_rule(line)) {
                close();
                in_list_ = false;
                out_.push_back({Block::Kind::Rule});
            } else if (const auto h = heading(line)) {
                close();
                in_list_ = false;
                add(Block::Kind::Heading, h->first, h->second);
            } else if (line[indent_of(line)] == '>') {
                if (kind_ != Block::Kind::Quote) close();
                in_list_ = false;
                kind_ = Block::Kind::Quote;
                std::string_view rest = line.substr(indent_of(line) + 1);
                if (blank(rest)) close();
                else add_line(rest);
            } else if (const auto m = list_mark(line)) {
                close();
                kind_ = Block::Kind::Item, mark_ = m->mark, level_ = depth(m->indent);
                in_list_ = true;
                add_line(m->text);
            } else {
                // Text after an empty line, not moved in, ends the list.
                if (!open_text && in_list_ && after_blank && indent_of(line) == 0) in_list_ = false;
                add_line(line);
            }
            after_blank = false;
        }
        close();
        return std::move(out_);
    }

private:
    std::vector<Block> out_;
    std::string text_, mark_;
    Block::Kind kind_ = Block::Kind::Paragraph;
    int level_ = 0;
    bool in_list_ = false;
    std::vector<size_t> indents_;

    int depth(size_t indent) {
        if (!in_list_) indents_.clear();
        while (!indents_.empty() && indents_.back() > indent) indents_.pop_back();
        if (indents_.empty() || indent >= indents_.back() + 2) indents_.push_back(indent);
        return static_cast<int>(indents_.size()) - 1;
    }

    /// A line of the open text. Two spaces or a "\" at its end keep the line break.
    void add_line(std::string_view line) {
        line.remove_prefix(indent_of(line));
        size_t spaces = 0;
        while (!line.empty() && line.back() == ' ') line.remove_suffix(1), ++spaces;
        bool stay = spaces >= 2;
        if (line.ends_with("\\") && !line.ends_with("\\\\")) line.remove_suffix(1), stay = true;
        text_ += line;
        text_ += stay ? '\n' : ' ';
    }

    void add(Block::Kind kind, int level, std::string_view text) {
        Block b;
        b.kind = kind, b.level = level;
        if (kind == Block::Kind::Item) b.mark = mark_;
        std::vector<Block> pictures;
        b.spans = spans_of(text, pictures);
        if (!blank(b.words()) || kind == Block::Kind::Item) out_.push_back(std::move(b));
        for (Block& p : pictures) out_.push_back(std::move(p));
    }

    void close() {
        while (!text_.empty() && space(text_.back())) text_.pop_back();
        if (!text_.empty() || kind_ == Block::Kind::Item) add(kind_, level_, text_);
        text_.clear();
        kind_ = Block::Kind::Paragraph;
        level_ = 0;
    }
};

} // namespace

std::string Block::words() const {
    std::string out;
    for (const Span& s : spans) out += s.text;
    return out;
}

std::vector<Block> read_book_text(std::string_view text) { return Reader().read(text); }

std::string plain_book_text(const std::vector<Block>& blocks) {
    using Kind = Block::Kind;
    std::string out;
    const Block* before = nullptr;
    for (const Block& b : blocks) {
        if (before) out += b.kind == Kind::Item && before->kind == Kind::Item ? "\n" : "\n\n";
        before = &b;
        switch (b.kind) {
        case Kind::Item: out += std::string(static_cast<size_t>(b.level) * 2, ' ') + b.mark + " " + b.words(); break;
        case Kind::Rule: out += "---"; break;
        case Kind::Picture: out += "[Picture: " + b.url + "]"; break;
        default: out += b.words(); break;
        }
    }
    return out;
}

} // namespace castlemist::book
