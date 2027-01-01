/// @file
/// @brief Compare with my screenshot (castlemist/ui/shell_map_compare.h).

#include "castlemist/ui/shell_map_compare.h"

#include "castlemist/core/env.h"
#include "castlemist/render/world_sky.h"
#include "castlemist/ui/shell_map_names.h"
#include "castlemist/ui/shell_map_window.h"
#include "castlemist/ui/shell_tools.h"
#include "castlemist/world/day_clock.h"
#include "castlemist/world/live_moments.h"
#include "detail/app_state.h"
#include "detail/compare_pair.h"
#include "detail/map_window_still.h"
#include "detail/picture_folder.h"

#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <future>
#include <iterator>
#include <optional>
#include <utility>

namespace castlemist::ui::shell {

namespace cw = castlemist::world;
namespace img = castlemist::img;
using MC = MapControl;

namespace {

constexpr float kDegrees = 57.29577951f;
constexpr const wchar_t* kFolderPref = L"MapCompareScreenshots";

std::string print(const char* format, ...) {
    char b[400];
    va_list a;
    va_start(a, format);
    std::vsnprintf(b, sizeof b, format, a);
    va_end(a);
    return b;
}

std::string local_time(double unix_time, const wchar_t* format) {
    const std::time_t t = static_cast<std::time_t>(unix_time);
    std::tm local{};
    wchar_t b[64] = L"";
    if (localtime_s(&local, &t) == 0) std::wcsftime(b, std::size(b), format, &local);
    return wide_to_utf8(b);
}

std::wstring env_wide(const char* name) { return utf8_to_wide(castlemist::core::env::text(name)); }

img::PictureView view_of(const img::Image& i) { return {static_cast<int>(i.width), static_cast<int>(i.height), i.rgba.data()}; }

/// A worker's answer is there; asked from tick().
template <class T>
bool came(const std::future<T>& f) {
    return f.valid() && f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

struct Pictures {
    std::string error;
    img::Image game, ours;
};

Pictures read_game_picture(const std::filesystem::path& file, std::vector<uint8_t> bytes) {
    Pictures out;
    try {
        if (bytes.empty()) bytes = read_finished_picture(file);
        if (auto p = img::decode(bytes.data(), bytes.size(), 16384)) out.game = std::move(*p);
        else out.error = "The picture could not be read. Is its file still there?";
    } catch (const std::exception&) {
        out.error = "There is not enough memory for this picture.";
    }
    return out;
}

Pictures read_saved_pictures(const SavedPair& s) {
    Pictures out;
    try {
        out.error = load_compare_pictures(s, out.game, out.ours);
    } catch (const std::exception&) {
        out.error = "There is not enough memory for this picture.";
    }
    return out;
}

CompareCamera camera_of(const FlyState& f, float fov) {
    CompareCamera c;
    std::copy_n(f.pos, 3, c.pos);
    std::copy_n(f.fwd, 3, c.dir);
    c.fov = fov;
    return c;
}

FlyState fly_of(const CompareCamera& c) {
    FlyState f;
    std::copy_n(c.pos, 3, f.pos);
    std::copy_n(c.dir, 3, f.fwd);   // its up is the world's: the Map window makes the two square
    return f;
}

bool same_view(const FlyState& a, const FlyState& b) {
    return std::equal(a.pos, a.pos + 3, b.pos) && std::equal(a.fwd, a.fwd + 3, b.fwd) && std::equal(a.up, a.up + 3, b.up);
}

/// The switches that change the picture, as they are now.
std::vector<std::string> switches_on() {
    std::vector<std::string> out;
    for (const MC c : {MC::Fog, MC::Motion, MC::SkyApprox, MC::Terrain, MC::Props, MC::Collision, MC::Water, MC::Foliage, MC::Effects, MC::Homestead}) {
        const MapControlState s = map_control_state(c);
        if (!s.checked || !s.enabled) continue;
        out.emplace_back(c == MC::Foliage && map_control_state(MC::FoliageAll).checked ? "All foliage" : map_control_label(c));
    }
    if (const MapControlState s = map_control_state(MC::Picture); s.enabled) out.push_back(wide_to_utf8(s.text));
    return out;
}

std::string look_now() {
    for (const MC c : {MC::ShadeInGame, MC::ShadeShader, MC::ShadeMaterials, MC::ShadeGeometry})
        if (map_control_state(c).checked) return map_control_label(c);
    return "";
}

/// "Day" of the button's "Sky: Day".
std::string sky_now() {
    const std::string t = wide_to_utf8(map_control_state(MC::Sky).text);
    const size_t at = t.find(": ");
    return at == std::string::npos ? t : t.substr(at + 2);
}

/// Presses the button until it says @p name. False when it never does.
bool sky_to(const std::string& name) {
    for (int k = 0; k < 5 && sky_now() != name; ++k) map_control_click(MC::Sky);
    return sky_now() == name;
}

const char* const kSkies[] = {"Day", "Dusk", "Night"};

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}
std::string capital(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

bool view_has_dusk() {
    auto t = castlemist::render::WorldSkyTime::Day;
    for (int k = 0; k < 5; ++k, t = mapwin_next_sky(t))
        if (lower(castlemist::render::world_sky_time_name(t)) == "dusk") return true;
    return false;
}

} // namespace

struct MapCompare::Impl {
    struct Item {
        uint64_t id = 0;
        ComparePair pair;
        std::filesystem::path picture;   ///< the game's file; empty for one that came from its saved files
        std::filesystem::path saved;     ///< the JSON
        bool changed = false;            ///< since it was saved
    };

