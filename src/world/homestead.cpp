/// @file
/// @brief Homestead decoration XML -> WorldScene props (world/homestead.h).

#include "castlemist/world/homestead.h"

#include "castlemist/world/props.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace castlemist::world {

namespace {

void put_utf8(std::string& o, unsigned long c) {
    if (c < 0x80) o += char(c);
    else if (c < 0x800) { o += char(0xC0 | (c >> 6)); o += char(0x80 | (c & 0x3F)); }
    else if (c < 0x10000) { o += char(0xE0 | (c >> 12)); o += char(0x80 | ((c >> 6) & 0x3F)); o += char(0x80 | (c & 0x3F)); }
    else { o += char(0xF0 | (c >> 18)); o += char(0x80 | ((c >> 12) & 0x3F)); o += char(0x80 | ((c >> 6) & 0x3F)); o += char(0x80 | (c & 0x3F)); }
}

std::string unescape(std::string_view s) {
    constexpr size_t kLongest = 10;   // "&#x10FFFF;": a lone '&' must not search the whole text
    std::string o;
    o.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        const size_t semi = s[i] == '&' ? s.substr(i, kLongest).find(';') : std::string_view::npos;
        if (semi == std::string_view::npos) { o += s[i]; continue; }
        const std::string e(s.substr(i + 1, semi - 1));
        if (e == "amp") o += '&';
        else if (e == "lt") o += '<';
        else if (e == "gt") o += '>';
        else if (e == "quot") o += '"';
        else if (e == "apos") o += '\'';
        else if (e.size() > 1 && e[0] == '#') {
            const bool hex = e[1] == 'x' || e[1] == 'X';
            const unsigned long c = std::strtoul(e.c_str() + (hex ? 2 : 1), nullptr, hex ? 16 : 10);
            if (c > 0 && c <= 0x10FFFF && (c < 0xD800 || c > 0xDFFF)) put_utf8(o, c);
        } else { o += s.substr(i, semi + 1); }
        i += semi;
    }
    return o;
}

/// The attributes of one start tag's body (between the name and '>').
std::unordered_map<std::string, std::string> attributes(std::string_view tag) {
    std::unordered_map<std::string, std::string> a;
    size_t i = 0;
    while (i < tag.size()) {
        while (i < tag.size() && (std::isspace((unsigned char)tag[i]) || tag[i] == '/')) ++i;
        const size_t k0 = i;
        while (i < tag.size() && tag[i] != '=' && !std::isspace((unsigned char)tag[i])) ++i;
        const std::string key(tag.substr(k0, i - k0));
        while (i < tag.size() && std::isspace((unsigned char)tag[i])) ++i;
        if (i >= tag.size() || tag[i] != '=') { if (key.empty()) break; continue; }
        ++i;
        while (i < tag.size() && std::isspace((unsigned char)tag[i])) ++i;
        if (i >= tag.size() || (tag[i] != '"' && tag[i] != '\'')) break;
        const char q = tag[i++];
        const size_t v0 = i;
        while (i < tag.size() && tag[i] != q) ++i;
        a[key] = unescape(tag.substr(v0, i - v0));
        ++i;
    }
    return a;
}

constexpr float kFarthest = 1e6f;   // map units: no map is a tenth as wide
constexpr float kLargest = 100;     // times the model's size; the game's own sizes end at 3

/// Exactly @p n numbers with spaces between, whatever the PC's decimal sign is; each no farther
/// from 0 than @p most.
bool numbers(std::string_view s, float* out, int n, float most) {
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    size_t i = 0;
    for (int k = 0; k < n; ++k) {
        while (i < s.size() && space(s[i])) ++i;
        if (i < s.size() && s[i] == '+') ++i;
        const auto r = std::from_chars(s.data() + i, s.data() + s.size(), out[k]);
        if (r.ec != std::errc{} || !std::isfinite(out[k]) || std::fabs(out[k]) > most) return false;
        i = static_cast<size_t>(r.ptr - s.data());
        if (i < s.size() && !space(s[i])) return false;
    }
    while (i < s.size() && space(s[i])) ++i;
    return i == s.size();
}

/// A whole number from 0 to 4294967295, else 0.
uint32_t whole(std::string_view s) {
    uint32_t v = 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    return r.ec == std::errc{} && r.ptr == s.data() + s.size() ? v : 0;
}

