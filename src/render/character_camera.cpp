/// @file
/// @brief The game's cameras before a character (castlemist/render/character_camera.h).

#include "castlemist/render/character_camera.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

#include "detail/state.h"

namespace castlemist::render {
namespace {

// The client's table for the item preview, in its own order of races.
constexpr std::array<std::pair<std::string_view, PreviewFraming>, 5> kPreview{{
    {"Asura", {310, 0.52f, 37}},
    {"Charr", {580, 0.54f, 73}},
    {"Human", {435, 0.69f, 70}},
    {"Norn", {555, 0.73f, 96}},
    {"Sylvari", {435, 0.62f, 64}},
}};

// Measured on the races' own bodies at rest: chin to hair or horns, ear to ear, with some air.
constexpr std::array<std::pair<std::string_view, HeadFraming>, 10> kHeads{{
    {"AsuraMale", {43, 37}},
    {"AsuraFemale", {43, 32}},
    {"CharrMale", {108, 36.5f}},
    {"CharrFemale", {107.5f, 36}},
    {"HumanMale", {74, 18}},
    {"HumanFemale", {71.5f, 18}},
    {"NornMale", {101.5f, 23}},
    {"NornFemale", {92, 20}},
    {"SylvariMale", {75, 19}},
    {"SylvariFemale", {74.5f, 20}},
}};

} // namespace

const PreviewFraming& preview_framing(std::string_view race) {
    for (const auto& [name, framing] : kPreview)
        if (race.starts_with(name)) return framing;
    return kPreview[2].second;
}

HeadFraming head_framing(std::string_view race) {
    if (race.empty()) race = "HumanMale";
    for (const auto& [name, framing] : kHeads)
        if (name.starts_with(race)) return framing;
    return kHeads[4].second;
}

float CharacterPlace::fov_y() const { return 2.0f * std::atan(half_tan()); }

CharacterPlace character_place(CharacterCamera camera, std::string_view race, float zoom, float turn) {
    const PreviewFraming& f = preview_framing(race);
    const HeadFraming head = head_framing(race);
    CharacterPlace p;
    p.distance = f.distance;
    p.level = 0.85f * f.offset;
    p.turn = turn;
    if (camera == CharacterCamera::Face) {
        p.bottom = head.middle - 0.5f * head.height;
        p.top = head.middle + 0.5f * head.height;
    } else {
        const float height =
            2.0f * std::tan(0.5f * kPreviewDiagonal) * f.distance / std::sqrt(kPreviewAspect * kPreviewAspect + 1.0f);
        p.bottom = p.level - f.anchor * height;
        p.top = p.bottom + height;
    }
    p.bottom = head.middle + (p.bottom - head.middle) * zoom;
    p.top = head.middle + (p.top - head.middle) * zoom;
    return p;
}

void zoom_range(CharacterCamera camera, std::string_view race, float& nearest, float& farthest) {
    const CharacterPlace p = character_place(camera, race), whole = character_place(CharacterCamera::Preview, race);
    nearest = 0.35f * head_framing(race).height / (p.top - p.bottom);
    farthest = 1.8f * (whole.top - whole.bottom) / (p.top - p.bottom);
}

CharacterPlace fitted(CharacterPlace p, float aspect) {
    const float more = kPreviewAspect / std::max(aspect, 0.05f);
    if (more <= 1.0f) return p;
    const float middle = 0.5f * (p.bottom + p.top), half = 0.5f * (p.top - p.bottom) * more;
    p.bottom = middle - half;
    p.top = middle + half;
    return p;
}

CharacterPlace between(const CharacterPlace& a, const CharacterPlace& b, float t) {
    CharacterPlace p;
    for (float CharacterPlace::* f : {&CharacterPlace::distance, &CharacterPlace::level, &CharacterPlace::bottom,
                                      &CharacterPlace::top, &CharacterPlace::turn})
        p.*f = a.*f + (b.*f - a.*f) * t;
    return p;
}

void place_character(const CharacterPlace& p) {
    g_portrait = {};
    g_rot = mul(rotX(1.5707963f), rotY(p.turn));   // as home_view() stands it up, from the front
    const Vec3 at = transformPoint({-g_center.x, -g_center.y, -p.level - g_center.z}, g_rot);
    g_focus[0] = at.x / g_radius;
    g_focus[1] = at.y / g_radius;
    g_focus[2] = at.z / g_radius;
    g_dist = p.distance / g_radius;
    g_fov_y = p.fov_y();
    g_shift_y = p.shift();
    g_home_fitted = false;
}

} // namespace castlemist::render
