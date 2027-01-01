/// @file
/// @brief The shell's own popups (ui/popups.slint, ui/gallery.slint,
///        ui/materials.slint): the token decoder, the atlas bake's material
///        selection, the skybox export preview, the UV map, Dyes, the Texture
///        Gallery and Materials, and the notices that replace a message box that
///        asked nothing.
///
/// Each popup is a Slint window over its classic window, which is created but
/// never shown and stays the model (castlemist/ui/shell_popups.h): this class shows
/// the window when the classic code asks (the PopupHost it registers), copies the
/// model's state into it ten times a second and after each action, and sends each
/// action back to the control it stands for. The Materials window has no classic
/// controls (it is Dear ImGui): it draws from the view-model of
/// castlemist/ui/shell_materials.h.
///
/// Every Slint call is made from Slint's loop (a callback, a timer, or
/// slint::invoke_from_event_loop): the host's functions are called from classic
/// code and only queue. shell_popups.cpp holds the windows and the five small
/// popups, shell_popups_gallery.cpp the gallery, shell_popups_materials.cpp
/// Materials.

#pragma once

#include <windows.h>

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint, which exports the popups

#include "castlemist/ui/shell_materials.h"
#include "castlemist/ui/shell_popups.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;
class App;

class Popups {
public:
    explicit Popups(App& app);
    ~Popups();
    Popups(const Popups&) = delete;
    Popups& operator=(const Popups&) = delete;

    /// One window per popup, and one for notices.
    static constexpr int kNotice = cm::kPopupCount;
    static constexpr int kWindows = cm::kPopupCount + 1;

    /// The colours and the title bars, after View > Theme changed them.
    void apply_palette();
    /// Copies every open popup's state into its window.
    void refresh();

    // What the screenshot tour uses (shell_tour_popups.cpp).
    /// The window of @p p, or null while it is not on show.
    HWND window(cm::Popup p) const { return window_at(static_cast<int>(p)); }
    HWND notice_window() const { return window_at(kNotice); }
    std::wstring notice_text() const { return notices_.empty() ? std::wstring() : notices_.front().text; }
    /// The notice's OK, or the close of a question (Notice::closed, else no).
    void dismiss_notice();
    /// A question's Yes (true) or No (false).
    void answer_notice(bool yes);
    /// The question on show has buttons (the tour's log).
    bool notice_asks() const { return !notices_.empty() && !notices_.front().yes.empty(); }
    /// Types @p text into the box of control @p key, as the keyboard does.
    void type(cm::Popup p, int key, const std::string& text);
    /// A click on the element of control @p key.
    void click(cm::Popup p, int key);
    /// Item @p index of the list of control @p key.
    void choose(cm::Popup p, int key, int index) { chosen(p, key, index); }
    /// The gallery: the first cell on show, and how many are; a click on a cell.
    int gallery_first() const { return gallery_first_; }
    int gallery_shown() const { return static_cast<int>(gallery_cells_->row_count()); }
    /// How many of those have their thumbnail (or the note that there is none).
    int gallery_ready() const;
    void gallery_click(int pos, bool ctrl, bool shift);
    /// Materials: how many thumbnails of the view are drawn, and how many it wants.
    int materials_thumbs_ready() const { return mat_ready_; }
    int materials_thumbs_wanted() const { return mat_wanted_; }
    /// How many windows were shown since the start (the tour's log).
    int presented = 0;
    /// Window @p w, null when it was never made.
    slint::Window* slint_window(int w);

private:
    struct Notice {
        std::wstring text, caption;
        unsigned type = 0;
        std::wstring yes, no;               ///< a question's buttons (empty: a notice)
        std::function<void(bool)> answer;   ///< a question's answer
        std::function<void()> closed;       ///< the question was closed (unset: that is a no)
    };

    HWND window_at(int w) const { return shown_[static_cast<size_t>(w)] ? hwnd_[static_cast<size_t>(w)] : nullptr; }
    void present(cm::Popup p);
    void dismissed(cm::Popup p);
    void notice(std::wstring text, std::wstring caption, unsigned type);
    void ask(Notice n);
    void create(int w);
    void show_window(int w);
    void hide_window(int w);
    /// Once the window has its HWND: its owner, icon, title bar and place.
    void dress(int w);
    slint::CloseRequestResponse close_requested(int w);
    /// Calls @p f with window @p w's component, if it exists.
    template <typename F>
    void with(int w, F&& f);
    /// Runs @p fn on the loop's next turn (what may open a picker must not run in a callback).
    void later(std::function<void()> fn);
    /// The model's controls, in popup_controls() order.
    void refresh_controls(cm::Popup p);
    void edited(cm::Popup p, int key, const slint::SharedString& text);
    void chosen(cm::Popup p, int key, int index);

    void refresh_token();
    void refresh_bake();
    void refresh_sky();
    void refresh_uv();
    void refresh_dyes();
    void show_notice();

