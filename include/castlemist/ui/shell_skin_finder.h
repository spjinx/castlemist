/// @file
/// @brief The dye helper's other half: the skins that go with a color.
/// @ingroup ui
///
/// SkinFinder is the controller; the window is src/shell/dyes_window.cpp's page Skins. What a skin's colors are:
/// ripper/skin_colours.h. They are read once per archive, on a few threads with a low priority, and kept in a file.
/// Closing the window ends the reading; what is read is kept, and the next time goes on from there.
///
/// UI thread only.

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "castlemist/ripper/skin_colours.h"

namespace castlemist::ui::shell {

class SkinFinder {
public:
    enum class Map { Ready, Coming, None };   ///< the game's item data: there, being read, and nobody reads it
    struct Host {
        std::function<std::string()> dat_path;    ///< "" for none open
        std::function<std::string()> archive;     ///< which one it is (db::bound_archive)
        std::function<std::filesystem::path()> kept;   ///< the file the colors are kept in
        std::function<Map()> map;
        std::function<void()> hold_map, let_map_go;    ///< around everything that reads it on another thread
        std::function<std::string(uint32_t skin)> name;     ///< "" when it has none
        std::function<std::string(uint32_t skin)> what;     ///< "Chest, heavy"
        std::function<int(uint32_t skin)> kind;             ///< 1 armor, 2 a weapon, 3 a back item
        std::function<void(uint32_t file)> open;            ///< shows the model
        /// Both on a worker. @p dat is null without an archive.
        std::function<std::vector<ripper::SkinPaint>(Gw2Dat* dat)> list;
        std::function<ripper::SkinColours(Gw2Dat* dat, const ripper::SkinPaint& skin)> read;
        /// Puts the skin on the character; says why not, "" when it is on its way. Null: there is no character to put it on.
        std::function<std::string(uint32_t skin)> wear;
    };
    static Host app_host();

    explicit SkinFinder(Host host);
    ~SkinFinder();
    SkinFinder(const SkinFinder&) = delete;
    SkinFinder& operator=(const SkinFinder&) = delete;

    std::function<void()> on_change;

    /// The page is on show or not. The first time the colors are read.
    void show(bool on);
    void want(const std::optional<colour::Rgb8>& rgb);
    void search(const std::string& words);
    void set_kind(int kind);   ///< 0 all, else as Host::kind
    int kind() const { return kind_; }

    struct Found {
        uint32_t skin = 0, file = 0;
        std::string name, what;
        std::string share;                        ///< "62%": how much of the skin has the color
        std::vector<ripper::SkinColour> main;     ///< its colors, the largest first
        bool fixed = false;                       ///< armor or a back item that takes no dye
    };
    static constexpr size_t kMost = 300;
    const std::vector<Found>& found() const { return found_; }   ///< at most kMost, the ones with the most of it first
    size_t found_in_all() const { return in_all_; }
    /// What to say in the list's place, "" when there is a list.
    std::string empty_text() const;
    /// How far the reading is, 0 to 1; below 0 when nothing is being read.
    float progress() const { return progress_; }
    const std::string& status() const { return status_; }
    void say(const std::string& status);

    void open(size_t i);
    void wear(size_t i);
    bool can_wear() const { return host_.wear != nullptr; }

    /// Brings in what was read and makes the list again when something changed. A few times a second.
    void poll();

private:
    struct Reading;
    void start();
    void stop();      // the threads end; what they read is kept
    void keep() const;
    void take();
    void list();

    Host host_;
    std::unique_ptr<Reading> reading_;
    std::string of_;                              // the archive the colors are of
    std::vector<ripper::SkinColours> book_;
    std::unordered_map<uint32_t, std::string> names_;
    std::vector<Found> found_;
    size_t in_all_ = 0;
    std::optional<colour::Rgb8> want_;
    std::string words_, status_, trouble_;
    int kind_ = 0;
    float progress_ = -1;
    bool shown_ = false, whole_ = false, dirty_ = false;
    Map map_ = Map::Ready;
    unsigned long long listed_at_ = 0;
};

} // namespace castlemist::ui::shell