    std::string version;
    bool on = false;
    bool busy = false;                   ///< in tick(): opening a map can bring the next one
    bool opens_map = false;
    std::unique_ptr<cw::LiveRecorder> recorder;
    std::unique_ptr<PictureFolder> folder;
    std::filesystem::path pairs;
    std::vector<Item> items;             ///< newest first
    uint64_t next_id = 1, current = 0;
    CompareFacts facts;
    std::vector<CompareRow> rows;
    uint64_t game_serial = 1, ours_serial = 1;
    std::string trouble;                 ///< said until the next picture

    img::Image game, ours;
    std::future<Pictures> reading;
    uint64_t reading_for = 0;            ///< the pair
    std::future<img::LineUp> measuring;
    uint64_t measuring_for = 0;          ///< ours_serial
    img::LineUp line_up;
    bool line_up_known = false;
    std::future<std::pair<std::string, std::filesystem::path>> saving;
    uint64_t saving_for = 0;

    // The open pair on the map.
    bool draw = false;                   ///< ours is drawn now; else it is the saved one
    bool asked = false;                  ///< its map was opened for it
    bool live = false;
    uint64_t gen = 0;                    ///< the view that has its camera; 0: none yet
    FlyState put;                        ///< where the view was left
    float put_fov = 0, own_fov = 0;
    std::string still_of;                ///< what the last picture of ours showed
    double still_at = 0, all_there_since = 0, drawing_since = 0;
    bool final = false;                  ///< the last one had everything

    Item* item(uint64_t id) {
        const auto it = std::find_if(items.begin(), items.end(), [id](const Item& i) { return i.id == id; });
        return id && it != items.end() ? &*it : nullptr;
    }
    Item* cur() { return item(current); }

    // ---- the list ----

    void fill_rows() {
        rows.clear();
        for (const Item& i : items) {
            CompareRow r;
            r.title = !i.pair.map_name.empty() ? i.pair.map_name : i.pair.map_id ? "Map " + std::to_string(i.pair.map_id) : "Your picture";
            r.note = local_time(i.pair.taken, L"%b %#d, %H:%M:%S") + (i.saved.empty() ? ". Not saved." : i.changed ? ". Changed, not saved." : "");
            r.current = i.id == current;
            rows.push_back(std::move(r));
        }
    }

    void read_saved() {
        for (SavedPair& s : list_compare_pairs(pairs)) {
            if (std::any_of(items.begin(), items.end(), [&](const Item& i) { return i.saved == s.file; })) continue;
            Item i;
            i.id = next_id++;
            i.pair = std::move(s.pair);
            i.saved = std::move(s.file);
            items.push_back(std::move(i));
        }
        std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.pair.taken > b.pair.taken; });
        fill_rows();
    }

    // ---- a new picture ----

