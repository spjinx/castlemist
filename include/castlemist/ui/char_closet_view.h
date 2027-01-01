/// @file
/// @brief What the outfit closet shows (char_closet.h): the small picture of each look, and two
///        looks side by side.
/// @ingroup ui
///
/// UI thread only. No Slint here: src/shell/closet_panel.cpp draws the page.
#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/character/closet_store.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ui/char_closet.h"
#include "castlemist/ui/char_creator.h"

namespace castlemist::ripper {
class CharacterComposer;
}
namespace castlemist::ui {
class CharacterView;
class ModelSurface;
class ToolWorker;
}

namespace castlemist::ui::char_editor {

/// The pictures of the looks: each from its file, or drawn from the game's data and then kept there. The whole
/// character as in the game's preview window, standing, with nothing behind it.
class ClosetPictures {
public:
    static constexpr int kWidth = 240, kHeight = 326;
    struct Picture {
        int w = 0, h = 0;
        std::vector<uint8_t> px;   ///< RGBA; empty: it could not be made
    };

    /// @p parent hosts a window that never shows.
    ClosetPictures(HWND parent, Gw2Dat& dat);
    ~ClosetPictures();
    ClosetPictures(const ClosetPictures&) = delete;
    ClosetPictures& operator=(const ClosetPictures&) = delete;

    /// Null: on its way, on_picture tells. @p file: ClosetStore::picture().
    const Picture* get(const character::ClosetLook& look, const std::filesystem::path& file,
                       const std::shared_ptr<const composite::Composite>& comp);
    std::function<void(const std::string& id)> on_picture;
    int drawn() const { return drawn_; }   ///< the ones that had no file
    bool busy() const { return !waiting_.empty() || drawing_; }

private:
    struct Job {
        std::string id;
        std::filesystem::path file;
        std::string race;
        character::CharacterManifest manifest;
        ripper::AssemblyOptions options;
    };
    void next();
    void shoot(std::shared_ptr<const ModelPreview> model);
    void step();
    void came(const std::string& id, Picture picture);

    HWND parent_ = nullptr;
    Gw2Dat& dat_;
    std::unique_ptr<ToolWorker> worker_;
    std::unique_ptr<ModelSurface> surface_;   // made for the first picture there is no file for
    std::shared_ptr<CharacterView> view_;
    std::shared_ptr<ripper::CharacterComposer> composer_;
    std::shared_ptr<std::atomic<bool>> stop_ = std::make_shared<std::atomic<bool>>(false);
    std::map<std::string, Picture> there_;
    std::deque<std::string> order_;           // of there_, the oldest first
    std::map<std::string, bool> asked_;
    std::deque<Job> waiting_;
    bool drawing_ = false;
    int drawn_ = 0;
};

/// Two characters side by side: the same camera, turned and zoomed together, the same clip and moment. Each is
/// live, so the one on show can still be changed. The second one needs a Game 1:1 view, a character and
/// textures of its own; all of that goes with this object.
class SideBySide {
public:
    /// @p main: the character on show, with its pane.
    SideBySide(HWND parent, Gw2Dat& dat, CharCreator& main);
    ~SideBySide();
    SideBySide(const SideBySide&) = delete;
    SideBySide& operator=(const SideBySide&) = delete;

    /// @p left null: the character on show. Either can be put in again. False + @p error when it cannot be shown.
    bool show(const character::ClosetLook* left, const character::ClosetLook& right, const composite::Composite& comp, std::string& error);
    /// One came in, or could not be made: note() says why.
    std::function<void()> on_change;
    /// Both over @p r, with @p gap pixels between them.
    void place(const RECT& r, int gap);
    void hide();
    /// After another display mode, clip or moment of the character on show.
    void follow();
    bool busy() const;
    std::string note() const;
    CharCreator* left() { return left_ ? left_.get() : &main_; }
    CharCreator* right() { return right_.get(); }

private:
    bool put(std::unique_ptr<CharCreator>& into, const character::ClosetLook& look, const composite::Composite& comp, std::string& error);
    void turned(const CharCreator& by);

    HWND parent_ = nullptr;
    Gw2Dat& dat_;
    CharCreator& main_;
    std::unique_ptr<CharCreator> left_, right_;
    std::string error_;
};

} // namespace castlemist::ui::char_editor
