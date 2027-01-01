/// @file
/// @brief A made-up Guild Wars 2 for the tests of the live position: a MumbleLink block that a test
///        fills as the game does (docs/research/gw2-live-position.md). No game is needed.
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string>

namespace made_up {

/// The block as the public documentation lays it out.
struct Block {
    uint32_t version, tick;
    float avatar[3], avatar_front[3], avatar_top[3];
    wchar_t name[256];
    float camera[3], camera_front[3], camera_top[3];
    wchar_t identity[256];
    uint32_t context_len;
    uint8_t server[28];
    uint32_t map, map_type, shard, instance, build, ui_state;
    uint16_t compass_w, compass_h;
    float compass_turn, player[2], centre[2], scale;
    uint32_t process;
    uint8_t mount, rest[256 - 85];
    wchar_t description[2048];
};
static_assert(sizeof(Block) == 5460);

struct Game {
    Block b{};
    explicit Game(uint32_t map = 15, uint32_t process = 100) {
        b.version = 2;
        wcscpy(b.name, L"Guild Wars 2");
        zoom(L"0.873");
        b.map = map;
        b.process = process;
        stand(0, 0, 0);
        see({0, -500, -300}, {0, 1, 0});
    }
    /// The identity as the game writes it, with @p fov for the field of view.
    void zoom(const std::wstring& fov) {
        const std::wstring text = L"{\"name\":\"Nobody Atall\",\"profession\":4,\"spec\":55,\"race\":4,\"map_id\":15,\"world_id\":1,"
                                  L"\"team_color_id\":0,\"commander\":false,\"map\":15,\"fov\":" + fov + L",\"uisz\":1}";
        wcscpy(b.identity, text.c_str());
    }
    /// One write: the character at map-space @p x, @p y, @p z, turned from +X towards +Y.
    void stand(float x, float y, float z, float turn = 0) {
        const float at[3] = {x / 39.37f, -z / 39.37f, y / 39.37f}, to[3] = {std::cos(turn), 0, std::sin(turn)};
        std::memcpy(b.avatar, at, sizeof at);
        std::memcpy(b.avatar_front, to, sizeof to);
        ++b.tick;
    }
    void see(std::array<float, 3> eye, std::array<float, 3> look) {
        const float at[3] = {eye[0] / 39.37f, -eye[2] / 39.37f, eye[1] / 39.37f}, to[3] = {look[0], -look[2], look[1]};
        std::memcpy(b.camera, at, sizeof at);
        std::memcpy(b.camera_front, to, sizeof to);
    }
};

/// The game's side of the shared memory: it only opens what another program made.
class Writer {
public:
    explicit Writer(const std::wstring& name) {
        file_ = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name.c_str());
        if (file_) view_ = MapViewOfFile(file_, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Block));
    }
    ~Writer() {
        if (view_) UnmapViewOfFile(view_);
        if (file_) CloseHandle(file_);
    }
    Writer(const Writer&) = delete;
    Writer& operator=(const Writer&) = delete;
    bool ok() const { return view_ != nullptr; }
    void write(const Game& g) { std::memcpy(view_, &g.b, sizeof g.b); }

private:
    HANDLE file_ = nullptr;
    void* view_ = nullptr;
};

/// A block name of this test run alone.
inline std::wstring block_name(const wchar_t* what) { return std::wstring(L"castlemist-test-") + what + L"-" + std::to_wstring(GetCurrentProcessId()); }

} // namespace made_up