    /// The map's file and name, once the maps' names are read.
    static void name_map(ComparePair& p) {
        if (!p.map_name.empty() || !p.map_id) return;
        if (const auto* m = map_names().by_id(p.map_id)) {
            p.map_name = !m->name.empty() ? m->name : m->codename;
            if (p.map_name.empty()) p.map_name = "Map " + std::to_string(p.map_id);
            if (!p.map_file && !map_stand_in({m->file_id})) p.map_file = m->file_id;
        }
    }

    static void clock(ComparePair& p) {
        if (p.taken <= 0 || !p.map_id) return;
        p.hour = cw::game_hour(p.taken);
        p.part = cw::day_part_name(cw::day_part(cw::day_cycle(p.map_id), p.hour));
        p.part_by_you = false;
    }

    void take(NewPicture&& n) {
        if (n.bytes.empty()) {
            trouble = "A new picture came, but its file never got finished.";
            return;
        }
        Item i;
        i.id = next_id++;
        i.picture = n.path;
        ComparePair& p = i.pair;
        p.picture = wide_to_utf8(n.path.filename().wstring());
        p.taken = n.time;
        if (const auto m = recorder ? recorder->pick(n.time) : std::nullopt) {
            p.from_game = true;
            p.map_id = m->place.map_id;
            std::copy_n(m->place.eye, 3, p.camera.pos);
            std::copy_n(m->place.look, 3, p.camera.dir);
            p.game_angle = m->place.fov > 0;
            p.camera.fov = m->place.fov;
            p.still = m->still;
            p.moved = m->moved, p.turned = m->turned, p.zoomed = m->zoomed;
            p.just_started = !m->still && m->moved < cw::kStillMoved && m->turned < cw::kStillTurned && m->zoomed < cw::kStillZoomed;
            want_map_names();
            name_map(p);
            clock(p);
        }
        add(std::move(i), std::move(n.bytes));
    }

    void add(Item&& i, std::vector<uint8_t> bytes) {
        const uint64_t id = i.id;
        items.insert(items.begin(), std::move(i));
        show(id, std::move(bytes));
    }

    // ---- the open pair ----

    void forget_pictures() {
        game = {};
        ours = {};
        ++game_serial, ++ours_serial;
        line_up_known = false;
    }

    /// The view is the user's again, as wide as it was.
    void let_go() {
        FlyState at;
        float fov = 0;
        uint64_t g = 0;
        if (gen && own_fov > 0 && mapwin_view(at, fov, &g) && g == gen) mapwin_set_view(at, own_fov);
        gen = 0;
        own_fov = 0;
    }

    void start_drawing() {
        still_of.clear();
        final = false;
        still_at = all_there_since = 0;
        drawing_since = cw::unix_now();
    }

    void show(uint64_t id, std::vector<uint8_t> bytes = {}) {
        const Item* i = item(id);
        if (!i) return;
        let_go();
        forget_pictures();
        trouble.clear();
        current = id;
        draw = i->saved.empty();
        asked = live = false;
        start_drawing();
        reading_for = id;
        reading = i->saved.empty() ? std::async(std::launch::async, read_game_picture, i->picture, std::move(bytes))
                                   : std::async(std::launch::async, read_saved_pictures, SavedPair{i->saved, i->pair});
        fill_rows();
    }

    void close_pair() {
        let_go();
        forget_pictures();
        current = 0;
        draw = live = false;
        fill_rows();
    }

    void picture_came() {
        Pictures p = reading.get();
        Item* i = cur();
        if (!i || reading_for != current) return;
        if (!p.error.empty()) {
            close_pair();
            trouble = p.error;
            return;
        }
        game = std::move(p.game);
        ++game_serial;
        i->pair.width = static_cast<int>(game.width), i->pair.height = static_cast<int>(game.height);
        if (!p.ours.rgba.empty() && !draw) {
            ours = std::move(p.ours);
            ++ours_serial;
            measure();
        }
    }

    void measure() {
        line_up_known = false;
        if (measuring.valid()) return;   // asked again when that one is done
        measuring_for = ours_serial;
        measuring = std::async(std::launch::async, [a = game, b = ours] { return img::line_up(view_of(a), view_of(b)); });
    }

