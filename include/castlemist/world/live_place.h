/// @file
/// @brief Where the player's character is in the running game: the MumbleLink block the game
///        fills for other programs, read and turned into map space.
/// @ingroup world
///
/// The game writes its place into a small named piece of shared memory, but only when another
/// program has made that piece: it looks for one every five seconds. LiveLink makes it and reads
/// it. Nothing else of the game is touched, and nothing is ever written into the block.
///
/// The block also holds the character's name (in `identity`) and the server's address (in
/// `context`). LivePlace has no room for them: read_live_place() never copies those bytes. Of the
/// identity it takes one number, the field of view, which it looks for from the end.
///
/// How the fields and the units were proved: docs/research/gw2-live-position.md.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace castlemist::world {

/// The bytes the game maps: sizeof(LinkedMem).
inline constexpr size_t kLiveBlockBytes = 5460;
/// The block's name when the game was not started with -mumble.
inline constexpr const wchar_t* kLiveBlockName = L"MumbleLink";

/// One reading, in map space (up = -Z).
struct LivePlace {
    uint32_t tick = 0;        ///< one more at every write
    uint32_t map_id = 0;      ///< the game's map id (15: Queensdale), not a file id
    uint32_t process = 0;     ///< which game wrote it
    bool front = false;       ///< that game's window has the keyboard
    float pos[3] = {};        ///< the character's feet
    float dir[3] = {1, 0, 0}; ///< where it looks; level, one long
    float eye[3] = {};        ///< the player's camera
    float look[3] = {1, 0, 0};
    float fov = 0;            ///< of that camera, up and down, radians; 0 when it is not given
};

/// @brief One reading of @p block (@p bytes long). False when no Guild Wars 2 has written to it, or
///        its numbers are no place. The game may be writing at the same time: it is read until two
///        readings are the same.
bool read_live_place(const volatile void* block, size_t bytes, LivePlace& out);

/// What is known of the game from its readings.
enum class LiveState {
    Never,   ///< nothing has come since the start: no game, or no character in a map yet
    Quiet,   ///< it stopped: a loading screen, the character list, or the game was closed
    Live,
};

/// @brief Tells a game that writes from a block that was left behind, by its tick, and keeps to one
///        game when several write to the same block. Knows no clock: @p now is in seconds.
class LiveWatch {
public:
    /// Takes one reading (null: there was none). True: @p place is a new one to use.
    bool feed(const LivePlace* place, double now);
    LiveState state(double now) const;

private:
    uint32_t tick_ = 0, process_ = 0;
    bool seen_ = false, live_ = false;
    double last_ = 0;
};
inline constexpr double kLiveQuietAfter = 1.0;   ///< seconds without a write

/// @brief The way between readings. The game gives a new place about 25 times a second and the view is
///        drawn more often, so what at() says lies a little in the past, between two known places.
class LiveTrack {
public:
    void add(const LivePlace& place, double now);
    void clear();
    bool empty() const { return body_.empty(); }
    /// Where the character and the camera are at @p now. False before the first add().
    bool at(double now, LivePlace& out) const;

private:
    struct Point {
        double t;
        float pos[3], dir[3];
    };
    static void push(std::vector<Point>& way, const float pos[3], const float dir[3], double now);
    static void sample(const std::vector<Point>& way, double t, float pos[3], float dir[3]);
    std::vector<Point> body_, camera_;
    LivePlace last_;
};
inline constexpr double kLiveDelay = 0.08;      ///< seconds at() is behind
inline constexpr float kLiveJump = 4000;        ///< map units from one reading to the next: a waypoint, not a walk

/// @brief The block itself: joined when it is there, made when it is not. It goes away with this
///        object, unless the game or another program still has it.
class LiveLink {
public:
    /// @param name the game's -mumble name.
    explicit LiveLink(const std::wstring& name = kLiveBlockName);
    ~LiveLink();
    LiveLink(const LiveLink&) = delete;
    LiveLink& operator=(const LiveLink&) = delete;

    /// False: Windows refused it, or a program has made one that is too small.
    bool ok() const { return view_ != nullptr; }
    bool read(LivePlace& out) const;

private:
    void* file_ = nullptr;
    const void* view_ = nullptr;
};

} // namespace castlemist::world
