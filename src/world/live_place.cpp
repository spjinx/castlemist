/// @file
/// @brief The game's MumbleLink block (castlemist/world/live_place.h).

#include "castlemist/world/live_place.h"

#include "castlemist/world/frame.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

namespace castlemist::world {
namespace {

// Byte offsets in the block. Those the game writes were read in its program (gw2-live-position.md).
constexpr size_t kTick = 4, kAvatar = 8, kAvatarFront = 20, kGame = 44, kCamera = 556, kCameraFront = 568, kIdentity = 592;
constexpr size_t kContext = 1108, kMapId = kContext + 28, kUiState = kContext + 48, kProcess = kContext + 80;
constexpr uint32_t kHasKeyboard = 1u << 3;   // of kUiState
constexpr wchar_t kGameName[] = L"Guild Wars 2";

/// What is taken out of the block, and all of it.
struct Taken {
    uint32_t tick, map, ui, process;
    float avatar[3], front[3], camera[3], look[3], fov;
    wchar_t game[std::size(kGameName)];
};

template <class T>
void take(const volatile uint8_t* from, T& to) {
    auto* out = reinterpret_cast<uint8_t*>(&to);
    for (size_t i = 0; i < sizeof(T); ++i) out[i] = from[i];
}

/// The field of view in the identity's text, or 0. The text starts with the character's name, so it is
/// searched from its end and nothing but the digits behind "fov" is taken; a name has no quotes in it.
float field_of_view(const volatile uint8_t* identity) {
    constexpr size_t kMost = 256;
    constexpr char kKey[] = "\"fov\":";
    constexpr size_t kKeyLength = sizeof kKey - 1;
    const auto letter = [&](size_t i) { return i < kMost ? static_cast<unsigned>(identity[2 * i] | identity[2 * i + 1] << 8) : 0u; };
    size_t end = 0;
    while (letter(end)) ++end;
    for (size_t from = end; from >= kKeyLength; --from) {   // from: just behind the key
        size_t same = 0;
        while (same < kKeyLength && letter(from - kKeyLength + same) == static_cast<unsigned char>(kKey[same])) ++same;
        if (same < kKeyLength) continue;
        float value = 0, step = 1;
        bool behind_point = false;
        for (size_t i = from; i < from + 8; ++i) {
            const unsigned c = letter(i);
            if (c == '.' && !behind_point) behind_point = true;
            else if (c < '0' || c > '9') break;
            else if (behind_point) value += (step /= 10) * static_cast<float>(c - '0');
            else value = value * 10 + static_cast<float>(c - '0');
        }
        return value > 0.2f && value < 2.5f ? value : 0;   // 11 to 143 degrees; the rest is no view
    }
    return 0;
}

Taken take_all(const volatile uint8_t* b) {
    Taken t;
    std::memset(&t, 0, sizeof t);
    take(b + kTick, t.tick);
    take(b + kAvatar, t.avatar);
    take(b + kAvatarFront, t.front);
    take(b + kGame, t.game);
    take(b + kCamera, t.camera);
    take(b + kCameraFront, t.look);
    t.fov = field_of_view(b + kIdentity);
    take(b + kMapId, t.map);
    take(b + kUiState, t.ui);
    take(b + kProcess, t.process);
    return t;
}

/// The game writes (x, -z, y) of map space, places divided by 39.37.
bool to_map(const float in[3], float scale, float out[3]) {
    out[0] = in[0] * scale;
    out[1] = in[2] * scale;
    out[2] = -in[1] * scale;
    return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
}

/// One long; false for no direction at all.
bool unit(float v[3]) {
    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (!(l > 1e-4f)) return false;
    for (int k = 0; k < 3; ++k) v[k] /= l;
    return true;
}

} // namespace

bool read_live_place(const volatile void* block, size_t bytes, LivePlace& out) {
    if (!block || bytes < kLiveBlockBytes) return false;
    const auto* b = static_cast<const volatile uint8_t*>(block);
    Taken t = take_all(b);
    for (int k = 0;; ++k) {
        const Taken again = take_all(b);
        if (std::memcmp(&t, &again, sizeof t) == 0) break;
        if (k == 8) return false;   // the next frame reads again
        t = again;
    }
    if (std::memcmp(t.game, kGameName, sizeof kGameName) != 0 || !t.map) return false;
    LivePlace p;
    p.tick = t.tick;
    p.map_id = t.map;
    p.process = t.process;
    p.front = (t.ui & kHasKeyboard) != 0;
    p.fov = t.fov;
    constexpr float kScale = static_cast<float>(kMapUnitsPerMetre);
    if (!to_map(t.avatar, kScale, p.pos) || !to_map(t.front, 1, p.dir) || !to_map(t.camera, kScale, p.eye) || !to_map(t.look, 1, p.look)) return false;
    p.dir[2] = 0;
    const LivePlace none;
    if (!unit(p.dir)) std::copy_n(none.dir, 3, p.dir);
    if (!unit(p.look)) std::copy_n(p.dir, 3, p.look);
    out = p;
    return true;
}

// ------------------------------------------------------------------ watch --

bool LiveWatch::feed(const LivePlace* p, double now) {
    if (!p) return false;
    if (!seen_) {
        // The first reading may be years old: only a change shows that somebody writes.
        seen_ = true;
        tick_ = p->tick;
        process_ = p->process;
        last_ = now;
        return false;
    }
    if (p->tick == tick_ && p->process == process_) return false;
    // Several games write to one block in turn. The one in front wins; else the one followed so far.
    if (p->process != process_ && !p->front && live_ && now - last_ < kLiveQuietAfter) return false;
    tick_ = p->tick;
    process_ = p->process;
    last_ = now;
    live_ = true;
    return true;
}

LiveState LiveWatch::state(double now) const {
    return !live_ ? LiveState::Never : now - last_ < kLiveQuietAfter ? LiveState::Live : LiveState::Quiet;
}

// ------------------------------------------------------------------ track --

void LiveTrack::push(std::vector<Point>& way, const float pos[3], const float dir[3], double now) {
    constexpr double kStep = 0.04;   // from one place of the game's to the next
    Point p{now, {pos[0], pos[1], pos[2]}, {dir[0], dir[1], dir[2]}};
    if (!way.empty()) {
        const Point& last = way.back();
        if (std::equal(pos, pos + 3, last.pos) && std::equal(dir, dir + 3, last.dir)) return;
        if (std::hypot(pos[0] - last.pos[0], pos[1] - last.pos[1], pos[2] - last.pos[2]) > kLiveJump) way.clear();
        else if (now - last.t > 2 * kStep) {   // it stood still: it set off only now
            Point stood = last;
            stood.t = now - kStep;
            way.push_back(stood);
        }
    }
    way.push_back(p);
    // What at() can still ask for, and one before it.
    size_t old = 0;
    while (old + 2 < way.size() && way[old + 1].t < now - 1.0) ++old;
    way.erase(way.begin(), way.begin() + static_cast<std::ptrdiff_t>(old));
}

void LiveTrack::sample(const std::vector<Point>& way, double t, float pos[3], float dir[3]) {
    size_t i = way.size() - 1;
    while (i > 0 && way[i].t > t) --i;
    const Point &a = way[i], &b = way[std::min(i + 1, way.size() - 1)];
    const float f = b.t > a.t ? static_cast<float>(std::clamp((t - a.t) / (b.t - a.t), 0.0, 1.0)) : 1.0f;
    for (int k = 0; k < 3; ++k) {
        pos[k] = a.pos[k] + (b.pos[k] - a.pos[k]) * f;
        dir[k] = a.dir[k] + (b.dir[k] - a.dir[k]) * f;
    }
    if (!unit(dir)) std::copy_n(b.dir, 3, dir);   // turned right round
}

void LiveTrack::add(const LivePlace& p, double now) {
    if (!empty() && (p.map_id != last_.map_id || p.process != last_.process)) clear();
    push(body_, p.pos, p.dir, now);
    push(camera_, p.eye, p.look, now);
    last_ = p;
}

void LiveTrack::clear() {
    body_.clear();
    camera_.clear();
}

bool LiveTrack::at(double now, LivePlace& out) const {
    if (empty()) return false;
    out = last_;
    sample(body_, now - kLiveDelay, out.pos, out.dir);
    sample(camera_, now - kLiveDelay, out.eye, out.look);
    return true;
}

// ------------------------------------------------------------------- link --

LiveLink::LiveLink(const std::wstring& name) {
    // One that is there is only read. The game opens it for writing, so one made here allows that.
    file_ = OpenFileMappingW(FILE_MAP_READ, FALSE, name.c_str());
    if (!file_) file_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, static_cast<DWORD>(kLiveBlockBytes), name.c_str());
    if (file_) view_ = MapViewOfFile(file_, FILE_MAP_READ, 0, 0, kLiveBlockBytes);   // refused when it is smaller
}

LiveLink::~LiveLink() {
    if (view_) UnmapViewOfFile(view_);
    if (file_) CloseHandle(file_);
}

bool LiveLink::read(LivePlace& out) const { return read_live_place(view_, view_ ? kLiveBlockBytes : 0, out); }

} // namespace castlemist::world