    void measured() {
        const img::LineUp l = measuring.get();
        if (measuring_for != ours_serial) {   // of a picture that is gone
            if (!game.rgba.empty() && !ours.rgba.empty() && (final || !draw)) measure();
            return;
        }
        line_up = l;
        line_up_known = true;
        if (Item* i = cur(); i && draw && i->pair.from_game && i->pair.nudge.none()) i->pair.first = l;
    }

    /// The pair's camera on the view, and ours drawn as the map comes in.
    void drive() {
        Item* i = cur();
        if (!i || !draw || game.rgba.empty()) return;
        ComparePair& p = i->pair;
        const double now = cw::unix_now();
        if (p.from_game && !p.map_file) {
            name_map(p);
            if (!p.map_file) return;
            fill_rows();
        }
        if (p.map_file && map_file_id() != p.map_file) {
            if (asked) return close_pair();   // the user opened another one
            const uint32_t file = p.map_file;
            asked = true;
            gen = 0;
            opens_map = true;
            map_open(file);   // p may be gone after it
            opens_map = false;
            start_drawing();
            if (map_file_id() != file) {
                close_pair();
                trouble = "The map of this picture could not be opened.";
            }
            return;
        }
        FlyState at;
        float fov = 0;
        uint64_t g = 0;
        if (!mapwin_view(at, fov, &g)) return;
        if (g != gen) {
            if (!p.map_file) {   // a picture without a camera: it starts from where the view is, on this map
                p.map_file = map_file_id();
                if (const auto& of = map_names().by_file(p.map_file); !of.empty()) p.map_id = of.front()->map_id;
                p.map_name = map_names().file_name(p.map_file);
                p.camera = camera_of(at, fov);
                if (p.part.empty()) clock(p);
                fill_rows();
            }
            asked = true;
            gen = g;
            own_fov = fov;
            if (p.camera.fov <= 0) p.camera.fov = fov;
            if (!map_control_state(MC::ShadeInGame).checked) map_control_click(MC::ShadeInGame);
            apply_part();
            place();
            return;
        }
        if (!same_view(at, put) || fov != put_fov) {   // flown by hand
            p.nudge = nudge_between(p.camera, camera_of(at, fov));
            put = at;
            put_fov = fov;
            edited();
        }
        if (live) return;
        const int left = mapwin_left();
        if (left < 0) return;
        if (left > 0) all_there_since = 0;
        else if (all_there_since == 0) all_there_since = now;
        // The full-size textures are asked for a few times a second: nothing left only counts when it lasts.
        const bool late = left > 0 && now - drawing_since > 120;
        const bool all = (left == 0 && now - all_there_since > 0.8) || late;
        std::string what = look_now() + "|" + sky_now();
        for (const std::string& s : switches_on()) what += "|" + s;
        what += print("|%.4f %.4f %.4f|%.6f %.6f %.6f|%.6f", at.pos[0], at.pos[1], at.pos[2], at.fwd[0], at.fwd[1], at.fwd[2], fov);
        const bool other = what != still_of;
        if (other) final = false;
        else if (final || (!all && now - still_at < 2)) return;
        img::Image next;
        next.width = game.width;
        next.height = game.height;
        if (!mapwin_still(static_cast<int>(game.width), static_cast<int>(game.height), next.rgba)) return;
        ours = std::move(next);
        ++ours_serial;
        line_up_known = false;
        still_of = what;
        still_at = cw::unix_now();
        // The one drawn right after a change says what the new view still lacks.
        final = all && !other;
        p.look = look_now();
        p.sky = sky_now();
        p.on = switches_on();
        p.app = version;
        p.complete = final && !late;
        if (final) measure();
    }

    void place() {
        const Item* i = cur();
        if (!i || !gen) return;
        const CompareCamera c = nudged(i->pair.camera, i->pair.nudge);
        if (mapwin_set_view(fly_of(c), c.fov)) mapwin_view(put, put_fov, nullptr);
    }

    /// The sky button shows the pair's part of the day, as near as our view has it.
    void apply_part() {
        const Item* i = cur();
        if (!i || i->pair.part.empty()) return;
        const std::string& part = i->pair.part;
        if (part == "night") sky_to("Night");
        else if (part == "day" || !view_has_dusk()) sky_to("Day");
        else sky_to("Dusk");
    }

    void edited() {
        Item* i = cur();
        if (!i || i->changed) return;
        i->changed = true;
        fill_rows();
    }

    // ---- words ----

