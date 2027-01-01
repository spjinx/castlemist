/// @file
/// @brief What a tooltip says, as rows of text (castlemist/ui/shell_tooltip.h).

#include "castlemist/ui/shell_tooltip.h"

#include <algorithm>

namespace castlemist::ui::shell {

namespace {

constexpr float kMostTyped = 100'000;

std::string pve_text(bool differs, const std::string& pve) {
    return !differs ? std::string() : pve.empty() ? "Not in PvE" : "In PvE: " + pve;
}

} // namespace

std::vector<TooltipRow> tooltip_rows(const tooltip::Tooltip& t) {
    std::vector<TooltipRow> out;
    std::string section;
    for (const tooltip::Line& l : t.lines) {
        if (l.section != section) {
            section = l.section;
            TooltipRow head;
            head.title = true;
            head.text = section;
            if (!section.empty()) out.push_back(std::move(head));
        }
        TooltipRow r;
        r.text = l.text;
        r.note = l.condition;
        if (l.stacks > 1) r.stacks = std::to_string(l.stacks);
        r.icon = l.icon;
        r.pve = pve_text(l.differs, l.pve);
        out.push_back(std::move(r));
    }
    return out;
}

std::vector<TooltipRow> tooltip_corner(const tooltip::Tooltip& t) {
    std::vector<TooltipRow> out;
    for (const tooltip::Corner& c : t.corner) {
        TooltipRow r;
        r.text = c.label + ": " + c.value;
        r.pve = pve_text(c.differs, c.pve);
        out.push_back(std::move(r));
    }
    return out;
}

std::string tooltip_about(const tooltip::Tooltip& t) {
    std::string out;
    for (const std::string& a : t.about) out += (out.empty() ? "" : " \xC2\xB7 ") + a;
    return out;
}

float tooltip_number(const std::string& typed, float usual) {
    std::string digits;
    for (const char c : typed) {
        if (c >= '0' && c <= '9') digits += c;
        else if (c != ' ' && c != ',' && c != '.' && c != '\'') return usual;   // 1,000 and 1.000 are the same here
    }
    if (digits.empty()) return usual;
    return digits.size() > 6 ? kMostTyped : std::min(kMostTyped, static_cast<float>(std::stoi(digits)));
}

} // namespace castlemist::ui::shell
