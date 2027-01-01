/// @file
/// @brief A screenshot and our picture of its place (detail/compare_pair.h).

#include "detail/compare_pair.h"

#include "castlemist/core/write_atomic.h"
#include "castlemist/exportgltf/png_cache.h"
#include "castlemist/ui/shell_tools.h"   // file_safe_name
#include "detail/app_state.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <fstream>
#include <iterator>

namespace castlemist::ui {

using nlohmann::json;
namespace img = castlemist::img;

namespace {

constexpr float kDegrees = 57.29577951f;
constexpr int kGap = 8;   // black pixels between the two

float heading(const float d[3]) { return std::atan2(d[0], d[1]); }   // from north, to the right
float pitch(const float d[3]) { return std::atan2(-d[2], std::hypot(d[0], d[1])); }

std::filesystem::path picture_of(const std::filesystem::path& file) {
    std::filesystem::path p = file;
    return p.replace_extension(L".png");
}

} // namespace

bool CompareNudge::none() const {
    return std::all_of(by.begin(), by.end(), [](float v) { return std::fabs(v) < 0.005f; });
}

CompareCamera nudged(const CompareCamera& s, const CompareNudge& n) {
    if (n.none()) return s;
    CompareCamera c = s;
    const float h = heading(s.dir), sh = std::sin(h), ch = std::cos(h);
    c.pos[0] += n.by[CompareNudge::Right] * ch + n.by[CompareNudge::Ahead] * sh;
    c.pos[1] += -n.by[CompareNudge::Right] * sh + n.by[CompareNudge::Ahead] * ch;
    c.pos[2] -= n.by[CompareNudge::Up];
    const float h2 = h + n.by[CompareNudge::Turn] / kDegrees;
    const float p2 = std::clamp(pitch(s.dir) + n.by[CompareNudge::Tilt] / kDegrees, -1.55f, 1.55f);
    c.dir[0] = std::sin(h2) * std::cos(p2);
    c.dir[1] = std::cos(h2) * std::cos(p2);
    c.dir[2] = -std::sin(p2);
    c.fov = std::clamp(s.fov + n.by[CompareNudge::Angle] / kDegrees, 0.1f, 2.6f);
    return c;
}

CompareNudge nudge_between(const CompareCamera& s, const CompareCamera& now) {
    CompareNudge n;
    const float h = heading(s.dir), sh = std::sin(h), ch = std::cos(h);
    const float d[3] = {now.pos[0] - s.pos[0], now.pos[1] - s.pos[1], now.pos[2] - s.pos[2]};
    n.by[CompareNudge::Right] = d[0] * ch - d[1] * sh;
    n.by[CompareNudge::Ahead] = d[0] * sh + d[1] * ch;
    n.by[CompareNudge::Up] = -d[2];
    n.by[CompareNudge::Turn] = std::remainder(heading(now.dir) - h, 6.283185307f) * kDegrees;
    n.by[CompareNudge::Tilt] = (pitch(now.dir) - pitch(s.dir)) * kDegrees;
    n.by[CompareNudge::Angle] = (now.fov - s.fov) * kDegrees;
    return n;
}

std::string compare_pair_text(const ComparePair& p) {
    json j;
    j["castlemist_compare"] = 1;
    j["app"] = p.app;
    j["map"] = {{"file", p.map_file}, {"id", p.map_id}, {"name", p.map_name}};
    j["camera"] = {{"position", {p.camera.pos[0], p.camera.pos[1], p.camera.pos[2]}},
                   {"direction", {p.camera.dir[0], p.camera.dir[1], p.camera.dir[2]}},
                   {"view_angle_radians", p.camera.fov},
                   {"from", p.from_game ? "game" : "hand"},
                   {"view_angle_from", p.game_angle ? "game" : "hand"}};
    if (p.from_game)
        j["camera"]["when_taken"] = {{"stood_still", p.still}, {"just_started", p.just_started}, {"moved_units", p.moved}, {"turned_degrees", p.turned}, {"zoomed_degrees", p.zoomed}};
    const auto& n = p.nudge.by;
    j["nudge"] = {{"right", n[0]}, {"up", n[1]}, {"ahead", n[2]}, {"turn_degrees", n[3]}, {"tilt_degrees", n[4]}, {"view_angle_degrees", n[5]}};
    j["picture"] = {{"name", p.picture}, {"taken", p.taken}, {"width", p.width}, {"height", p.height}, {"gap", kGap}};
    j["time_of_day"] = {{"part", p.part}, {"hour", p.hour}, {"from", p.part_by_you ? "you" : p.part.empty() ? "" : "clock"}};
    j["ours"] = {{"look", p.look}, {"sky", p.sky}, {"on", p.on}, {"complete", p.complete}};
    if (p.first.known)
        j["line_up_before_nudge"] = {{"right", p.first.right}, {"down", p.first.down}, {"bigger_percent", p.first.bigger}, {"turned_degrees", p.first.turned}, {"worst", p.first.worst}};
    return j.dump(2, ' ', false, json::error_handler_t::replace) + "\n";
}

std::optional<ComparePair> parse_compare_pair(const std::string& text, std::string& error) {
    try {
        const json j = json::parse(text);
        if (!j.is_object() || j.value("castlemist_compare", 0) != 1) {
            error = "It is not a saved comparison of this version.";
            return std::nullopt;
        }
        ComparePair p;
        p.app = j.value("app", "");
        const json& map = j.at("map");
        p.map_file = map.at("file").get<uint32_t>();
        p.map_id = map.value("id", 0u);
        p.map_name = map.value("name", "");
        const json& cam = j.at("camera");
        bool sound = true;
        for (size_t k = 0; k < 3; ++k) {
            p.camera.pos[k] = cam.at("position").at(k).get<float>();
            p.camera.dir[k] = cam.at("direction").at(k).get<float>();
            sound = sound && std::isfinite(p.camera.pos[k]) && std::isfinite(p.camera.dir[k]);
        }
        p.camera.fov = cam.at("view_angle_radians").get<float>();
        const float l = std::hypot(p.camera.dir[0], p.camera.dir[1], p.camera.dir[2]);
        p.from_game = cam.value("from", "") == "game";
        p.game_angle = cam.value("view_angle_from", "") == "game";
        if (const json w = cam.value("when_taken", json::object()); w.is_object()) {
            p.still = w.value("stood_still", false);
            p.just_started = w.value("just_started", false);
            p.moved = w.value("moved_units", 0.0f);
            p.turned = w.value("turned_degrees", 0.0f);
            p.zoomed = w.value("zoomed_degrees", 0.0f);
        }
        const json n = j.value("nudge", json::object());
        const char* const names[] = {"right", "up", "ahead", "turn_degrees", "tilt_degrees", "view_angle_degrees"};
        for (size_t k = 0; k < std::size(names); ++k) p.nudge.by[k] = n.value(names[k], 0.0f);
        const json& pic = j.at("picture");
        p.picture = pic.value("name", "");
        p.taken = pic.value("taken", 0.0);
        p.width = pic.at("width").get<int>();
        p.height = pic.at("height").get<int>();
        const json t = j.value("time_of_day", json::object());
        p.part = t.value("part", "");
        p.hour = t.value("hour", -1.0);
        p.part_by_you = t.value("from", "") == "you";
        const json o = j.value("ours", json::object());
        p.look = o.value("look", "");
        p.sky = o.value("sky", "");
        p.on = o.value("on", std::vector<std::string>());
        p.complete = o.value("complete", false);
        if (const auto f = j.find("line_up_before_nudge"); f != j.end()) {
            p.first.known = true;
            p.first.right = f->value("right", 0.0);
            p.first.down = f->value("down", 0.0);
            p.first.bigger = f->value("bigger_percent", 0.0);
            p.first.turned = f->value("turned_degrees", 0.0);
            p.first.worst = f->value("worst", 0.0);
        }
        if (!sound || !(l > 0.9f && l < 1.1f) || !(p.camera.fov > 0.05f && p.camera.fov < 3) || p.width <= 0 || p.height <= 0 || p.width > 16384 || p.height > 16384) {
            error = "Its numbers make no sense.";
            return std::nullopt;
        }
        return p;
    } catch (const json::exception&) {
        error = "The file is damaged.";
        return std::nullopt;
    }
}

std::vector<SavedPair> list_compare_pairs(const std::filesystem::path& folder) {
    std::vector<SavedPair> out;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->path().extension() != L".json" || !it->is_regular_file(e2) || it->file_size(e2) > 100000) continue;
        std::ifstream in(it->path(), std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), {});
        std::string why;
        if (auto p = parse_compare_pair(text, why); p && std::filesystem::exists(picture_of(it->path()), e2)) out.push_back({it->path(), std::move(*p)});
    }
    std::sort(out.begin(), out.end(), [](const SavedPair& a, const SavedPair& b) { return a.pair.taken > b.pair.taken; });
    return out;
}

