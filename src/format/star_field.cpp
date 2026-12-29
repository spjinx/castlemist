/// @file
/// @brief The STAR packfile in plain types, its range, CSV and JSON (format/star_field.h).

#include "castlemist/format/star_field.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>

#include "castlemist/native/gw2model.hpp"

namespace castlemist::format {

namespace {

/// parseStars() reads a fixed layout and never looks a type up, but Extractor
/// insists on a template with a "types" table; an empty one does.
const nlohmann::json& no_template() {
    static const nlohmann::json tpl = {{"types", nlohmann::json::object()}};
    return tpl;
}

/// A float as text with 9 significant digits (reads back to the same float);
/// "nan", "inf", "-inf" for the rest.
std::string float_text(float f) {
    if (std::isnan(f)) return "nan";
    if (std::isinf(f)) return f > 0 ? "inf" : "-inf";
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.9g", static_cast<double>(f));
    return buf;
}

/// The same value as a JSON number: the double nearest the 9-digit text, so it
/// prints short (0.1f as 0.100000001, not 0.10000000149011612) and still reads
/// back to the float. Non-finite values are null.
nlohmann::json float_json(float f) {
    if (!std::isfinite(f)) return nullptr;
    return std::strtod(float_text(f).c_str(), nullptr);
}

} // namespace

StarField read_star_field(const uint8_t* data, size_t size) {
    StarField out;
    if (!data || size < 12 || data[0] != 'P' || data[1] != 'F') {
        out.error = "not a PF packfile";
        return out;
    }
    try {
        const std::vector<uint8_t> bytes(data, data + size);
        const model::Extractor::MapStars ms = model::Extractor(bytes, no_template()).parseStars();
        out.present = ms.present;
        out.scale = ms.scale;
        out.atlas = ms.atlas;
        out.error = ms.error;
        out.stars.reserve(ms.stars.size());
        for (const auto& s : ms.stars) out.stars.push_back({s.e0, s.e1, s.u0, s.u1, s.v0, s.v1});
    } catch (const std::exception& e) {
        out.stars.clear();
        out.error = std::string("STAR: ") + e.what();
    }
    if (!out.present && out.error.empty()) out.error = "packfile has no STAR chunk";
    return out;
}

StarFieldRange star_field_range(const StarField& field) {
    StarFieldRange r;
    for (const Star& s : field.stars) {
        if (!std::isfinite(s.e0) || !std::isfinite(s.e1)) {
            ++r.non_finite;
            continue;
        }
        if (!r.any) {
            r.az_min = r.az_max = s.e0;
            r.el_min = r.el_max = s.e1;
            r.any = true;
            continue;
        }
        r.az_min = std::fmin(r.az_min, s.e0);
        r.az_max = std::fmax(r.az_max, s.e0);
        r.el_min = std::fmin(r.el_min, s.e1);
        r.el_max = std::fmax(r.el_max, s.e1);
    }
    return r;
}

StarQuad star_quad(const Star& s, float scale, float radius) {
    StarQuad q;
    if (!std::isfinite(s.e0) || !std::isfinite(s.e1) || !(radius > 0)) return q;
    const float c0 = std::cos(s.e0), s0 = std::sin(s.e0), c1 = std::cos(s.e1), s1 = std::sin(s.e1);
    q.c[0] = c1 * c0;
    q.c[1] = -c1 * s0;
    q.c[2] = -s1;
    q.eL[0] = s0;
    q.eL[1] = c0;
    q.eD[0] = s1 * c0;
    q.eD[1] = -s1 * s0;
    q.eD[2] = c1;
    const float au = 2500 * scale * (s.u1 - s.u0) / radius, av = 2500 * scale * (s.v1 - s.v0) / radius;
    if (std::isfinite(au) && std::isfinite(av) && au > 0 && av > 0) {
        q.au = au;
        q.av = av;
    }
    return q;
}

std::string star_field_csv(const StarField& field) {
    std::string out = "index,azimuth,elevation,u0,u1,v0,v1\n";
    out.reserve(out.size() + field.stars.size() * 72);
    for (size_t i = 0; i < field.stars.size(); ++i) {
        const Star& s = field.stars[i];
        out += std::to_string(i);
        for (float f : {s.e0, s.e1, s.u0, s.u1, s.v0, s.v1}) {
            out += ',';
            out += float_text(f);
        }
        out += '\n';
    }
    return out;
}

nlohmann::json star_field_json(const StarField& field) {
    const StarFieldRange r = star_field_range(field);
    nlohmann::json j;
    j["scale"] = float_json(field.scale);
    j["count"] = field.stars.size();
    j["atlasFileId"] = field.atlas ? nlohmann::json(field.atlas) : nlohmann::json(nullptr);
    j["azimuth"] = r.any ? nlohmann::json{{"min", float_json(r.az_min)}, {"max", float_json(r.az_max)}}
                         : nlohmann::json(nullptr);
    j["elevation"] = r.any ? nlohmann::json{{"min", float_json(r.el_min)}, {"max", float_json(r.el_max)}}
                           : nlohmann::json(nullptr);
    nlohmann::json stars = nlohmann::json::array();
    for (size_t i = 0; i < field.stars.size(); ++i) {
        const Star& s = field.stars[i];
        stars.push_back({{"index", i},
                         {"azimuth", float_json(s.e0)},
                         {"elevation", float_json(s.e1)},
                         {"u0", float_json(s.u0)},
                         {"u1", float_json(s.u1)},
                         {"v0", float_json(s.v0)},
                         {"v1", float_json(s.v1)}});
    }
    j["stars"] = std::move(stars);
    return j;
}

} // namespace castlemist::format