    static std::string camera_words(const ComparePair& p) {
        if (!p.from_game) return "Camera: set by hand.";
        std::string s;
        if (p.still) s = "Camera: exact. It stood still when you took the picture.";
        else if (p.just_started) s = "Camera: may be off. The game had only just begun to give its place.";
        else s = print("Camera: may be off. It was moving: up to %.0f units and %.1f\u00b0 in that second.", static_cast<double>(p.moved), static_cast<double>(p.turned + p.zoomed));
        if (!p.game_angle) s += " The game gave no view angle: set it with Width.";
        return s;
    }

    static std::string time_words(const ComparePair& p, const std::string& sky) {
        if (p.part.empty()) return "Time of day: not known. Pick one.";
        std::string s;
        if (p.part_by_you) {
            s = capital(p.part) + ", picked by you.";
        } else {
            const int minutes = static_cast<int>(p.hour * 60);
            s = print("%s, by the clock: %d:%02d in the game.", capital(p.part).c_str(), minutes / 60, minutes % 60);
            const auto* m = map_names().by_id(p.map_id);
            if (!m || m->type != 5) s += " Some places always have one time.";
        }
        if (!sky.empty() && lower(sky) != p.part) s += sky == "Off" ? " Ours has the sky off." : " Ours shows " + lower(sky) + ".";
        return s;
    }

    static std::string line_up_words(const img::LineUp& l) {
        if (!l.known) return "Castlemist can't tell how well they line up: too few edges look alike.";
        if (l.worst < 0.5) return "They line up to within half a pixel.";
        std::string s = print("Ours lies %.1f px %s and %.1f px %s", std::fabs(l.right), l.right >= 0 ? "right" : "left", std::fabs(l.down), l.down >= 0 ? "lower" : "higher");
        if (std::fabs(l.bigger) >= 0.05) s += print(", %.1f %% %s", std::fabs(l.bigger), l.bigger > 0 ? "bigger" : "smaller");
        if (std::fabs(l.turned) >= 0.05) s += print(", turned %.1f\u00b0", l.turned);
        return s + print(". Up to %.1f px at the corners.", l.worst);
    }

    /// The same shift in several exact pictures is no accident.
    std::string steady_words() const {
        std::vector<std::array<double, 3>> shifts;
        std::vector<std::array<double, 6>> moves;
        for (const Item& i : items) {
            const ComparePair& p = i.pair;
            if (!p.from_game || !p.still || p.height <= 0) continue;
            if (p.first.known && shifts.size() < 6) shifts.push_back({100 * p.first.right / p.height, 100 * p.first.down / p.height, p.first.bigger});
            if (!p.nudge.none() && moves.size() < 6) {
                std::array<double, 6> n{};
                std::copy(p.nudge.by.begin(), p.nudge.by.end(), n.begin());
                moves.push_back(n);
            }
        }
        static const char* const kReport = " Castlemist seems to read the game's camera wrong. Please report these numbers.";
        if (const auto m = steady_offset<3>(shifts, {0.3, 0.3, 0.3}))
            return print("%zu exact pictures are off the same way: %.1f %% of the height right, %.1f %% down, %.1f %% bigger.", shifts.size(), (*m)[0], (*m)[1], (*m)[2]) + kReport;
        if (const auto m = steady_offset<6>(moves, {2, 2, 2, 0.2, 0.2, 0.2}))
            return print("%zu exact pictures needed the same nudge: right %.1f, up %.1f, ahead %.1f, turn %.1f\u00b0, tilt %.1f\u00b0, width %.1f\u00b0.", moves.size(), (*m)[0], (*m)[1],
                         (*m)[2], (*m)[3], (*m)[4], (*m)[5]) + kReport;
        return "";
    }

    std::string waiting_words() const {
        if (!trouble.empty()) return trouble;
        if (!folder) return "";
        if (!folder->there()) return "There is no folder " + wide_to_utf8(folder->path().wstring()) + " yet. The game makes it with your first screenshot. Or pick another.";
        switch (recorder ? recorder->state() : cw::LiveState::Never) {
        case cw::LiveState::Never: return "Start Guild Wars 2 and enter a map.";
        case cw::LiveState::Quiet: return "The game is loading a map, or it was closed.";
        case cw::LiveState::Live: break;
        }
        return "Ready. Stand still in the game and take a screenshot.";
    }

