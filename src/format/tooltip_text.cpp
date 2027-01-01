/// @file
/// @brief The words of a tooltip (castlemist/format/tooltip.h): filling the game's patterns,
///        numbers, and the whole tooltip as plain text.

#include "castlemist/format/tooltip.h"

#include "tooltip_impl.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace castlemist::tooltip {
namespace {

bool letter(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; }

/// Where the last word of @p s starts: a plural form takes its place.
size_t last_word(const std::string& s) {
    size_t at = s.size();
    while (at > 0 && s[at - 1] != ' ' && s[at - 1] != '\n' && s[at - 1] != '(' && s[at - 1] != '-') --at;
    return at;
}

/// One "[...]" mark. @p in: what stands in it.
void mark(const std::string& in, std::string& out, bool plural) {
    if (in == "lbracket") { out += '['; return; }
    if (in == "rbracket") { out += ']'; return; }
    if (in.starts_with("pl:\"")) {
        if (!plural) return;
        out.resize(last_word(out));
        out += in.substr(4, in.size() >= 5 && in.back() == '"' ? in.size() - 5 : std::string::npos);
        return;
    }
    // "[s]", "[es]", "[x]": the plural's ending.
    if (plural && (in == "s" || in == "es" || in == "x" || in == "e" || in == "n" || in == "en" || in == "er")) out += in;
}

} // namespace

std::string detail::form_of(const std::string& word, const std::string& mark) {
    const char* first = mark == "F" ? "f" : mark == "N" ? "n" : mark == "PF" ? "pf" : mark.starts_with("P") ? "pl" : "";
    for (const std::string& kind : {std::string(first), std::string(mark == "PF" ? "pl" : "")}) {
        if (kind.empty()) continue;
        const std::string open = "[" + kind + ":\"";
        if (const size_t at = word.find(open); at != std::string::npos) {
            const size_t from = at + open.size(), end = word.find('"', from);
            if (end != std::string::npos) return word.substr(from, end - from);
        }
    }
    return fill_text(word);
}

std::string fill_text(const std::string& stored, const std::vector<std::string>& args, bool plural) {
    if (stored.find("[plur]") != std::string::npos) plural = true;
    size_t strings = 0;   // the numbers come after them in args
    for (size_t at = stored.find("%str"); at != std::string::npos; at = stored.find("%str", at + 4))
        strings = std::max(strings, static_cast<size_t>(std::atoi(stored.c_str() + at + 4)));
    std::string out;
    for (size_t i = 0; i < stored.size();) {
        const char c = stored[i];
        if (c == '%') {
            if (stored.compare(i, 2, "%%") == 0) { out += '%'; i += 2; continue; }
            const bool str = stored.compare(i, 4, "%str") == 0, num = stored.compare(i, 4, "%num") == 0;
            const size_t end = str || num ? stored.find('%', i + 4) : std::string::npos;
            if (end != std::string::npos && end - i <= 6) {
                const size_t n = static_cast<size_t>(std::atoi(stored.c_str() + i + 4)) + (num ? strings : 0);
                if (n >= 1 && n <= args.size()) out += args[n - 1];
                else if (!args.empty() || str || num) out += "…";
                i = end + 1;
                continue;
            }
        } else if (c == '[') {
            const size_t end = stored.find(']', i);
            if (end != std::string::npos && end > i + 1 && (letter(stored[i + 1]) || stored[i + 1] == '"')) {
                mark(stored.substr(i + 1, end - i - 1), out, plural);
                i = end + 1;
                continue;
            }
        } else if (c == '<' && i + 1 < stored.size() && (letter(stored[i + 1]) || stored[i + 1] == '/')) {
            const size_t end = stored.find('>', i);
            if (end != std::string::npos) {
                const std::string tag = stored.substr(i + 1, end - i - 1);
                if (tag.starts_with("br") || tag.starts_with("BR")) out += '\n';
                else if (tag == "ins=emdash") out += "—";
                else if (tag == "ins=endash") out += "–";
                i = end + 1;
                continue;
            }
        } else if (c == '\r') {
            ++i;
            continue;
        }
        out += c;
        ++i;
    }
    // One space, no spaces at an edge, never two empty lines.
    std::string tidy;
    for (char c : out) {
        if (c == ' ' && (tidy.empty() || tidy.back() == ' ' || tidy.back() == '\n')) continue;
        if (c == '\n') {
            while (!tidy.empty() && tidy.back() == ' ') tidy.pop_back();
            if (tidy.empty() || tidy.ends_with("\n\n")) continue;
        }
        tidy += c;
    }
    while (!tidy.empty() && (tidy.back() == ' ' || tidy.back() == '\n')) tidy.pop_back();
    return tidy;
}

std::string whole_text(double v, uint32_t language) {
    // English and Chinese part thousands with a comma, German and Spanish with a point, French with a space.
    const char* gap = language == 3 || language == 4 ? "." : language == 2 ? "\xC2\xA0" : ",";
    const long long n = static_cast<long long>(std::floor(std::fabs(v) + 0.5));
    std::string digits = std::to_string(n), out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) out += gap;
        out += digits[i];
    }
    return v < 0 && n ? "-" + out : out;
}

std::string quarter_text(double v, uint32_t language) {
    const double a = std::fabs(v);
    long long q = std::llrint(a * 4);
    if (q == 0 && a > 0) q = 1;
    static constexpr const char* kParts[] = {"", "¼", "½", "¾"};
    std::string out = q >= 4 || q == 0 ? whole_text(static_cast<double>(q / 4), language) : std::string();
    out += kParts[q % 4];
    return v < 0 && q ? "-" + out : out;
}

const char* mode_name(Mode m) {
    switch (m) {
    case Mode::PvE: return "PvE";
    case Mode::PvP: return "PvP";
    case Mode::WvW: return "WvW";
    case Mode::Any: break;
    }
    return "Any";
}

std::string Tooltip::title() const {
    if (!name.empty()) return name;
    std::string s = type == kTrait ? "Trait " : type == kItem ? "Item " : buff ? "Buff " : "Skill ";
    s += std::to_string(id);
    if (name_locked) s += " (name locked)";
    return s;
}

std::string plain_text(const Tooltip& t) {
    if (!t.found) return {};
    std::string out = t.title();
    const auto line = [&](const std::string& s) {
        if (!s.empty()) out += "\n" + s;
    };
    std::string about;
    for (const std::string& a : t.about) about += (about.empty() ? "" : " · ") + a;
    line(about);
    for (const Corner& c : t.corner)
        line(c.label + ": " + c.value + (c.differs ? c.pve.empty() ? " (not in PvE)" : " (PvE: " + c.pve + ")" : ""));
    if (t.text_locked) line("Text " + std::to_string(t.text_number) + " is locked");
    else line(t.text);
    std::string section;
    for (const Line& l : t.lines) {
        if (l.section != section) line((section = l.section).empty() ? "" : section + ":");
        std::string s = (l.stacks > 1 ? std::to_string(l.stacks) + "x " : "") + l.text;
        if (!l.condition.empty()) s += " [" + l.condition + "]";
        if (l.differs) s += l.pve.empty() ? " (not in PvE)" : " (PvE: " + l.pve + ")";
        line(s);
    }
    line(t.mode_note);
    for (const std::string& n : t.needs) line(n);
    for (const std::string& n : t.notes) line(n);
    return out + "\n";
}

} // namespace castlemist::tooltip
