/// @file
/// @brief Finds the flights of all vistas in an open archive (castlemist/world/vista_flights.h).

#include "castlemist/world/vista_flights.h"

#include "castlemist/extract/cinematic_play.h"
#include "castlemist/world/dat_read.h"
#include "content_packs.h"

#include <algorithm>
#include <exception>
#include <vector>

namespace castlemist::world {

namespace fmt = castlemist::format;
namespace ex = castlemist::extract;

void flight_map_names(const std::wstring& path, std::string& map, std::string& folder) {
    std::vector<std::string> parts(1);
    for (const wchar_t c : path) {
        if (c == L'/' || c == L'\\') parts.emplace_back();
        else parts.back() += c < 0x80 ? static_cast<char>(c) : '?';
    }
    map = parts.back().substr(0, parts.back().find('.'));
    folder = parts.size() > 2 ? parts[1] : std::string();
}

fmt::VistaFlights read_vista_flights(Gw2Dat& dat, const fmt::MapMarkers& markers, const fmt::FlightFiles& files, unsigned threads,
                                     const std::function<bool()>& stop) {
    constexpr int kSteps = 90;   // a flight is some 20 seconds long
    std::vector<fmt::FlightPath> paths(files.files.size());
    if (!side_by_side(paths.size(), threads, stop, [&](size_t i) {
            try {
                const auto bytes = read_file_bytes(dat, files.files[i]);
                if (!bytes) return;
                const ex::CinematicView view = ex::read_cinematic(*bytes);
                const ex::CinematicPlay play = ex::make_cinematic_play(view, ex::cinematic_camera_sequence(view));
                if (!play.ok || play.cameras.empty()) return;
                fmt::FlightPath& p = paths[i];
                flight_map_names(play.map, p.map, p.folder);
                for (int s = 0; s <= kSteps; ++s) {
                    const double t = play.length * s / kSteps;
                    p.way.push_back(play.cameras[static_cast<size_t>(play.camera_at(t))].at(t).pos);
                }
                p.file = files.files[i];
            } catch (const std::exception&) {}   // a cutscene that cannot be read is no flight
        }))
        return {};
    std::erase_if(paths, [](const fmt::FlightPath& p) { return p.file == 0; });
    return fmt::pair_flights(markers, files.maps, paths);
}

} // namespace castlemist::world
