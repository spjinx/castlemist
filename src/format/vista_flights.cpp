/// @file
/// @brief Which cutscene belongs to which vista (castlemist/format/vista_flights.h).

#include "castlemist/format/vista_flights.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <tuple>

namespace castlemist::format {
namespace {

namespace cntc = castlemist::cntc;
constexpr uint32_t kCutscene = 7, kMap = 45;
constexpr float kFar = std::numeric_limits<float>::max();
constexpr float kLeftNear = 5000;   // a flight whose name does not fit has to come this near

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

/// Without the number at its end.
std::string stem(std::string_view s) {
    std::string out = lower(s);
    while (!out.empty() && (std::isdigit(static_cast<unsigned char>(out.back())) || out.back() == '_')) out.pop_back();
    return out;
}

/// "ValleyWildernessKraitTower": "ValleyWilderness"; "" with fewer than three words.
std::string first_two_words(std::string_view s) {
    int words = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const auto upper = [&](size_t k) { return std::isupper(static_cast<unsigned char>(s[k])) != 0; };
        if (upper(i) && (i == 0 || !upper(i - 1)) && ++words == 3) return std::string(s.substr(0, i));
    }
    return {};
}

uint32_t slot_at(const cntc::Object& o, uint32_t field) {
    for (const auto& [f, slot] : o.files)
        if (f == field) return slot;
    return ~0u;
}
std::string string_at(const cntc::Object& o, uint32_t field) {
    for (const auto& [f, s] : o.strings)
        if (f == field) return s;
    return {};
}

float nearest(const FlightPath& p, const std::array<float, 3>& at) {
    float best = kFar;
    for (const auto& w : p.way) best = std::min(best, std::hypot(w[0] - at[0], w[1] - at[1], w[2] - at[2]));
    return best;
}

/// The vistas of one map file that stand at one place: an instance often has the same one again.
struct Spot {
    std::array<float, 3> at{};
    std::vector<uint32_t> vistas;
    int path = -1, tier = 0;
    float away = 0;
};

} // namespace

FlightPack flight_part(const cntc::Pack& pack) {
    FlightPack out;
    out.file_id = pack.file_id;
    out.file_refs = pack.file_refs;
    for (const cntc::Object& o : pack.objects) {
        if (o.type == kCutscene) {
            const uint32_t flags = pack.u32(o, 56), slot = slot_at(o, 48);
            if ((flags & kFlightFlag) && flags < kFlightFlagEnd && slot != ~0u) out.flights.push_back(slot);
        } else if (o.type == kMap) {
            out.maps.push_back({pack.u32(o, 40), slot_at(o, 104), string_at(o, 176), string_at(o, 272)});
        }
    }
    return out;
}

FlightFiles link_flights(const std::vector<FlightPack>& packs) {
    FlightFiles out;
    const auto root = std::find_if(packs.begin(), packs.end(), [](const FlightPack& p) { return !p.file_refs.empty(); });
    if (root == packs.end()) return out;
    const auto file = [&](uint32_t slot) { return slot < root->file_refs.size() ? root->file_refs[slot] : 0u; };
    std::set<uint32_t> files;
    for (const FlightPack& p : packs) {
        for (const uint32_t s : p.flights)
            if (const uint32_t f = file(s)) files.insert(f);
        for (const FlightPack::Map& m : p.maps)
            if (const uint32_t f = file(m.file_slot)) out.maps.push_back({m.map_id, f, m.name, m.folder});
    }
    out.files.assign(files.begin(), files.end());
    std::sort(out.maps.begin(), out.maps.end(), [](const auto& a, const auto& b) { return a.map_id < b.map_id; });
    return out;
}

MapKin map_kin(std::string_view a, std::string_view b) {
    if (a.empty() || b.empty()) return MapKin::None;
    if (lower(a) == lower(b)) return MapKin::Same;
    const std::string x = stem(a), y = stem(b);
    if (x.empty() || y.empty()) return MapKin::None;
    return x.starts_with(y) || y.starts_with(x) ? MapKin::Kin : MapKin::None;
}

const VistaFlight* VistaFlights::of(uint32_t map_file, uint32_t vista) const {
    const auto it = std::lower_bound(all.begin(), all.end(), std::pair(map_file, vista),
                                     [](const VistaFlight& f, const auto& k) { return std::pair(f.map_file, f.vista) < k; });
    return it != all.end() && it->map_file == map_file && it->vista == vista ? &*it : nullptr;
}