    // shell_popups_gallery.cpp
    void create_gallery();
    void refresh_gallery();
    void gallery_view_changed();
    slint::Image gallery_thumb(const cm::GalleryCell& c);

    // shell_popups_materials.cpp
    void create_materials();
    void refresh_materials();
    enum class MatPlace { Slot, Preview, Texture, Cell };   ///< each draws the pictures at a size of its own
    slint::Image material_image(const cm::MatImage& img, MatPlace place, float points, bool& has);

    App& app_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::optional<slint::ComponentHandle<TokenDecoderPopup>> token_;
    std::optional<slint::ComponentHandle<BakeSelectPopup>> bake_;
    std::optional<slint::ComponentHandle<SkyPreviewPopup>> sky_;
    std::optional<slint::ComponentHandle<UvMapPopup>> uv_;
    std::optional<slint::ComponentHandle<DyesPopup>> dyes_;
    std::optional<slint::ComponentHandle<GalleryPopup>> gallery_;
    std::optional<slint::ComponentHandle<MaterialsPopup>> materials_;
    std::optional<slint::ComponentHandle<NoticePopup>> notice_;
    std::array<bool, kWindows> shown_{};
    std::array<HWND, kWindows> hwnd_{};
    std::array<std::shared_ptr<slint::VectorModel<PCtl>>, cm::kPopupCount> ctl_;
    std::deque<Notice> notices_;  ///< the first one is on show
    slint::Timer timer_;

    // Bake select
    std::shared_ptr<slint::VectorModel<BakeRowData>> bake_rows_ = std::make_shared<slint::VectorModel<BakeRowData>>();
    // Sky preview, UV map: what their pictures were made from
    uint64_t sky_stamp_ = 0;
    uint64_t uv_stamp_ = 0;
    int uv_w_ = 0, uv_h_ = 0;
    // Dyes
    std::shared_ptr<slint::VectorModel<DyeChannelData>> dye_channels_ = std::make_shared<slint::VectorModel<DyeChannelData>>();
    std::shared_ptr<slint::VectorModel<DyeCellData>> dye_cells_ = std::make_shared<slint::VectorModel<DyeCellData>>();
    uint64_t dye_stamp_ = 0;

    // Texture Gallery
    std::shared_ptr<slint::VectorModel<TgCell>> gallery_cells_ = std::make_shared<slint::VectorModel<TgCell>>();
    uint64_t gallery_list_stamp_ = 0, gallery_cell_stamp_ = 0;
    int gallery_first_ = 0, gallery_cols_ = 0, gallery_rows_ = 0;
    bool gallery_dirty_ = true;
    uint32_t gallery_top_id_ = 0;  ///< the first entry on show, to stay on it when the list changes
    /// Thumbnails as Slint draws them, by base id; the oldest go first.
    struct Thumb {
        slint::Image image;
        uint64_t used = 0;
        int side = 0;   ///< the box it was made for, in pixels
    };
    std::unordered_map<uint32_t, Thumb> gallery_thumbs_;
    uint64_t gallery_clock_ = 0;

    // Materials
    std::shared_ptr<slint::VectorModel<MtSlot>> mat_slots_ = std::make_shared<slint::VectorModel<MtSlot>>();
    std::shared_ptr<slint::VectorModel<MtShader>> mat_shaders_ = std::make_shared<slint::VectorModel<MtShader>>();
    std::shared_ptr<slint::VectorModel<MtTexture>> mat_textures_ = std::make_shared<slint::VectorModel<MtTexture>>();
    std::shared_ptr<slint::VectorModel<MtProperty>> mat_properties_ = std::make_shared<slint::VectorModel<MtProperty>>();
    std::shared_ptr<slint::VectorModel<slint::SharedString>> mat_engine_ = std::make_shared<slint::VectorModel<slint::SharedString>>();
    std::shared_ptr<slint::VectorModel<MtCell>> mat_cells_ = std::make_shared<slint::VectorModel<MtCell>>();
    /// The session's thumbnails as Slint draws them, by the session's own image; the
    /// mark tells when other pixels came to live at the same address.
    struct MatThumb {
        slint::Image image;
        uint32_t mark = 0;
        int side = 0;   ///< the box it was made for, px
    };
    std::map<std::pair<const void*, MatPlace>, MatThumb> mat_images_;
    uint64_t mat_generation_ = 0;
    int mat_ready_ = 0, mat_wanted_ = 0;
};

/// CASTLEMIST_SHELL_TOUR_SET=popups with CASTLEMIST_SHELL_TOUR=<dir>: a screenshot
/// tour of every popup on the data that is open, into <dir> with a tour.txt
/// (shell_tour_popups.cpp). Null when the variable does not name it; the shell's own
/// tour runs then.
std::shared_ptr<void> make_popup_tour(App& app, const std::string& dir);

} // namespace castlemist::shell
