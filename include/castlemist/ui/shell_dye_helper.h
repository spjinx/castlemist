/// @file
/// @brief The dye helper of Character Creation: one set of dyes for all that is worn, and a dye found by its colour.
/// @ingroup ui
///
/// DyeHelper is the controller; the window is src/shell/dyes_window.cpp over src/shell/ui/dyes.slint. The rules are
/// char_dyes.h's. It never touches the character itself: DyeHost::put does, a whole set as one change.
///
/// Row 0 is the user's set, a draft until put_on(); the others are what is worn, where a dye goes on at once.
/// A colour comes from a number, a picture, or a place on the screen. A picture is read into memory and goes nowhere;
/// of the screen only the one pixel asked for is read.
///
/// UI thread only.

#pragma once

#include <windows.h>

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/format/colour_match.h"
#include "castlemist/ui/char_dyes.h"

namespace castlemist::ui {
class ToolWorker;
}

namespace castlemist::ui::shell {

/// The character the helper works on.
struct DyeHost {
    std::function<const cmap::Palette*()> palette;
    std::function<std::vector<char_editor::DyeThing>()> things;   ///< what is worn now; empty: no character
    std::function<bool()> busy;                                   ///< a change is still on its way
    std::function<void(const char_editor::Editor::Picks&)> put;   ///< one change, one step back
    std::function<void()> undo, redo;                             ///< the character's last change, whatever it was
    std::function<bool()> can_undo, can_redo;
};

/// A picture made small enough to show, and its main colours.
struct DyePicture {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    std::vector<colour::MainColour> main;
    std::string error;   ///< why there is none
};
/// Decodes @p file (the bytes of a PNG, JPEG, BMP, ...). Any thread.
DyePicture read_dye_picture(const std::vector<uint8_t>& file);
/// The bytes of a picture file; empty when it cannot be read or is larger than any picture. Any thread.
std::vector<uint8_t> picture_file_bytes(const std::wstring& path);
/// A bitmap in memory (CF_DIB, CF_DIBV5) with a .bmp file's header before it. Empty: it is none.
std::vector<uint8_t> bmp_of_dib(const std::vector<uint8_t>& dib);
/// A picture on the clipboard as the bytes of a file, or those of a picture file copied there. Empty: none.
std::vector<uint8_t> clipboard_picture(HWND owner);
/// The colour of one pixel of the screen.
std::optional<colour::Rgb8> screen_colour(POINT at);

class DyeHelper {
public:
    explicit DyeHelper(DyeHost host);
    ~DyeHelper();
    DyeHelper(const DyeHelper&) = delete;
    DyeHelper& operator=(const DyeHelper&) = delete;

    std::function<void()> on_change;

    struct Box {
        enum class Kind { None, Skin, Own, Dye };   ///< no such channel, the skin colour, an empty one of the set, a dye
        Kind kind = Kind::None;
        colour::Rgb8 rgb{};
        std::string name;       ///< the dye's
        std::string material;   ///< "cloth", ...
        bool own = false;       ///< the piece's own colour
    };
    struct Row {
        std::string name;
        std::array<Box, 4> boxes;
    };
    /// "All pieces" first, then what is worn; empty without a character.
    const std::vector<Row>& rows() const { return rows_; }
    int row() const { return row_; }
    int channel() const { return channel_; }
    void select(int row, int channel);
    std::string target_text() const;   ///< "All pieces, channel 2: Abyss"

    const char_editor::DyeSet& set() const { return set_; }
    void put_on();         ///< the set, on everything
    void clear_set();
    void own_colour();     ///< the box selected: its own colour again
    void undo();
    void redo();
    bool can_undo() const;

    /// @name The list
    /// @{
    struct Found {
        uint32_t id = 0;
        std::string name, how_near;             ///< how_near: how close to the colour looked for
        colour::Rgb8 rgb{};                 ///< in the material that counts
        std::array<colour::Rgb8, 3> on{};   ///< on cloth, leather and metal
        bool worn = false;                  ///< in the box selected
    };
    const std::vector<Found>& found() const { return found_; }
    void pick(uint32_t dye);         ///< into the box selected; 0: its own colour
    void search(const std::string& words);
    /// -1: the material of the box selected; 0 cloth, 1 leather, 2 metal.
    void set_material(int material);
    int material() const { return material_; }
    /// @}

    /// @name The colour looked for
    /// @{
    void want(colour::Rgb8 rgb);
    bool want_text(const std::string& hex);   ///< false, with a status, when it is no colour
    void want_none();
    const std::optional<colour::Rgb8>& wanted() const { return want_; }
    /// @}

    /// @name A picture
    /// @{
    void open_picture(const std::wstring& path);
    void paste_picture(HWND owner);
    void close_picture();
    bool reading() const { return reading_; }
    const DyePicture& picture() const { return picture_; }
    unsigned picture_version() const { return picture_version_; }
    void want_in_picture(float x, float y);   ///< 0..1 across and down
    void want_main(int i);
    void set_from_picture();                  ///< the main colours as the set
    /// @}

    /// Sets that go with the last dye picked.
    const std::vector<char_editor::ReadySet>& ready_sets() const { return ready_; }
    std::string ready_from() const;
    void use_ready(int i);
    /// The colour of @p dye in the set's channel @p channel.
    colour::Rgb8 swatch(uint32_t dye, int channel) const;

    const std::string& status() const { return status_; }
    /// The character changed, or may have; @p error says why the last change did not go on.
    void stale(const std::string& error = {});
    /// Reads what is worn again when it changed, and does what waited for the character.
    void poll();

private:
    void refresh();
    void settle(int row, int channel);
    void list();
    void changed();
    void put(std::function<char_editor::Editor::Picks()> picks, const std::string& said);
    void read(std::function<std::vector<uint8_t>()> bytes);
    const char_editor::DyeThing* thing() const;
    char_editor::MaterialShare share(int channel) const;   ///< the set's
    std::array<char_editor::MaterialShare, 4> shares() const;

    DyeHost host_;
    std::vector<char_editor::DyeColour> book_;
    std::vector<char_editor::DyeThing> things_;
    std::vector<Row> rows_;
    int row_ = 0, channel_ = 0;
    char_editor::DyeSet set_{};
    std::vector<Found> found_;
    std::string words_, status_;
    int material_ = -1;
    std::optional<colour::Rgb8> want_;
    uint32_t start_ = 0;
    std::vector<char_editor::ReadySet> ready_;
    DyePicture picture_;
    unsigned picture_version_ = 0, reading_id_ = 0;
    bool reading_ = false, stale_ = true;
    std::deque<std::function<void()>> waiting_;   // for a change on its way
    std::unique_ptr<ToolWorker> worker_;
};

} // namespace castlemist::ui::shell