    std::string pair_words(const ComparePair& p) const {
        if (!trouble.empty()) return trouble;
        if (game.rgba.empty()) return "Reading the picture\u2026";
        if (!draw) return "As it was saved" + (p.app.empty() ? std::string() : " with version " + p.app) + ".";
        if (p.from_game && !p.map_file) {
            const std::string why = map_names_status();
            return !why.empty() ? why : "Castlemist has no file for map " + std::to_string(p.map_id) + ".";
        }
        if (live) return p.from_game ? "Fly until both look the same." : "This picture has no camera. Fly to the same spot, then set Width.";
        if (ours.rgba.empty()) return "Opening the map\u2026";
        if (!final) return "Still loading. Ours gets better.";
        return p.complete ? "Both are ready." : "Some things did not load. Ours lacks them.";
    }

    void fill_facts() {
        CompareFacts f;
        f.on = on;
        if (on) {
            f.has_dusk = view_has_dusk();
            f.warning = steady_words();
            f.words = waiting_words();
        }
        if (const Item* i = on ? cur() : nullptr) {
            const ComparePair& p = i->pair;
            const std::string sky = draw ? sky_now() : p.sky;
            f.pair = i->id;
            f.title = !p.map_name.empty() ? p.map_name : p.picture;
            f.words = pair_words(p);
            f.camera = camera_words(p);
            f.time = time_words(p, sky);
            for (int k = 0; k < 3; ++k)
                if (sky == kSkies[k]) f.sky = k;
            for (size_t k = 0; k < f.nudge.size(); ++k) f.nudge[k] = p.nudge.by[k];
            f.nudged = !p.nudge.none();
            f.angle = nudged(p.camera, p.nudge).fov * kDegrees;
            f.ready = !ours.rgba.empty() && !game.rgba.empty();
            f.finished = f.ready && (final || !draw);
            f.as_saved = !draw;
            if (line_up_known) f.line_up = line_up_words(line_up);
            else if (f.finished) f.line_up = "Measuring how well they line up\u2026";
            f.saved = !i->saved.empty() && !i->changed;
            f.can_save = f.finished && draw && !f.saved && !live && !saving.valid();
            f.by_hand = !p.from_game && i->saved.empty() && !i->changed;
        }
        facts = std::move(f);
    }
};

// ------------------------------------------------------------------ public --

MapCompare::MapCompare(std::string version) : i_(std::make_unique<Impl>()) { i_->version = std::move(version); }
MapCompare::~MapCompare() = default;

bool MapCompare::on() const { return i_->on; }
bool MapCompare::opens_map() const { return i_->opens_map; }
const CompareFacts& MapCompare::facts() const { return i_->facts; }
const std::vector<CompareRow>& MapCompare::rows() const { return i_->rows; }
const img::Image* MapCompare::game() const { return i_->game.rgba.empty() ? nullptr : &i_->game; }
const img::Image* MapCompare::ours() const { return i_->ours.rgba.empty() ? nullptr : &i_->ours; }
uint64_t MapCompare::game_serial() const { return i_->game_serial; }
uint64_t MapCompare::ours_serial() const { return i_->ours_serial; }
const img::LineUp* MapCompare::line_up() const { return i_->line_up_known ? &i_->line_up : nullptr; }

std::wstring MapCompare::screens_folder() const {
    if (const std::wstring e = env_wide("CASTLEMIST_SCREENS_DIR"); !e.empty()) return e;
    const std::wstring kept = read_ui_pref_string(kFolderPref);
    return !kept.empty() ? kept : game_screens_folder().wstring();
}

std::wstring MapCompare::pairs_folder() const {
    if (const std::wstring e = env_wide("CASTLEMIST_COMPARE_DIR"); !e.empty()) return e;
    PWSTR p = nullptr;
    std::filesystem::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, KF_FLAG_DONT_VERIFY, nullptr, &p))) out = std::filesystem::path(p) / L"Castlemist" / L"Compare";
    CoTaskMemFree(p);
    return out.wstring();
}