VistaFlights pair_flights(const MapMarkers& markers, const std::vector<FlightFiles::Map>& maps, const std::vector<FlightPath>& paths) {
    struct Ground {
        std::vector<Spot> spots;
        std::set<std::pair<std::string, std::string>> names;   // name, folder
        std::vector<int> tier;                                 // of each path; 3: not for this ground
        std::vector<float> away;                               // spot by path
    };
    std::map<uint32_t, Ground> grounds;
    for (const MarkerMap& m : markers.maps)
        for (const uint32_t i : m.markers) {
            const MapMarker& v = markers.all[i];
            if (v.kind != MarkerKind::Vista || !m.map_file) continue;
            Ground& g = grounds[m.map_file];
            const auto named = std::find_if(maps.begin(), maps.end(), [&](const auto& x) { return x.map_id == m.map_id; });
            if (named != maps.end()) g.names.emplace(named->name, named->folder);
            const auto same = std::find_if(g.spots.begin(), g.spots.end(), [&](const Spot& s) {
                return std::hypot(s.at[0] - v.pos[0], s.at[1] - v.pos[1], s.at[2] - v.pos[2]) < kSameSpot;
            });
            Spot& s = same != g.spots.end() ? *same : g.spots.emplace_back(Spot{{v.pos[0], v.pos[1], v.pos[2]}, {}});
            if (std::find(s.vistas.begin(), s.vistas.end(), v.id) == s.vistas.end()) s.vistas.push_back(v.id);
        }

    for (auto& [file, g] : grounds) {
        g.away.assign(g.spots.size() * paths.size(), kFar);
        for (const FlightPath& p : paths) {
            int tier = 3;
            for (const auto& [name, folder] : g.names) {
                const MapKin kin = map_kin(p.map, name);
                const std::string two = first_two_words(p.map);
                if (kin == MapKin::Same) tier = 0;
                else if (kin == MapKin::Kin) tier = std::min(tier, 1);
                else if ((!folder.empty() && lower(folder) == lower(p.folder)) || (!two.empty() && two == first_two_words(name))) tier = std::min(tier, 2);
            }
            if (tier < 3)
                for (size_t s = 0; s < g.spots.size(); ++s) g.away[s * paths.size() + g.tier.size()] = nearest(p, g.spots[s].at);
            g.tier.push_back(tier);
        }
    }

    std::vector<bool> used(paths.size());
    for (int tier = 0; tier < 3; ++tier) {
        std::vector<std::tuple<float, Spot*, size_t>> pairs;
        for (auto& [file, g] : grounds)
            for (size_t s = 0; s < g.spots.size(); ++s)
                for (size_t p = 0; p < paths.size(); ++p)
                    if (const float d = g.away[s * paths.size() + p]; g.tier[p] <= tier && !used[p] && g.spots[s].path < 0 && d < (tier == 2 ? kLeftNear : kFar))
                        pairs.emplace_back(d, &g.spots[s], p);
        std::stable_sort(pairs.begin(), pairs.end(), [](const auto& a, const auto& b) { return std::get<0>(a) < std::get<0>(b); });
        for (const auto& [d, spot, p] : pairs) {
            if (used[p] || spot->path >= 0) continue;
            used[p] = true;
            spot->path = static_cast<int>(p);
            spot->tier = tier;
            spot->away = d;
        }
    }

    VistaFlights out;
    for (const auto& [file, g] : grounds)
        for (size_t s = 0; s < g.spots.size(); ++s) {
            const Spot& spot = g.spots[s];
            VistaFlight f;
            f.map_file = file;
            if (spot.path >= 0) {
                const size_t mine = static_cast<size_t>(spot.path);
                float next = kFar;
                for (size_t p = 0; p < paths.size(); ++p)
                    if (p != mine && g.tier[p] <= 1) next = std::min(next, g.away[s * paths.size() + p]);
                for (size_t o = 0; o < g.spots.size(); ++o)
                    if (o != s) next = std::min(next, g.away[o * paths.size() + mine]);
                f.file = paths[mine].file;
                f.away = spot.away;
                f.margin = next == kFar ? 1000.0f : std::min(1000.0f, next / std::max(spot.away, 1.0f));
                f.sure = spot.tier < 2 && f.margin >= kFlightMargin && f.away <= kFlightNear ? FlightSure::Sure : FlightSure::Guess;
            }
            for (const uint32_t v : spot.vistas) {
                f.vista = v;
                out.all.push_back(f);
            }
        }
    std::sort(out.all.begin(), out.all.end(), [](const VistaFlight& a, const VistaFlight& b) { return std::pair(a.map_file, a.vista) < std::pair(b.map_file, b.vista); });
    return out;
}

}  // namespace castlemist::format
