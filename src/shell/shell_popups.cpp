/// @file
/// @brief The shell's popups over their classic models (shell_popups.h): the
///        windows themselves, and the token decoder, the atlas bake's material
///        selection, the skybox export preview, the UV map, Dyes and the notices.

#include "shell_popups.h"

#include "castlemist/ui/frame_pacer.h"

#include "shell_popups_util.h"

#include <chrono>
#include <cmath>

namespace castlemist::shell {

using namespace popup_util;
using std::chrono::milliseconds;
using P = cm::Popup;

namespace {

/// The windows' sizes in logical pixels (preferred-width and -height in their .slint),
/// to place each over the shell's window before it shows. The notice's height
/// follows its text.
constexpr SIZE kPreferred[Popups::kWindows] = {{720, 540}, {760, 480}, {800, 620}, {600, 660},
                                               {560, 860}, {1120, 740}, {1180, 780}, {460, 190}};

std::vector<slint::SharedString> items_of(P p, int key) {
    std::vector<slint::SharedString> out;
    for (const std::wstring& s : cm::popup_control(p, key, true).items) out.push_back(text_of(s));
    return out;
}

} // namespace

Popups::Popups(App& app) : app_(app) {
    for (auto& m : ctl_) m = std::make_shared<slint::VectorModel<PCtl>>();
    cm::PopupHost host;
    // Called from classic code (a window procedure, a posted call): act from Slint's loop.
    host.present = [this](P p) { later([this, p] { present(p); }); };
    host.dismissed = [this](P p) { later([this, p] { dismissed(p); }); };
    host.notice = [this](const std::wstring& text, const std::wstring& caption, unsigned type) {
        later([this, text, caption, type] { notice(text, caption, type); });
    };
    host.ask = [this](const std::wstring& text, const std::wstring& caption, const std::wstring& yes,
                      const std::wstring& no, std::function<void(bool)> answer, std::function<void()> closed) {
        later([this, n = Notice{text, caption, MB_ICONQUESTION, yes, no, std::move(answer), std::move(closed)}]() mutable {
            ask(std::move(n));
        });
    };
    cm::set_popup_host(std::move(host));
}

Popups::~Popups() {
    alive_.reset();
    timer_.stop();
    cm::set_popup_host({});
    for (int w = 0; w < kWindows; ++w) {
        if (w < cm::kPopupCount) cm::set_popup_window(static_cast<P>(w), nullptr);
        if (shown_[static_cast<size_t>(w)]) hide_window(w);
    }
}

void Popups::later(std::function<void()> fn) {
    slint::invoke_from_event_loop([alive = std::weak_ptr<bool>(alive_), fn = std::move(fn)] {
        if (!alive.expired()) fn();
    });
}

// ------------------------------------------------------------ the windows --

template <typename F>
void Popups::with(int w, F&& f) {
    switch (w) {
    case 0: if (token_) f(*token_); break;
    case 1: if (bake_) f(*bake_); break;
    case 2: if (sky_) f(*sky_); break;
    case 3: if (uv_) f(*uv_); break;
    case 4: if (dyes_) f(*dyes_); break;
    case 5: if (gallery_) f(*gallery_); break;
    case 6: if (materials_) f(*materials_); break;
    case 7: if (notice_) f(*notice_); break;
    default: break;
    }
}

slint::Window* Popups::slint_window(int w) {
    slint::Window* out = nullptr;
    with(w, [&](auto& ui) { out = &ui->window(); });
    return out;
}

void Popups::create(int w) {
    const auto clicked = [this](P p) {
        return [this, p](int key) { click(p, key); };
    };
    const auto text_edited = [this](P p) {
        return [this, p](int key, slint::SharedString text) { edited(p, key, text); };
    };
    const auto closing = [this](int window) {
        return [this, window] { later([this, window] { close_requested(window); }); };
    };
    switch (w) {
    case 0: {
        if (token_) return;
        token_ = TokenDecoderPopup::create();
        const auto& ui = *token_;
        ui->set_ctl(ctl_[0]);
        ui->on_clicked(clicked(P::TokenDecoder));
        ui->on_edited(text_edited(P::TokenDecoder));
        ui->on_close_popup(closing(0));
        break;
    }
    case 1: {
        if (bake_) return;
        bake_ = BakeSelectPopup::create();
        const auto& ui = *bake_;
        ui->set_ctl(ctl_[1]);
        ui->set_rows(bake_rows_);
        ui->on_clicked(clicked(P::BakeSelect));
        ui->on_row_toggled([this](int row) {
            if (row < 0 || row >= static_cast<int>(bake_rows_->row_count())) return;
            cm::bake_set_checked(row, !bake_rows_->row_data(static_cast<size_t>(row))->checked);
            refresh();
        });
        ui->on_close_popup(closing(1));
        break;
    }
    case 2: {
        if (sky_) return;
        sky_ = SkyPreviewPopup::create();
        const auto& ui = *sky_;
        ui->set_ctl(ctl_[2]);
        ui->on_clicked(clicked(P::SkyPreview));
        ui->on_slid([this](int key, int value) {
            cm::popup_set_slider(P::SkyPreview, key, value);
            refresh();
        });
        ui->on_close_popup(closing(2));
        break;
    }
    case 3: {
        if (uv_) return;
        uv_ = UvMapPopup::create();
        const auto& ui = *uv_;
        ui->set_ctl(ctl_[3]);
        ui->on_clicked(clicked(P::UvMap));
        ui->on_close_popup(closing(3));
        break;
    }
    case 4: {
        if (dyes_) return;
        dyes_ = DyesPopup::create();
        const auto& ui = *dyes_;
        ui->set_ctl(ctl_[4]);
        ui->set_channels(dye_channels_);
        ui->set_cells(dye_cells_);
        ui->on_clicked(clicked(P::Dyes));
        ui->on_edited(text_edited(P::Dyes));
        ui->on_chosen([this](int key, int index) { chosen(P::Dyes, key, index); });
        ui->on_cell_clicked([this](int i) {
            cm::dye_cell_click(i);
            refresh();
        });
        ui->on_cell_hovered([this](int i) {
            cm::dye_cell_hover(i);
            refresh_controls(P::Dyes);
        });
        ui->on_close_popup(closing(4));
        break;
    }
    case 5:
        if (gallery_) return;
        create_gallery();
        (*gallery_)->on_clicked(clicked(P::Gallery));
        (*gallery_)->on_edited(text_edited(P::Gallery));
        (*gallery_)->on_close_popup(closing(5));
        break;
    case 6:
        if (materials_) return;
        create_materials();
        (*materials_)->on_close_popup(closing(6));
        break;
    case 7: {
        if (notice_) return;
        notice_ = NoticePopup::create();
        (*notice_)->on_close_popup([this] { later([this] { dismiss_notice(); }); });
        (*notice_)->on_answer([this](bool yes) { later([this, yes] { answer_notice(yes); }); });
        break;
    }
    default: return;
    }
    with(w, [&](auto& ui) {
        apply_theme(ui);
        ui->window().on_close_requested([this, w] { return close_requested(w); });
    });
}

void Popups::show_window(int w) {
    const size_t i = static_cast<size_t>(w);
    create(w);
    slint::Window* win = slint_window(w);
    if (!win) return;
    if (shown_[i]) {
        // Already on show: bring it forward, as the classic window does.
        if (hwnd_[i]) {
            if (IsIconic(hwnd_[i])) ShowWindow(hwnd_[i], SW_RESTORE);
            // Over the shell's other windows even when Windows refuses the foreground.
            BringWindowToTop(hwnd_[i]);
            SetForegroundWindow(hwnd_[i]);
        }
        return;
    }

    // Over the shell's window, inside the screen it is on.
    const float scale = app_.ui->window().scale_factor();
    RECT area{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    RECT over = area;
    if (app_.top) {
        GetWindowRect(app_.top, &over);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(MonitorFromWindow(app_.top, MONITOR_DEFAULTTONEAREST), &mi)) area = mi.rcWork;
    }
    SIZE want = kPreferred[i];
    if (w == kNotice && !notices_.empty()) {
        // About 58 characters a line at this width; the text scrolls past fourteen lines
        // (the message after an export to Unity is about twelve).
        int lines = 1;
        int run = 0;
        for (wchar_t c : notices_.front().text) {
            if (c == L'\n' || ++run > 58) {
                ++lines;
                run = 0;
            }
        }
        want.cy = 124 + std::clamp(lines, 1, 14) * 19;
    }
    const int caption = GetSystemMetrics(SM_CYCAPTION) + GetSystemMetrics(SM_CYSIZEFRAME) * 2 + 8;
    const int width = std::min(static_cast<int>(std::lround(static_cast<float>(want.cx) * scale)),
                               static_cast<int>(area.right - area.left) - 32);
    const int height = std::min(static_cast<int>(std::lround(static_cast<float>(want.cy) * scale)),
                                static_cast<int>(area.bottom - area.top) - caption - 16);
    const int x = std::clamp(static_cast<int>(over.left + (over.right - over.left - width) / 2), static_cast<int>(area.left) + 8,
                             std::max(static_cast<int>(area.left) + 8, static_cast<int>(area.right) - width - 16));
    const int y = std::clamp(static_cast<int>(over.top + (over.bottom - over.top - height) / 2 - caption / 2),
                             static_cast<int>(area.top) + 8,
                             std::max(static_cast<int>(area.top) + 8, static_cast<int>(area.bottom) - height - caption - 8));
    win->set_size(slint::PhysicalSize({static_cast<uint32_t>(std::max(160, width)), static_cast<uint32_t>(std::max(120, height))}));
    win->set_position(slint::PhysicalPosition({x, y}));

    shown_[i] = true;
    hwnd_[i] = nullptr;
    ++presented;
    // A fresh window: nothing of the popup it last showed.
    switch (w) {
    case 2: sky_stamp_ = 0; break;
    case 3: uv_stamp_ = 0; uv_w_ = uv_h_ = 0; break;
    case 4:
        (*dyes_)->set_materials(std::make_shared<slint::VectorModel<slint::SharedString>>(items_of(P::Dyes, cm::dy_ctl::kMat0)));
        break;
    case 5:
        (*gallery_)->set_sizes(std::make_shared<slint::VectorModel<slint::SharedString>>(items_of(P::Gallery, cm::tg_ctl::kSize)));
        gallery_dirty_ = true;
        gallery_top_id_ = 0;
        gallery_list_stamp_ = gallery_cell_stamp_ = 0;
        break;
    default: break;
    }
    refresh();
    with(w, [](auto& ui) { ui->show(); });
    // The boxes start with what the model's hold.
    switch (w) {
    case 0: (*token_)->invoke_load(); break;
    case 4: (*dyes_)->invoke_load(); break;
    case 5: (*gallery_)->invoke_load(); break;
    case 6: (*materials_)->invoke_load(); break;
    default: break;
    }
    dress(w);
    if (!timer_.running()) timer_.start(slint::TimerMode::Repeated, milliseconds(100), [this] { refresh(); });
}

void Popups::dress(int w) {
    const size_t i = static_cast<size_t>(w);
    if (!shown_[i]) return;
    slint::Window* win = slint_window(w);
    if (!win) return;
    const HWND h = reinterpret_cast<HWND>(win->win32_hwnd());
    if (!h || h == hwnd_[i]) return;
    hwnd_[i] = h;
    // Owned by the shell's window: over it, minimised with it, no taskbar button of its own.
    if (app_.top) SetWindowLongPtrW(h, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(app_.top));
    // A notice is a message box: it has no maximise box either.
    const LONG_PTR drop = WS_MINIMIZEBOX | (w == kNotice ? WS_MAXIMIZEBOX : 0);
    SetWindowLongPtrW(h, GWL_STYLE, GetWindowLongPtrW(h, GWL_STYLE) & ~drop);
    SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    set_window_icon(h);
    cm::apply_titlebar(h);
    make_window_opaque(h);
    castlemist::ui::pace_paints(h);
    // What the popup opens (a folder or file picker) belongs to this window.
    if (w < cm::kPopupCount) cm::set_popup_window(static_cast<P>(w), h);
    SetForegroundWindow(h);
}

void Popups::hide_window(int w) {
    const size_t i = static_cast<size_t>(w);
    if (!shown_[i]) return;
    shown_[i] = false;
    hwnd_[i] = nullptr;
    if (w < cm::kPopupCount) cm::set_popup_window(static_cast<P>(w), nullptr);
    with(w, [](auto& ui) { ui->hide(); });
    if (w == 5) {
        gallery_thumbs_.clear();
        gallery_cells_->clear();
    } else if (w == 6) {
        mat_images_.clear();
        mat_cells_->clear();
        mat_slots_->clear();
        mat_textures_->clear();
    }
    bool any = false;
    for (bool s : shown_) any = any || s;
    if (!any) timer_.stop();
}

slint::CloseRequestResponse Popups::close_requested(int w) {
    if (w == kNotice) {
        later([this] { dismiss_notice(); });
        return slint::CloseRequestResponse::KeepWindowShown;
    }
    // The model closes as from its own title bar; its going hides this window.
    const P p = static_cast<P>(w);
    later([this, p, w] {
        cm::popup_close(p);
        if (!cm::popup_open(p)) hide_window(w);
    });
    return slint::CloseRequestResponse::KeepWindowShown;
}

void Popups::apply_palette() {
    for (int w = 0; w < kWindows; ++w) {
        with(w, [](auto& ui) { apply_theme(ui); });
        if (const HWND h = hwnd_[static_cast<size_t>(w)]; h && IsWindow(h)) cm::apply_titlebar(h);
    }
    // The UV plot is drawn in the palette's colours.
    uv_stamp_ = 0;
}

// --------------------------------------------- what the classic code asks --

void Popups::present(P p) {
    if (app_.quitting) return;
    // The model may have closed again before this ran.
    if (!cm::popup_open(p)) return;
    show_window(static_cast<int>(p));
}

void Popups::dismissed(P p) {
    // Reopened before this ran (bake select, asked twice in a row): the window stays.
    if (cm::popup_open(p)) return;
    hide_window(static_cast<int>(p));
}

void Popups::notice(std::wstring text, std::wstring caption, unsigned type) {
    if (app_.quitting) return;
    notices_.push_back({std::move(text), std::move(caption), type});
    if (notices_.size() == 1) show_notice();
}

void Popups::ask(Notice n) {
    if (app_.quitting) {
        if (n.closed) n.closed();
        else if (n.answer) n.answer(false);
        return;
    }
    notices_.push_back(std::move(n));
    if (notices_.size() == 1) show_notice();
}

void Popups::show_notice() {
    if (notices_.empty()) return;
    create(kNotice);
    const Notice& n = notices_.front();
    const auto& ui = *notice_;
    ui->set_caption(text_of(n.caption));
    ui->set_text(text_of(n.text));
    const unsigned icon = n.type & MB_ICONMASK;
    ui->set_tone(icon == MB_ICONWARNING || icon == MB_ICONERROR ? 2 : icon == MB_ICONINFORMATION ? 1 : 0);
    ui->set_yes_text(text_of(n.yes));
    ui->set_no_text(text_of(n.no.empty() && !n.yes.empty() ? std::wstring(L"Cancel") : n.no));
    show_window(kNotice);
}

void Popups::dismiss_notice() {
    if (notices_.empty()) return;
    if (std::function<void()> closed = std::move(notices_.front().closed)) {
        notices_.front().answer = [closed = std::move(closed)](bool) { closed(); };
    }
    answer_notice(false);
}

void Popups::answer_notice(bool yes) {
    if (notices_.empty()) return;
    std::function<void(bool)> answer = std::move(notices_.front().answer);
    notices_.pop_front();
    hide_window(kNotice);
    if (!notices_.empty()) show_notice();
    // After the window is down: what the answer starts (an export) may show another notice.
    if (answer) answer(yes);
}

// ------------------------------------------------------------ the actions --

void Popups::click(P p, int key) {
    // On the loop's next turn: a click may open a picker (Export selected...), and may
    // close the popup this callback belongs to.
    later([this, p, key] {
        if (!cm::popup_open(p)) return;
        cm::popup_click(p, key);
        refresh();
    });
}

void Popups::edited(P p, int key, const slint::SharedString& text) {
    cm::popup_set_text(p, key, wide_of(text));
    refresh();
}

void Popups::chosen(P p, int key, int index) {
    cm::popup_set_choice(p, key, index);
    refresh();
}

void Popups::type(P p, int key, const std::string& text) {
    cm::popup_set_text(p, key, to_wide(text));
    refresh();
    switch (p) {
    case P::TokenDecoder: if (token_) (*token_)->invoke_load(); break;
    case P::Dyes: if (dyes_) (*dyes_)->invoke_load(); break;
    case P::Gallery: if (gallery_) (*gallery_)->invoke_load(); break;
    default: break;
    }
}

// ---------------------------------------------------------------- refresh --

void Popups::refresh_controls(P p) {
    const auto& table = cm::popup_controls(p);
    std::vector<PCtl> rows;
    rows.reserve(table.size());
    for (const cm::PopupControl& c : table) {
        const cm::PopupControlState s = cm::popup_control(p, c.key);
        PCtl x{};
        x.key = c.key;
        x.text = text_of(s.text);
        x.shown = s.exists && s.shown;
        x.enabled = s.exists && s.enabled;
        x.checked = s.checked;
        x.value = s.value;
        x.max = s.max;
        rows.push_back(std::move(x));
    }
    sync(*ctl_[static_cast<size_t>(p)], rows);
}

void Popups::refresh() {
    if (app_.quitting) return;
    for (int w = 0; w < kWindows; ++w) {
        const size_t i = static_cast<size_t>(w);
        if (!shown_[i]) continue;
        if (!hwnd_[i]) dress(w);
        if (w < cm::kPopupCount) {
            const P p = static_cast<P>(w);
            if (!cm::popup_open(p)) continue;  // its dismissal is on its way
            if (const std::wstring caption = cm::popup_caption(p); !caption.empty())
                with(w, [&](auto& ui) { ui->set_caption(text_of(caption)); });
        }
        switch (w) {
        case 0: refresh_token(); break;
        case 1: refresh_bake(); break;
        case 2: refresh_sky(); break;
        case 3: refresh_uv(); break;
        case 4: refresh_dyes(); break;
        case 5: refresh_gallery(); break;
        case 6: refresh_materials(); break;
        default: break;
        }
    }
}

void Popups::refresh_token() { refresh_controls(P::TokenDecoder); }

void Popups::refresh_bake() {
    refresh_controls(P::BakeSelect);
    std::vector<BakeRowData> rows;
    for (const cm::BakeRow& r : cm::bake_rows()) {
        BakeRowData d{};
        d.material = text_of(r.material);
        d.submeshes = text_of(r.submeshes);
        d.textures = text_of(r.textures);
        d.checked = r.checked;
        rows.push_back(std::move(d));
    }
    sync(*bake_rows_, rows);
}

void Popups::refresh_sky() {
    refresh_controls(P::SkyPreview);
    const uint64_t stamp = cm::sky_preview_stamp();
    if (stamp == sky_stamp_) return;
    const cm::PopupImage img = cm::sky_preview_image();
    if (img.width <= 0) return;
    sky_stamp_ = stamp;
    (*sky_)->set_preview(image_of(img.rgba.data(), img.width, img.height, false));
}

void Popups::refresh_uv() {
    refresh_controls(P::UvMap);
    // The classic code draws the plot at the box's own size, in pixels.
    const float scale = (*uv_)->window().scale_factor();
    const int w = static_cast<int>(std::lround((*uv_)->get_plot_width() * scale));
    const int h = static_cast<int>(std::lround((*uv_)->get_plot_height() * scale));
    const uint64_t stamp = cm::uv_map_stamp() + 1;  // never 0: 0 means "draw it again"
    if (w < 8 || h < 8 || (stamp == uv_stamp_ && w == uv_w_ && h == uv_h_)) return;
    const cm::PopupImage img = cm::uv_map_image(w, h);
    if (img.width <= 0) return;
    uv_stamp_ = stamp;
    uv_w_ = w;
    uv_h_ = h;
    (*uv_)->set_plot(image_of(img.rgba.data(), img.width, img.height, false));
}

void Popups::refresh_dyes() {
    refresh_controls(P::Dyes);
    const cm::DyeState s = cm::dye_state();
    std::vector<DyeChannelData> channels;
    for (const cm::DyeChannel& c : s.channels) {
        DyeChannelData d{};
        d.has = c.has;
        d.picked = c.picked;
        d.swatch = c.swatch;
        d.color = rgb(c.rgb);
        channels.push_back(d);
    }
    sync(*dye_channels_, channels);
    std::vector<DyeCellData> cells;
    cells.reserve(s.cells.size());
    for (const cm::DyeCell& c : s.cells) {
        DyeCellData d{};
        d.color = rgb(c.rgb);
        d.current = c.current;
        cells.push_back(d);
    }
    sync(*dye_cells_, cells);
    (*dyes_)->set_columns(s.columns);
    (*dyes_)->set_empty_note(text_of(s.empty_note));
}

} // namespace castlemist::shell