void MapCompare::turn(bool on) {
    Impl& m = *i_;
    if (on == m.on) return;
    m.on = on;
    m.trouble.clear();
    if (on) {
        const std::wstring block = env_wide("CASTLEMIST_MUMBLE_LINK");
        m.recorder = std::make_unique<cw::LiveRecorder>(block.empty() ? std::wstring(cw::kLiveBlockName) : block);
        m.folder = std::make_unique<PictureFolder>(screens_folder());
        m.pairs = pairs_folder();
        want_map_names();
        m.read_saved();
    } else {
        m.close_pair();
        m.recorder.reset();
        m.folder.reset();
    }
    m.fill_facts();
}

void MapCompare::tick() {
    Impl& m = *i_;
    if (m.busy) return;
    m.busy = true;
    if (came(m.saving)) {
        const auto [error, file] = m.saving.get();
        if (Impl::Item* i = m.item(m.saving_for); i && error.empty()) {
            i->saved = file;
            i->changed = false;
        }
        m.trouble = error;
        m.fill_rows();
    }
    if (m.on) {
        for (NewPicture& n : m.folder->poll(cw::unix_now())) m.take(std::move(n));
        if (came(m.reading)) m.picture_came();
        if (came(m.measuring)) m.measured();
        m.drive();
        m.fill_facts();
    }
    m.busy = false;
}

void MapCompare::set_live(bool live) {
    Impl& m = *i_;
    if (live == m.live) return;
    if (live && !m.draw) draw_again();
    if (!live) m.drive();   // the last move by hand
    m.live = live;
    if (Impl::Item* i = m.cur(); i && !live) {
        if (!i->pair.from_game) {   // where it ended up is its camera; the nudge counts from there
            i->pair.camera = nudged(i->pair.camera, i->pair.nudge);
            i->pair.nudge = {};
        }
        m.place();   // upright again
        m.start_drawing();
    }
    m.fill_facts();
}

void MapCompare::pick(int row) {
    if (row >= 0 && static_cast<size_t>(row) < i_->items.size()) i_->show(i_->items[static_cast<size_t>(row)].id);
    i_->fill_facts();
}

void MapCompare::remove(int row) {
    Impl& m = *i_;
    if (row < 0 || static_cast<size_t>(row) >= m.items.size()) return;
    const uint64_t id = m.items[static_cast<size_t>(row)].id;
    const std::filesystem::path saved = m.items[static_cast<size_t>(row)].saved;
    if (id == m.saving_for && m.saving.valid()) return;
    if (!saved.empty()) {
        std::wstring list;   // names that each end in a zero, and one more by c_str()
        for (const wchar_t* ext : {L".json", L".png"}) {
            std::filesystem::path f = saved;
            f.replace_extension(ext);
            std::error_code ec;
            if (std::filesystem::exists(f, ec)) list += f.wstring() + L'\0';
        }
        SHFILEOPSTRUCTW op{};
        op.wFunc = FO_DELETE;
        op.pFrom = list.c_str();
        op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
        if (!list.empty() && SHFileOperationW(&op) != 0) {
            m.trouble = "The saved files could not be removed.";
            m.fill_facts();
            return;
        }
    }
    if (id == m.current) m.close_pair();
    std::erase_if(m.items, [id](const Impl::Item& i) { return i.id == id; });
    m.fill_rows();
    m.fill_facts();
}

void MapCompare::close_pair() {
    i_->trouble.clear();
    i_->close_pair();
    i_->fill_facts();
}

void MapCompare::save() {
    Impl& m = *i_;
    const Impl::Item* i = m.cur();
    if (!i || !m.facts.can_save || m.saving.valid()) return;
    m.trouble.clear();
    m.saving_for = i->id;
    m.saving = std::async(std::launch::async, [folder = m.pairs, to = i->saved, pair = i->pair, game = m.game, ours = m.ours] {
        std::filesystem::path file;
        std::string error;
        try {
            error = save_compare_pair(folder, to, pair, game, ours, file);
        } catch (const std::exception&) {
            error = "The pair was not saved.";
        }
        return std::pair(error, file);
    });
    m.fill_facts();
}

void MapCompare::draw_again() {
    Impl& m = *i_;
    if (!m.cur() || m.draw || m.game.rgba.empty()) return;
    m.draw = true;
    m.asked = false;
    m.start_drawing();
    m.edited();
    m.fill_facts();
}

