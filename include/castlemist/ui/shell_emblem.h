/// @file
/// @brief Tools > Guild emblem: make an emblem from the game's own pictures, see it, save it.
/// @ingroup ui
///
/// EmblemTool is the controller; the window is src/shell/emblem_window.cpp over
/// src/shell/ui/emblem.slint, the drawing is castlemist/ripper/guild_emblem.h. Pictures are read
/// and drawn on a worker. look_up() is the only thing that goes online, and only when it is
/// called: it asks the game's web API for one guild and keeps nothing but the emblem.
///
/// UI thread only.

#pragma once

#include <windows.h>

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/character/http.h"
#include "castlemist/ripper/guild_emblem.h"
#include "castlemist/ui/char_random.h"
#include "castlemist/ui/shell_image.h"

namespace castlemist::ui {
class ToolWorker;
class ModelSurface;
}

namespace castlemist::ui::shell {

/// What is behind the emblem in the big picture and in what is saved.
enum class EmblemUnder { Clear, White, Black, Grey };

/// The number typed over a list: every id that starts with it ("" is all). Other text finds none.
bool emblem_id_matches(uint32_t id, const std::string& typed);
/// A random emblem as the game starts one: from the lists and @p dyes, nothing turned over.
castlemist::ripper::Emblem random_emblem(const castlemist::ripper::EmblemLists& lists, const std::vector<uint32_t>& dyes,
                                         char_editor::Dice& dice);
/// A picture as the clipboard's CF_DIBV5: with its alpha, rows from the bottom.
std::vector<uint8_t> dib_v5(const std::vector<uint8_t>& rgba, int width, int height);

/// What asking for a guild came to.
struct GuildAnswer {
    std::optional<castlemist::ripper::Emblem> emblem;
    std::string problem;   ///< why there is none, for the user; never the name asked for
};
/// Asks the web API for the guild called @p name: its id, then its emblem.
GuildAnswer ask_guild(castlemist::character::HttpClient& http, const std::string& name);

class EmblemTool {
public:
    /// Where it gets things; the tests give their own.
    struct Host {
        std::function<std::string()> dat_path;       ///< "" when no archive is open
        std::function<uint64_t()> generation;        ///< another number: another archive
        /// The content map: "" when it is ready, a line to show while it is not. @p notify is told when it changes.
        std::function<std::string(HWND notify)> ensure_dyes;
        std::function<const castlemist::cmap::Palette*(uint32_t id)> palette;   ///< 0: every dye
        std::function<castlemist::ripper::EmblemLists(Gw2Dat*)> lists;
        std::function<bool(Gw2Dat*, const castlemist::ripper::EmblemImage*, const castlemist::ripper::EmblemImage*, int,
                           castlemist::ripper::EmblemLayers&)> layers;
        std::function<std::unique_ptr<castlemist::character::HttpClient>()> http;
        uint64_t seed = 0;
    };
    static Host app_host();

    enum Change : unsigned { Lists = 1, Thumbs = 2, Picture = 4, Dyes = 8, State = 16, Status = 32, All = 63 };
    static constexpr int kThumb = 64;
    struct DyeCell {
        uint32_t id = 0;
        uint32_t rgb = 0;       ///< the game's color patch
        std::string name;
    };

    EmblemTool(HWND top, Host host);
    ~EmblemTool();
    EmblemTool(const EmblemTool&) = delete;
    EmblemTool& operator=(const EmblemTool&) = delete;

    std::function<void(unsigned changes)> on_change;
    void set_window(HWND top) { top_ = top; }   ///< for the file window and the clipboard
    void start();
    /// Now and then: reads again when another archive was opened.
    void tick();
    bool ready() const { return lists_.complete() && !all_dyes_.empty(); }

    /// @name The two lists
    /// @{
    static constexpr uint32_t kNone = 0;            ///< "no background", our own first entry
    const std::vector<uint32_t>& shown(bool foreground) const { return shown_[foreground]; }   ///< ids
    size_t total(bool foreground) const;
    void set_search(bool foreground, const std::string& text);
    /// The small picture of @p id in the colors picked; not valid until it is read.
    ImagePixels thumb(bool foreground, uint32_t id) const;
    void pick(bool foreground, uint32_t id);
    /// @}

