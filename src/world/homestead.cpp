/// @file
/// @brief Homestead decoration XML -> WorldScene props (world/homestead.h).

#include "castlemist/world/homestead.h"

#include "castlemist/world/props.h"

#include <cctype>
#include <cstdlib>
#include <unordered_map>
#include <unordered_set>

namespace castlemist::world {

namespace {

std::string unescape(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') { o += s[i]; continue; }
        const size_t semi = s.find(';', i);
        if (semi == std::string::npos) { o += s[i]; continue; }
        const std::string e = s.substr(i + 1, semi - i - 1);
        if (e == "amp") o += '&';
        else if (e == "lt") o += '<';
        else if (e == "gt") o += '>';
        else if (e == "quot") o += '"';
        else if (e == "apos") o += '\'';
        else if (!e.empty() && e[0] == '#') {
            const long c = e.size() > 1 && (e[1] == 'x' || e[1] == 'X') ? std::strtol(e.c_str() + 2, nullptr, 16)
                                                                        : std::strtol(e.c_str() + 1, nullptr, 10);
            if (c > 0 && c < 0x80) o += char(c);
            else if (c < 0x800) { o += char(0xC0 | (c >> 6)); o += char(0x80 | (c & 0x3F)); }
            else if (c < 0x10000) { o += char(0xE0 | (c >> 12)); o += char(0x80 | ((c >> 6) & 0x3F)); o += char(0x80 | (c & 0x3F)); }
            else { o += char(0xF0 | (c >> 18)); o += char(0x80 | ((c >> 12) & 0x3F)); o += char(0x80 | ((c >> 6) & 0x3F)); o += char(0x80 | (c & 0x3F)); }
        } else { o += s.substr(i, semi - i + 1); }
        i = semi;
    }
    return o;
}

/// The attributes of one start tag's body (between the name and '>').
std::unordered_map<std::string, std::string> attributes(const std::string& tag) {
    std::unordered_map<std::string, std::string> a;
    size_t i = 0;
    while (i < tag.size()) {
        while (i < tag.size() && (std::isspace((unsigned char)tag[i]) || tag[i] == '/')) ++i;
        const size_t k0 = i;
        while (i < tag.size() && tag[i] != '=' && !std::isspace((unsigned char)tag[i])) ++i;
        const std::string key = tag.substr(k0, i - k0);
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

bool floats3(const std::string& s, float out[3]) {
    const char* p = s.c_str();
    for (int k = 0; k < 3; ++k) {
        char* end = nullptr;
        out[k] = std::strtof(p, &end);
        if (end == p) return false;
        p = end;
    }
    return true;
}

/// The '>' closing the tag that starts at @p from, skipping quoted attribute values: a decoration's name may
/// hold a literal '>' (gw2.homes: "Café Guide Beacon&#xA;&lt;c=@flavor>..."), legal XML inside quotes. The
/// first '>' alone ended the tag early, the prop looked open, and the reader skipped to the next </prop>,
/// dropping hundreds of decorations (Skywatch Refuge: 737 of 2000 read, 2026-11-11).
size_t tag_end(const std::string& xml, size_t from) {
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

bool parse_homestead_xml(const std::string& xml, HomesteadLayout& out, std::string& err,
                         std::vector<std::string>* warnings) {
    out = HomesteadLayout{};
    const size_t root = xml.find("<Decorations");
    if (root == std::string::npos) { err = "no <Decorations> element"; return false; }
    const size_t rootEnd = tag_end(xml, root);
    if (rootEnd == std::string::npos) { err = "unterminated <Decorations> tag"; return false; }
    {
        auto a = attributes(xml.substr(root + 12, rootEnd - root - 12));
        out.mapId = uint32_t(std::strtoul(a["mapId"].c_str(), nullptr, 10));
        out.mapName = a["mapName"];
        out.version = std::atoi(a["version"].c_str());
        out.type = std::atoi(a["type"].c_str());
    }
    size_t i = rootEnd;
    size_t index = 0;
    while ((i = xml.find("<prop", i)) != std::string::npos) {
        const size_t end = tag_end(xml, i);
        if (end == std::string::npos) break;
        const bool selfClosing = end > 0 && xml[end - 1] == '/';
        auto a = attributes(xml.substr(i + 5, end - i - 5));
        HomesteadProp p;
        p.name = a["name"];
        const bool ok = !a["id"].empty() && floats3(a["pos"], p.pos);
        p.decoration = uint32_t(std::strtoul(a["id"].c_str(), nullptr, 10));
        if (!a["rot"].empty()) floats3(a["rot"], p.rot);
        if (!a["scl"].empty()) p.scale = std::strtof(a["scl"].c_str(), nullptr);
        i = end + 1;
        if (!selfClosing) {
            const size_t close = xml.find("</prop>", i);
            const std::string body = xml.substr(i, close == std::string::npos ? std::string::npos : close - i);
            const size_t pl = body.find("<payload");
            if (pl != std::string::npos) {
                const size_t ple = body.find('>', pl);
                const size_t plc = body.find("</payload>", pl);
                if (ple != std::string::npos && plc != std::string::npos && plc > ple)
                    p.payload = unescape(body.substr(ple + 1, plc - ple - 1));
            }
            if (close != std::string::npos) i = close + 7;
        }
        if (!ok) {
            if (warnings) warnings->push_back("homestead: prop " + std::to_string(index) + " has no id or pos; skipped");
        } else {
            out.props.push_back(std::move(p));
        }
        ++index;
    }
    return true;
}

size_t append_homestead(const HomesteadLayout& layout, const std::function<uint32_t(uint32_t)>& modelOf,
                        WorldScene& scene, const std::string& group, std::vector<std::string>* warnings) {
    std::unordered_map<uint32_t, uint32_t> modelIndex;
    for (uint32_t m = 0; m < scene.models.size(); ++m) modelIndex.emplace(scene.models[m].fileId, m);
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