void MapCompare::nudge(int part, float by) {
    Impl::Item* i = i_->cur();
    if (!i || part < 0 || part >= CompareNudge::Count) return;
    draw_again();
    i->pair.nudge.by[static_cast<size_t>(part)] += by;
    i_->edited();
    i_->place();
    i_->fill_facts();
}

void MapCompare::nudge_off() {
    Impl::Item* i = i_->cur();
    if (!i) return;
    draw_again();
    i->pair.nudge = {};
    i_->edited();
    i_->place();
    i_->fill_facts();
}

void MapCompare::set_sky(int sky) {
    Impl::Item* i = i_->cur();
    if (!i || sky < 0 || sky > 2) return;
    draw_again();
    i->pair.part = lower(kSkies[sky]);
    i->pair.part_by_you = true;
    i_->edited();
    if (i_->gen) i_->apply_part();
    i_->fill_facts();
}

void MapCompare::open_picture(const std::wstring& path) {
    Impl::Item i;
    i.id = i_->next_id++;
    i.picture = path;
    i.pair.picture = wide_to_utf8(i.picture.filename().wstring());
    i.pair.taken = picture_file_time(i.picture);
    i_->add(std::move(i), {});
    i_->fill_facts();
}

void MapCompare::ask_picture(HWND owner) {
    std::wstring file(4096, L'\0');
    OPENFILENAMEW o{};
    o.lStructSize = sizeof o;
    o.hwndOwner = owner;
    o.lpstrFilter = L"Pictures (*.jpg;*.png;*.bmp)\0*.jpg;*.jpeg;*.png;*.bmp\0";
    o.lpstrFile = file.data();
    o.nMaxFile = static_cast<DWORD>(file.size());
    o.lpstrTitle = L"Open a screenshot of the game";
    const std::wstring start = screens_folder();
    o.lpstrInitialDir = start.c_str();
    o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
    if (GetOpenFileNameW(&o)) open_picture(file.c_str());
}

void MapCompare::ask_folder(HWND owner) {
    const auto to = pick_folder(owner, L"The folder Guild Wars 2 saves its screenshots in");
    if (!to || !i_->on) return;
    if (env_wide("CASTLEMIST_SCREENS_DIR").empty()) write_ui_pref_string(kFolderPref, *to);
    i_->folder = std::make_unique<PictureFolder>(*to);
    i_->trouble.clear();
    i_->fill_facts();
}

void MapCompare::show_pairs_folder() {
    std::error_code ec;
    std::filesystem::create_directories(i_->pairs, ec);
    ShellExecuteW(nullptr, L"open", i_->pairs.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

CompareBox compare_box(const img::Image& game, const img::Image& ours, float x0, float y0, float x1, float y1) {
    const img::BoxColour a = img::box_colour(view_of(game), x0, y0, x1, y1), b = img::box_colour(view_of(ours), x0, y0, x1, y1);
    const auto colour = [](const img::BoxColour& c) {
        return static_cast<uint32_t>(std::lround(c.r)) << 16 | static_cast<uint32_t>(std::lround(c.g)) << 8 | static_cast<uint32_t>(std::lround(c.b));
    };
    const auto words = [](const img::BoxColour& c) { return print("red %.0f, green %.0f, blue %.0f, brightness %.1f", c.r, c.g, c.b, c.brightness); };
    CompareBox out;
    out.game = words(a);
    out.ours = words(b);
    const double d = b.brightness - a.brightness;
    out.difference = print("red %+ld, green %+ld, blue %+ld. ", std::lround(b.r - a.r), std::lround(b.g - a.g), std::lround(b.b - a.b));
    if (std::fabs(d) < 0.05) out.difference += "Just as bright.";
    else out.difference += print("Ours is %.1f %s", std::fabs(d), d < 0 ? "darker" : "brighter") + (a.light > 0.001 ? print(" (%.2f times the light).", b.light / a.light) : std::string("."));
    out.game_colour = colour(a);
    out.ours_colour = colour(b);
    return out;
}

img::Image compare_difference(const img::Image& game, const img::Image& ours, int boost) {
    img::Image out;
    out.width = game.width;
    out.height = game.height;
    out.rgba = img::difference_picture(view_of(game), view_of(ours), boost);
    return out;
}

} // namespace castlemist::ui::shell
