/// @file
/// @brief Compare with my screenshot (the Map window): waits for a new screenshot of the game, finds the camera
///        it was taken with, and draws the same place at the same size (src/ui/map_compare.cpp).
/// @ingroup ui
///
/// It reads the place the game gives to other programs (world/live_moments.h) and picture files, nothing else.
/// Nothing leaves this PC, and nothing is saved unless save() is called. One object, which outlives the Map
/// window's view: a pair can open another map. All of it runs on the UI thread.

#pragma once

#include <windows.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/format/picture_compare.h"
#include "castlemist/format/sdk_image.h"

namespace castlemist::ui::shell {

/// One line of the list of pairs.
struct CompareRow {
    std::string title;   ///< "Queensdale"
    std::string note;    ///< "Dec 29, 17:43:10. Not saved."
    bool current = false;
    bool operator==(const CompareRow&) const = default;
};

/// All that is shown beside the pictures, in words.
struct CompareFacts {
    bool on = false;
    std::string words;        ///< what it waits for, what still loads, or what went wrong
    uint64_t pair = 0;        ///< the open pair's number, 0: none
    std::string title;
    std::string camera;       ///< how sure the camera is
    std::string time;         ///< the time of day, and who said so
    int sky = -1;             ///< 0 day, 1 dusk, 2 night, -1 another
    bool has_dusk = false;    ///< our view can show it
    std::array<float, 6> nudge{};   ///< right, up, ahead (units), turn, tilt, view angle (degrees)
    float angle = 0;          ///< the view angle now, degrees
    bool nudged = false;
    std::string line_up;      ///< how far ours lies beside the game's
    std::string warning;      ///< the same shift in several pictures: we read the camera wrong
    bool ready = false;       ///< both pictures are there
    bool finished = false;    ///< ours has all of the map
    bool can_save = false;
    bool saved = false;       ///< the files hold it as it is now
    bool as_saved = false;    ///< ours is the saved picture, not drawn now
    bool by_hand = false;     ///< it has no camera yet: the user has to fly there
};

class MapCompare {
public:
    /// @param version the app's, kept with each pair.
    explicit MapCompare(std::string version);
    ~MapCompare();
    MapCompare(const MapCompare&) = delete;
    MapCompare& operator=(const MapCompare&) = delete;

    /// The button. Off: nothing is watched or read, and the open pair closes.
    void turn(bool on);
    bool on() const;
    /// Ten times a second while the Map window is open.
    void tick();
    /// It is opening a pair's map right now, unasked: the window must not come to the front over the game.
    bool opens_map() const;

    const CompareFacts& facts() const;
    const std::vector<CompareRow>& rows() const;
    /// The two pictures, both of one size; null while there is none. The numbers change with them.
    const castlemist::img::Image* game() const;
    const castlemist::img::Image* ours() const;
    uint64_t game_serial() const;
    uint64_t ours_serial() const;
    /// The last measured shift, for tests; null while there is none.
    const castlemist::img::LineUp* line_up() const;

    /// The view itself shows, for lining up by hand: no pictures are drawn meanwhile.
    void set_live(bool live);

    void pick(int row);
    /// Takes the pair out of the list; its saved files go to the recycle bin. The game's file stays.
    void remove(int row);
    void close_pair();
    void save();
    /// Draws a saved pair again, on its map.
    void draw_again();
    void nudge(int part, float by);
    void nudge_off();
    void set_sky(int sky);

    /// "Open a picture...": any screenshot, without a camera.
    void ask_picture(HWND owner);
    void open_picture(const std::wstring& path);
    /// "Screenshot folder...": where the game saves them. Kept.
    void ask_folder(HWND owner);
    std::wstring screens_folder() const;
    std::wstring pairs_folder() const;
    void show_pairs_folder();

private:
    struct Impl;
    std::unique_ptr<Impl> i_;
};

/// What a box shows in both pictures, in words, and its two mean colours (0xRRGGBB). The box in parts of the
/// picture, 0 to 1.
struct CompareBox {
    std::string game, ours, difference;
    uint32_t game_colour = 0, ours_colour = 0;
};
CompareBox compare_box(const castlemist::img::Image& game, const castlemist::img::Image& ours, float x0, float y0, float x1, float y1);
/// The difference picture of the two, times @p boost.
castlemist::img::Image compare_difference(const castlemist::img::Image& game, const castlemist::img::Image& ours, int boost);

} // namespace castlemist::ui::shell