enum class Entry { Usable, Broken, Unplaced };

/// One `<prop>`'s attributes. Broken when its id, place, turn or size is not usable.
Entry prop_of(std::unordered_map<std::string, std::string>& a, HomesteadProp& p) {
    p.name = a["name"];
    p.decoration = whole(a["id"]);
    // The game places no piece whose entry lacks one of the two (gw2-engine-gadgets.md).
    if (!a.count("pos") || !a.count("rot")) return Entry::Unplaced;
    if (p.decoration == 0 || !numbers(a["pos"], p.pos, 3, kFarthest) || !numbers(a["rot"], p.rot, 3, kFarthest)) return Entry::Broken;
    if (a.count("scl") && !(numbers(a["scl"], &p.scale, 1, kLargest) && p.scale > 0)) return Entry::Broken;
    return Entry::Usable;
}

/// The '>' closing the tag that starts at @p from, skipping quoted attribute values: a decoration's name may
/// hold a literal '>' (gw2.homes: "Café Guide Beacon&#xA;&lt;c=@flavor>..."), legal XML inside quotes. The
/// first '>' alone ended the tag early, the prop looked open, and the reader skipped to the next </prop>,
/// dropping hundreds of decorations (Skywatch Refuge: 737 of 2000 read, 2026-11-11).
size_t tag_end(std::string_view xml, size_t from) {
    char quote = 0;
    for (size_t k = from; k < xml.size(); ++k) {
        const char c = xml[k];
        if (quote) { if (c == quote) quote = 0; }
        else if (c == '"' || c == '\'') quote = c;
        else if (c == '>') return k;
    }
    return std::string::npos;
}

} // namespace

bool parse_homestead_xml(const std::string& text, HomesteadLayout& out, std::string& err,
                         std::vector<std::string>* warnings) {
    out = HomesteadLayout{};
    const auto refuse = [&](std::string why) {
        out = HomesteadLayout{};
        err = std::move(why);
        return false;
    };
    const char* const kForeign = "This is not a homestead or guild hall layout.";
    const char* const kDamaged = "The layout file is damaged or cut off.";
    if (text.size() > kHomesteadMaxBytes) return refuse("The file is too large for a layout.");
    const std::string_view xml(text);
    std::vector<std::string_view> open;   // the elements the reader is in, outermost first
    bool started = false, finished = false;
    size_t index = 0;
    HomesteadProp prop;
    Entry entry = Entry::Broken;
    const auto keep = [&] {
        if (entry == Entry::Usable) {
            out.props.push_back(std::move(prop));
        } else if (entry == Entry::Unplaced) {
            ++out.unplaced;
        } else {
            ++out.broken;
            if (warnings && out.broken <= 100)
                warnings->push_back("homestead: decoration entry " + std::to_string(index + 1) +
                                    " has no usable id, place, turn or size; skipped");
        }
        ++index;
    };
    size_t i = 0;
    while (!finished) {
        i = xml.find('<', i);
        if (i == std::string_view::npos) break;
        const std::string_view rest = xml.substr(i);
        const char* until = rest.starts_with("<!--") ? "-->" : rest.starts_with("<?") ? "?>"
                          : rest.starts_with("<![CDATA[") ? "]]>" : nullptr;
        if (until) {
            const size_t e = xml.find(until, i + 2);
            if (e == std::string_view::npos) break;
            i = e + 2;
            continue;
        }
        if (rest.starts_with("<!")) return refuse(started ? kDamaged : kForeign);   // a document type: the game writes none
        const size_t end = tag_end(xml, i);
        if (end == std::string_view::npos) break;
        const bool closing = rest.starts_with("</");
        std::string_view body = xml.substr(i + (closing ? 2 : 1), end - i - (closing ? 2 : 1));
        const bool empty = !closing && body.ends_with('/');
        if (empty) body.remove_suffix(1);
        const std::string_view name = body.substr(0, body.find_first_of(" \t\r\n"));
        body.remove_prefix(name.size());
        i = end + 1;
        if (closing) {
            if (open.empty() || open.back() != name) return refuse(kDamaged);
            open.pop_back();
            if (open.empty()) finished = true;
            else if (open.size() == 1 && name == "prop") keep();
            continue;
        }
        if (!started) {
            if (name != "Decorations") return refuse(kForeign);
            started = true;
            auto a = attributes(body);
            out.mapId = whole(a["mapId"]);
            out.mapName = a["mapName"];
            out.version = static_cast<int>(whole(a["version"]));
            if (a.count("type")) out.type = static_cast<int>(std::min(whole(a["type"]), 255u));
            if (out.type > kLayoutAny)
                return refuse("This is a layout of another kind (type " + std::to_string(out.type) +
                              "). Castlemist can show homestead and guild hall layouts only.");
            if (empty) finished = true;
            else open.push_back(name);
            continue;
        }
        if (name.empty() || name.find('<') != std::string_view::npos) return refuse(kDamaged);
        if (open.size() == 1 && name == "prop") {
            if (index >= kHomesteadMaxProps)
                return refuse("The layout has more than " + std::to_string(kHomesteadMaxProps) + " decorations.");
            prop = HomesteadProp{};
            auto a = attributes(body);
            entry = prop_of(a, prop);
            if (empty) keep();
        } else if (open.size() == 2 && open.back() == "prop" && name == "payload" && !empty) {
            auto a = attributes(body);
            prop.payload = unescape(xml.substr(i, xml.substr(i).find('<')));
            prop.payloadType = a.count("pt") ? static_cast<int>(std::min(whole(a["pt"]), 255u)) : 1;
            prop.payloadVersion = a.count("v") ? static_cast<int>(std::min(whole(a["v"]), 255u)) : 1;
        }
        if (!empty) {
            if (open.size() >= 32) return refuse(kDamaged);
            open.push_back(name);
        }
    }
    if (!started) return refuse(kForeign);
    if (!finished) return refuse(kDamaged);
    return true;
}