    const castlemist::ripper::Emblem& emblem() const { return emblem_; }
    void set_emblem(const castlemist::ripper::Emblem& e) { change_to(e); }
    /// @p e in place of the random one it opens with; when it is open already, as a step that back() takes back.
    void start_with(const castlemist::ripper::Emblem& e);
    void flip(castlemist::ripper::EmblemFlip which);
    void random();
    /// Before the last random emblem, or the last guild.
    void back();
    bool can_go_back() const { return !before_.empty(); }

    /// @name Colors: 0 the background, 1 and 2 the emblem
    /// @{
    DyeCell color(int channel) const;
    int channel() const { return channel_; }
    void set_channel(int channel);
    const std::vector<DyeCell>& dyes() const { return shown_dyes_; }
    int dye_current() const;
    void pick_dye(int cell);
    void set_dye_search(const std::string& text);
    bool every_dye() const { return every_dye_; }   ///< not only those of the game's own window
    void set_every_dye(bool on);
    /// @}

    /// @name The big picture
    /// @{
    bool solid() const { return solid_; }           ///< as banners and armor show it
    void set_solid(bool on);
    EmblemUnder under() const { return under_; }
    void set_under(EmblemUnder under);
    const ImagePixels& picture() const { return picture_; }
    void save();
    bool copy();
    /// Asks for the file; the tests put theirs here.
    static std::function<std::optional<std::wstring>(HWND owner, const std::wstring& file)> ask;
    /// @}

    /// @name On a model of the game (ripper::kEmblemModels), in the game's own shaders
    /// @{
    int shown_on() const { return on_; }        ///< 0: the picture alone, then the models by place
    void show_on(int which);
    ModelSurface* surface() const { return surface_.get(); }   ///< null until a model was asked for
    bool model_ready() const { return on_ > 0 && model_ != nullptr; }
    /// @}

    void look_up(const std::string& name);
    bool looking() const { return looking_; }

    const std::string& status() const { return status_; }
    bool busy() const;   ///< something is read or drawn, or a picture asked for is not here yet

private:
    struct Tile {
        std::shared_ptr<const castlemist::ripper::EmblemLayers> layers;
        ImagePixels picture;
        std::array<uint32_t, 2> drawn{};   ///< the colors of picture
        bool read = false;
    };
    void emit(unsigned changes) {
        if (on_change) on_change(changes);
    }
    void say(std::string text);
    void read_dyes();
    void filter(bool foreground);
    void filter_dyes();
    void read_tiles();
    void draw_tiles();
    void draw();
    void dress_model();
    void change_to(const castlemist::ripper::Emblem& now);
    void remember();
    std::vector<uint32_t> random_dyes() const;
    const castlemist::ripper::EmblemImage* find(bool foreground, uint32_t id) const;
    castlemist::ripper::ColorMatrix matrix(uint32_t dye, bool lift) const;

    HWND top_ = nullptr;
    Host host_;
    std::unique_ptr<ToolWorker> worker_;
    char_editor::Dice dice_;
    uint64_t generation_ = 0;
    unsigned asked_ = 0, drawn_ = 0;   ///< the large picture: how often asked for, and the last that came
    castlemist::ripper::EmblemLists lists_;
    std::array<std::map<uint32_t, Tile>, 2> tiles_;     ///< background, foreground
    std::array<std::vector<uint32_t>, 2> shown_;
    std::array<std::string, 2> search_;
    castlemist::ripper::Emblem emblem_, first_;   ///< first_: start_with()
    std::vector<castlemist::ripper::Emblem> before_;
    std::map<uint32_t, castlemist::cmap::PaletteColor> colors_;
    std::vector<DyeCell> all_dyes_, shown_dyes_;
    std::vector<uint32_t> game_dyes_;
    std::string dye_search_, status_;
    ImagePixels picture_;
    std::shared_ptr<const std::vector<uint8_t>> raw_;   ///< of picture_, with the alpha the game stores
    std::unique_ptr<ModelSurface> surface_;
    std::shared_ptr<ModelPreview> model_;
    int on_ = 0;
    bool dressed_ = false;                      ///< surface_ shows model_
    EmblemUnder under_ = EmblemUnder::Clear;
    int channel_ = 0;
    bool every_dye_ = false, solid_ = true, looking_ = false, waiting_ = false;
};

} // namespace castlemist::ui::shell