std::wstring compare_pair_name(const ComparePair& p) {
    const std::time_t t = static_cast<std::time_t>(p.taken);
    std::tm local{};
    wchar_t when[64] = L"picture";
    if (localtime_s(&local, &t) == 0) std::wcsftime(when, std::size(when), L"%Y-%m-%d %H.%M.%S", &local);
    std::wstring name = when;
    if (!p.map_name.empty()) name += L" " + utf8_to_wide(p.map_name);
    return shell::file_safe_name(name.substr(0, 120));
}

std::string save_compare_pair(const std::filesystem::path& folder, const std::filesystem::path& replace, const ComparePair& p,
                              const img::Image& game, const img::Image& ours, std::filesystem::path& saved) {
    const std::string failed = "The pair was not saved. ";
    if (game.width != ours.width || game.height != ours.height || !game.width) return failed + "Our picture is not there yet.";
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (ec) return failed + "The folder could not be made.";
    std::filesystem::path file = replace;
    if (file.empty()) {
        const std::wstring name = compare_pair_name(p);
        for (int k = 1; k < 1000; ++k) {
            file = folder / (name + (k > 1 ? L" (" + std::to_wstring(k) + L")" : L"") + L".json");
            if (!std::filesystem::exists(file, ec) && !std::filesystem::exists(picture_of(file), ec)) break;
        }
    }
    try {
        const int w = static_cast<int>(game.width), h = static_cast<int>(game.height);
        const std::vector<uint8_t> both = img::side_by_side({w, h, game.rgba.data()}, {w, h, ours.rgba.data()}, kGap);
        const std::vector<uint8_t> png = castlemist::exportgltf::encode_png_bytes(2 * w + kGap, h, 3, both.data());
        if (png.empty()) return failed + "There is not enough memory for a picture this big.";
        std::string error;
        // The picture first: a pair is one once its small file is there.
        if (!castlemist::core::write_atomic(picture_of(file), png.data(), png.size(), error)) return failed + error;
        if (!castlemist::core::write_atomic(file, compare_pair_text(p), error)) {
            if (replace.empty()) std::filesystem::remove(picture_of(file), ec);
            return failed + error;
        }
    } catch (const std::bad_alloc&) {
        return failed + "There is not enough memory for a picture this big.";
    }
    saved = file;
    return "";
}

std::string load_compare_pictures(const SavedPair& s, img::Image& game, img::Image& ours) {
    std::ifstream in(picture_of(s.file), std::ios::binary);
    const std::vector<char> raw((std::istreambuf_iterator<char>(in)), {});
    const auto both = img::decode(reinterpret_cast<const uint8_t*>(raw.data()), raw.size());
    if (!both) return "The saved picture could not be read.";
    const size_t w = static_cast<size_t>(s.pair.width), h = static_cast<size_t>(s.pair.height), wide = both->width;
    if (wide != 2 * w + kGap || both->height != h) return "The saved picture is not the one this pair was saved with.";
    const auto cut = [&](size_t left, img::Image& out) {
        out.width = static_cast<uint32_t>(w);
        out.height = static_cast<uint32_t>(h);
        out.rgba.resize(w * h * 4);
        for (size_t y = 0; y < h; ++y) std::copy_n(both->rgba.data() + (y * wide + left) * 4, w * 4, out.rgba.data() + y * w * 4);
    };
    cut(0, game);
    cut(w + kGap, ours);
    return "";
}

} // namespace castlemist::ui