bool read_homestead_file(const std::filesystem::path& path, HomesteadLayout& out, std::string& err,
                         std::vector<std::string>* warnings) {
    out = HomesteadLayout{};
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        err = "The layout file could not be opened.";
        return false;
    }
    const auto size = std::filesystem::file_size(path, ec);
    if (!ec && size > kHomesteadMaxBytes) {
        err = "The file is too large for a layout.";
        return false;
    }
    std::ifstream in(path, std::ios::binary);
    std::string text(ec ? 0 : static_cast<size_t>(size), '\0');
    if (ec || !in || !in.read(text.data(), static_cast<std::streamsize>(text.size()))) {
        err = "The layout file could not be read.";
        return false;
    }
    return parse_homestead_xml(text, out, err, warnings);
}

size_t append_homestead(const HomesteadLayout& layout, const std::function<uint32_t(uint32_t)>& modelOf,
                        WorldScene& scene, const std::string& group, std::vector<std::string>* warnings) {
    std::unordered_map<uint32_t, uint32_t> modelIndex;
    for (uint32_t m = 0; m < scene.models.size(); ++m)
        if (!scene.models[m].permutation) modelIndex.emplace(scene.models[m].fileId, m);
    std::unordered_map<uint32_t, uint32_t> resolved;   // decoration -> model fileId
    std::unordered_set<uint32_t> missing;
    size_t added = 0;
    for (const HomesteadProp& h : layout.props) {
        auto r = resolved.find(h.decoration);
        if (r == resolved.end()) r = resolved.emplace(h.decoration, modelOf(h.decoration)).first;
        if (r->second == 0) {
            if (missing.insert(h.decoration).second && warnings)
                warnings->push_back("homestead: decoration " + std::to_string(h.decoration) + " (" + h.name +
                                    ") has no model; its props skipped");
            continue;
        }
        auto [it, isNew] = modelIndex.try_emplace(r->second, uint32_t(scene.models.size()));
        if (isNew) scene.models.push_back(PropModel{r->second});
        PropInstance inst;
        inst.model = it->second;
        for (int k = 0; k < 3; ++k) { inst.pos[k] = h.pos[k]; inst.rot[k] = h.rot[k]; }
        inst.scale = h.scale;
        inst.group = group;
        client_world_matrix(h.pos, h.rot, h.scale, inst.world);
        scene.props.push_back(std::move(inst));
        ++added;
    }
    return added;
}

