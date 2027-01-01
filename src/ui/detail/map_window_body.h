/// @file
/// @brief The walker's body in the Map window: who walks, the loading in the background, and what it
///        and its mount play (castlemist/ripper/travel_figure.h).
///
/// The walker itself does not change with it, nor how the map is drawn without a body.
///
/// @warning Not a public header -- internal to `src/ui/`.
#pragma once

#include <windows.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/render/world_bodies.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/travel.h"

struct Gw2Dat;

namespace castlemist::ui {

/// @brief Who walks on the map.
struct WalkWho {
    enum class Kind : uint8_t { Nobody, Plain, Look } kind = Kind::Plain;
    int race = 2, sex = 0;     ///< of a plain one: ripper::rider_race_name
    std::string look;          ///< of a saved look: character::ClosetLook::id
    bool operator==(const WalkWho&) const = default;
};
/// @brief As it is kept from one run to the next: "none", "plain 2 0", "look 3f"; and back, nullopt for anything else.
std::wstring walk_who_text(const WalkWho& who);
std::optional<WalkWho> walk_who_from(const std::wstring& text);
/// @brief "No body", "Human, male"; a saved look is "Saved look".
std::wstring walk_who_label(const WalkWho& who);

/// @brief A saved look as the menu lists it.
struct SavedLook {
    std::string id;
    std::wstring name;
};
/// @brief The looks saved in Character Creation, the newest first.
std::vector<SavedLook> saved_looks();
/// @brief The last choice; the first time the newest saved look, or else the plain human.
WalkWho first_walk_who(const std::vector<SavedLook>& looks);
void keep_walk_who(const WalkWho& who);
/// @brief One line of the menu.
struct WhoChoice {
    WalkWho who;
    std::wstring text;
    bool on = false, can = true;   ///< the one now; false: a word only
    bool group = false;            ///< the first of its kind: a line goes over it
};
/// @brief Nobody, the looks (the newest thirty), then a plain character of each race.
std::vector<WhoChoice> who_choices(const WalkWho& now, const std::vector<SavedLook>& looks);
/// @brief Them as a menu under @p button; the pick, or nothing.
std::optional<WalkWho> ask_who(HWND owner, HWND button, const std::vector<WhoChoice>& choices);

/// @brief One thing the walker of a run without a window does.
struct WalkStep {
    enum Kind : uint8_t { Keys, Ride, Turn, Look, Away, Go, Shot, Bench, Skin } kind = Keys;
    float v[3] = {0, 0, 0};             ///< the seconds, the mount, degrees (right, down), inches, a place, frames, a pick
    bool keys[8] = {}, moves[3] = {};   ///< MapWinKey, MapWinMove
};
/// @brief "w:2 ride:1 wj:0.5 shot": keys w a s d q e, f fast, g slow, j jump, c dive, m the second move, - none, and
///        their seconds; or a word with its number. "skin:1,1749836,5": the raptor (0: the glider) in this model file, in this
///        dye. What it can't read is left out.
std::vector<WalkStep> walk_steps(const std::string& text);

/// @brief The sounds' word for a kind of the map's ground (world/ground_kinds.h): "grs" for "grass"; dirt for one the
///        steps have no sound for.
const char* step_word(const std::string& ground_code);

/// @brief The map under the walker. Both null: nothing of it is asked.
struct WalkGround {
    const castlemist::world::WorldScene* scene = nullptr;
    const castlemist::world::CollisionIndex* hulls = nullptr;
};

/// @brief One walker's body and what it rides.
class MapWinBody {
public:
    MapWinBody(std::shared_ptr<Gw2Dat> dat, uint64_t archive, uint64_t gen);
    ~MapWinBody();
    MapWinBody(const MapWinBody&) = delete;
    MapWinBody& operator=(const MapWinBody&) = delete;

    /// @brief Whose body from now on. What was loaded for another goes.
    void choose(const WalkWho& who, castlemist::render::WorldView& view);
    const WalkWho& who() const;
    /// @brief UI thread, every tick: starts what is to be loaded and hands @p view a part of what came. True when
    ///        the picture changes.
    bool tick(castlemist::render::WorldView& view, castlemist::world::Ride ride);
    /// @brief The view has a new device.
    void lost();
    /// @brief The body is there to be shown (its mount may still be on its way).
    bool ready() const;
    /// @brief Something is still being loaded.
    bool loading() const;
    /// @brief For the status line: "The body is loading." or why there is none; "" = nothing to say.
    std::wstring note() const;

    /// @brief @p seconds pass for what the traveler did in them.
    void step(const castlemist::world::Traveler& traveler, const castlemist::world::TravelInput& in, float seconds, const WalkGround& ground = {});
    /// @brief It stands somewhere new: nothing blends over from before.
    void restart();
    /// @brief Puts it on the picture, @p shows of it (0..1; 0 = not at all).
    void show(castlemist::render::WorldView& view, const castlemist::world::Traveler& traveler, float shows);
    /// @brief What its steps, its jump and its landing sound like, heard from @p ear; with @p on false nothing. Once a tick.
    void hear(bool on, const castlemist::world::Traveler& traveler, const WalkGround& ground, const float ear[3]);
    /// @brief The state and the strongest clip of what moves now, for the status line and the tests.
    std::string plays() const;
    /// @brief The ground its last step was on, the feet that bend for it and what lies there, for the tests.
    std::string stands() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

}   // namespace castlemist::ui
