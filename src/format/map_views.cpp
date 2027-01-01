/// @file
/// @brief The spectator views of the PvP maps (castlemist/format/map_views.h).

#include "castlemist/format/map_views.h"

#include "castlemist/format/cntc_pack.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace castlemist::format {
namespace {

constexpr uint32_t kView = 334, kPlace = 257;
constexpr uint32_t kEye = 0x28, kAt = 0x30, kName = 0x38, kPoints = 0x48;

struct Folder {
    std::string_view name;
    uint32_t map_id;
};
constexpr Folder kFolders[] = {
    {"xD7fp", 549},    // Battle of Kyhlo
    {"azIDe", 554},    // Forest of Niflhel
    {"NRwvu", 795},    // Legacy of the Foefire
    {"bEw7/", 875},    // Temple of the Silent Storm
    {"TfTD0", 894},    // Spirit Watch
    {"VzRwB", 900},    // Skyhammer
    {"8jo9f", 984},    // Courtyard
    {"cvwAF", 984},    // the same five again
    {"lAGe9", 1011},   // Battle of Champion's Dusk
    {"13Mrf", 1163},   // Revenge of the Capricorn
    {"QXyrQ", 1171},   // Eternal Coliseum
    {"D9m+X", 1200},   // Hall of the Mists
    {"rAilT", 1201},   // Asura Arena
    {"Xw/1f", 1305},   // Djinn's Dominion
    {"eZeFu", 1328},   // Auric Span
    {"lJDv2", 1561},   // Sunjiang Backstreets
};

bool point(const cntc::Pack& p, const cntc::Object& view, uint32_t field, float (&out)[3]) {
    for (const cntc::Ref& r : view.refs) {
        if (r.field != field || r.external) continue;
        const cntc::Object* o = p.object_at(r.target_offset);
        if (!o || o->type != kPlace) return false;
        // The place holds a pointer to its first point.
        const auto to = std::find_if(o->refs.begin(), o->refs.end(), [](const cntc::Ref& x) { return x.field == kPoints && !x.external; });
        if (to == o->refs.end() || size_t{to->target_offset} + sizeof(out) > p.content.size()) return false;
        std::memcpy(out, p.content.data() + to->target_offset, sizeof(out));
        return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
    }
    return false;
}

// "lAGe9" of the name "lAGe9.i+3/8".
std::string_view folder_of(const cntc::Object& o) {
    for (const auto& [field, text] : o.strings)
        if (field == kName) return std::string_view(text).substr(0, text.find('.'));
    return {};
}

float apart(const float (&a)[3], const float (&b)[3]) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }

} // namespace

uint32_t view_folder_map(std::string_view folder) {
    for (const Folder& f : kFolders)
        if (f.name == folder) return f.map_id;
    return 0;
}

std::vector<MapView> views_of_pack(const cntc::Pack& pack) {
    std::vector<MapView> out;
    for (const cntc::Object& o : pack.objects) {
        if (o.type != kView) continue;
        MapView v;
        v.map_id = view_folder_map(folder_of(o));
        if (v.map_id && point(pack, o, kEye, v.eye) && point(pack, o, kAt, v.at) && apart(v.eye, v.at) > 1) out.push_back(v);
    }
    return out;
}

std::vector<MapView> join_views(std::vector<std::vector<MapView>> packs) {
    std::vector<MapView> out;
    for (const auto& views : packs)
        for (const MapView& v : views)
            if (std::none_of(out.begin(), out.end(), [&](const MapView& o) { return o.map_id == v.map_id && apart(o.eye, v.eye) < 1 && apart(o.at, v.at) < 1; }))
                out.push_back(v);
    std::stable_sort(out.begin(), out.end(), [](const MapView& a, const MapView& b) { return a.map_id < b.map_id; });
    return out;
}

} // namespace castlemist::format