HomesteadReport homestead_report(const HomesteadLayout& layout, const std::function<uint32_t(uint32_t)>& modelOf) {
    HomesteadReport r;
    r.broken = layout.broken;
    r.unplaced = layout.unplaced;
    r.total = layout.props.size() + layout.broken + layout.unplaced;
    std::unordered_map<uint32_t, size_t> at;   // decoration -> its place in missing, or npos when it has a model
    constexpr size_t kFound = static_cast<size_t>(-1);
    for (const HomesteadProp& h : layout.props) {
        auto it = at.find(h.decoration);
        if (it == at.end()) {
            const bool found = modelOf(h.decoration) != 0;
            it = at.emplace(h.decoration, found ? kFound : r.missing.size()).first;
            if (!found) r.missing.push_back({h.decoration, h.name, 0});
        }
        if (it->second == kFound) ++r.placed;
        else ++r.missing[it->second].count;
    }
    std::stable_sort(r.missing.begin(), r.missing.end(), [](const auto& x, const auto& y) { return x.count > y.count; });
    return r;
}

namespace {

/// "1997" -> "1,997".
std::string grouped(size_t n) {
    std::string s = std::to_string(n);
    for (size_t at = s.size(); at > 3; at -= 3) s.insert(at - 3, ",");
    return s;
}

/// A decoration's name for a sentence: its first line, without colour marks ("<c=@flavor>").
std::string short_name(const HomesteadReport::Missing& m) {
    std::string o;
    bool mark = false;
    for (char c : m.name) {
        if (c == '\n' || c == '\r' || o.size() >= 60) break;
        if (c == '<') mark = true;
        else if (c == '>' && mark) mark = false;
        else if (!mark) o += c;
    }
    if (o.size() >= 60) {   // not in the middle of a letter
        while (!o.empty() && (static_cast<unsigned char>(o.back()) & 0xC0) == 0x80) o.pop_back();
        if (!o.empty() && static_cast<unsigned char>(o.back()) >= 0xC0) o.pop_back();
    }
    return o.empty() ? "decoration " + std::to_string(m.decoration) : o;
}

} // namespace

std::string homestead_summary(const HomesteadReport& r) {
    if (r.total == 0) return "The layout is empty: it has no decorations.";
    if (r.placed == r.total) return r.total == 1 ? "The decoration is placed." : "All " + grouped(r.total) + " decorations are placed.";
    std::string s = grouped(r.placed) + " of " + grouped(r.total) + " decorations are placed.";
    if (!r.missing.empty()) {
        s += " There is no model to show for: ";
        constexpr size_t kNamed = 5;
        for (size_t i = 0; i < std::min(kNamed, r.missing.size()); ++i)
            s += (i ? ", " : "") + short_name(r.missing[i]) + " (" + grouped(r.missing[i].count) + ")";
        if (r.missing.size() > kNamed) s += " and " + grouped(r.missing.size() - kNamed) + " more kinds";
        s += ".";
    }
    if (r.unplaced)
        s += r.unplaced == 1 ? " 1 has no place or no turn in the file: the game leaves it out too."
                             : " " + grouped(r.unplaced) + " have no place or no turn in the file: the game leaves them out too.";
    if (r.broken) s += r.broken == 1 ? " 1 entry in the file is damaged." : " " + grouped(r.broken) + " entries in the file are damaged.";
    return s;
}

bool homestead_sphere(const WorldScene& scene, float centre[3], float& radius) {
    std::vector<float> at[3];
    for (const PropInstance& p : scene.props)
        if (p.group == kHomesteadGroup)
            for (int k = 0; k < 3; ++k) at[k].push_back(p.world[12 + k]);
    if (at[0].empty()) return false;
    float d2 = 0;
    for (int k = 0; k < 3; ++k) {
        std::sort(at[k].begin(), at[k].end());
        const size_t cut = at[k].size() / 20;
        const float lo = at[k][cut], hi = at[k][at[k].size() - 1 - cut];
        centre[k] = (lo + hi) / 2;
        d2 += (hi - lo) * (hi - lo) / 4;
    }
    radius = std::max(std::sqrt(d2), 200.0f);
    return true;
}

void clear_for_layer(WorldScene& scene) {
    scene.terrain = Terrain{};
    scene.models.clear();
    scene.props.clear();
    scene.collision = Collision{};
    scene.water = Water{};
    scene.zones = ZoneScatter{};
    scene.motion = Motion{};
    scene.environment.lights = {};
}

} // namespace castlemist::world
