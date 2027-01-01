/// @file
/// @brief The shell's own dialogs over their classic models (shell_dialogs.h).

#include "shell_dialogs.h"
#include "shown_text.h"

#include "castlemist/ui/frame_pacer.h"

#include "shell_app.h"
#include "shell_win32.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string_view>

namespace castlemist::shell {
namespace {

using std::chrono::milliseconds;
using D = cm::Dialog;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

/// A control's text as Slint shows it: UTF-8, with an edit control's CR LF as LF.
slint::SharedString text_of(const std::wstring& w) {
    std::string s = to_utf8(w);
    s.erase(std::remove(s.begin(), s.end(), '\r'), s.end());
    return ss(s);
}

slint::Color rgb(uint32_t c) {
    return slint::Color::from_rgb_uint8(static_cast<uint8_t>(c >> 16), static_cast<uint8_t>(c >> 8), static_cast<uint8_t>(c));
}

/// The element of control @p id: what the classic control says now.
DlgControl ctl(D d, int id) {
    const cm::DialogControlState s = cm::dialog_control(d, id);
    DlgControl c{};
    c.id = id;
    c.text = text_of(s.text);
    c.shown = s.exists && s.shown;
    c.enabled = s.exists && s.enabled;
    c.checked = s.checked;
    c.tone = s.tone;
    c.progress = s.max > 0 ? std::clamp(static_cast<float>(s.value) / static_cast<float>(s.max), 0.0f, 1.0f) : 0.0f;
    return c;
}

/// Each window has its own Theme global: the shell's palette, as App::apply_palette sets it.
template <typename Handle>
void apply_theme(const Handle& h) {
    const cm::Palette p = cm::palette();
    const auto& t = h->template global<Theme>();
    t.set_dark(p.dark);
    t.set_bg(rgb(p.bg));
    t.set_panel(rgb(p.panel));
    t.set_raised(rgb(p.card));
    t.set_hairline(rgb(p.border));
    t.set_text(rgb(p.text));
    t.set_muted(rgb(p.subtle));
    t.set_accent(rgb(p.accent));
    t.set_icons(ss(icon_font_family()));
}

/// Changes only the rows that differ, so an element under the pointer keeps its state.
template <typename T>
void sync(slint::VectorModel<T>& model, const std::vector<T>& rows) {
    while (model.row_count() > rows.size()) model.erase(model.row_count() - 1);
    for (size_t i = 0; i < rows.size(); ++i) {
        if (i >= model.row_count()) model.push_back(rows[i]);
        else if (!(*model.row_data(i) == rows[i])) model.set_row_data(i, rows[i]);
    }
}

/// The windows' sizes in logical pixels (preferred-width and -height in ui/dialogs.slint),
/// to place each over the shell's window before it shows.
constexpr SIZE kPreferred[Dialogs::kWindows] = {{900, 660}, {1120, 560}, {600, 540}};

DlgPrompt prompt_of(const std::wstring& text, unsigned type) {
    DlgPrompt p{};
    p.open = true;
    p.text = text_of(text);
    switch (type & MB_ICONMASK) {
    case MB_ICONINFORMATION: p.icon = 1; break;
    case MB_ICONWARNING:
    case MB_ICONERROR: p.icon = 2; break;
    case MB_ICONQUESTION: p.icon = 3; break;
    default: p.icon = 0; break;
    }
    std::vector<DlgPromptButton> buttons;
    const auto add = [&](const char* label, int id) {
        DlgPromptButton b{};
        b.text = slint::SharedString(label);
        b.id = id;
        buttons.push_back(b);
    };
    switch (type & MB_TYPEMASK) {
    case MB_OKCANCEL:
        add("OK", IDOK);
        add("Cancel", IDCANCEL);
        p.cancel_id = IDCANCEL;
        break;
    case MB_YESNO:
        add("Yes", IDYES);
        add("No", IDNO);
        p.cancel_id = IDNO;  // a Yes/No message box cannot be dismissed; Escape here is the cautious answer
        break;
    case MB_YESNOCANCEL:
        add("Yes", IDYES);
        add("No", IDNO);
        add("Cancel", IDCANCEL);
        p.cancel_id = IDCANCEL;
        break;
    default:
        add("OK", IDOK);
        p.cancel_id = IDOK;
        break;
    }
    const size_t def = (type & MB_DEFMASK) == MB_DEFBUTTON2 ? 1 : (type & MB_DEFMASK) == MB_DEFBUTTON3 ? 2 : 0;
    buttons[std::min(def, buttons.size() - 1)].primary = true;
    p.default_id = buttons[std::min(def, buttons.size() - 1)].id;
    p.buttons = std::make_shared<slint::VectorModel<DlgPromptButton>>(std::move(buttons));
    return p;
}

} // namespace

Dialogs::Dialogs(App& app) : app_(app) {
    cm::DialogHost host;
    // Called from classic code (a window procedure, a posted call): act from Slint's loop.
    const auto queue = [this](std::function<void()> fn) {
        slint::invoke_from_event_loop([alive = std::weak_ptr<bool>(alive_), fn = std::move(fn)] {
            if (!alive.expired()) fn();
        });
    };
    host.present = [this, queue](D d) { queue([this, d] { present(d); }); };
    host.dismissed = [this, queue](D d) { queue([this, d] { dismissed(d); }); };
    host.ask = [this, queue](D d, const std::wstring& text, unsigned type, std::function<void(int)> answer) {
        queue([this, d, text, type, answer = std::move(answer)]() mutable { ask(d, text, type, std::move(answer)); });
    };
    host.search = [this, queue](const std::wstring& text) { queue([this, text] { search(text); }); };
    cm::set_dialog_host(std::move(host));
}

Dialogs::~Dialogs() {
    alive_.reset();
    timer_.stop();
    copied_timer_.stop();
    cm::set_dialog_host({});
    for (int w = 0; w < kWindows; ++w) {
        cm::set_dialog_window(static_cast<D>(w), nullptr);
        if (shown_[static_cast<size_t>(w)]) hide_window(w);
    }
}

HWND Dialogs::window(D d) const {
    const size_t w = static_cast<size_t>(window_of(d));
    return shown_[w] ? hwnd_[w] : nullptr;
}

std::wstring Dialogs::prompt_text(D d) const {
    const auto& p = prompts_[static_cast<size_t>(window_of(d))];
    return p.empty() ? std::wstring() : p.back().text;
}

void Dialogs::set_link(const std::string& link) {
    if (!chat_) return;
    (*chat_)->set_link(ss(link));
    cm::dialog_set_text(D::ChatLink, cm::chat_ctl::kInput, to_wide(link));
}

// ------------------------------------------------------------ the windows --

void Dialogs::show_window(int window) {
    const size_t w = static_cast<size_t>(window);
    if (window == 0 && !setup_) {
        setup_ = SetupDialog::create();
        const auto& ui = *setup_;
        apply_theme(ui);
        ui->set_steps(steps_);
        ui->set_loc_rows(locations_);
        ui->on_clicked([this](int id) { click(D::Setup, id); });
        ui->on_location_clicked([this](int id) { click(D::Locations, id); });
        ui->on_answer([this](int button) { answer(D::Setup, button); });
        ui->window().on_close_requested([this] { return close_requested(0); });
    } else if (window == 1 && !data_) {
        data_ = DataStatusDialog::create();
        const auto& ui = *data_;
        apply_theme(ui);
        ui->set_rows(rows_);
        ui->set_columns(columns_);
        ui->on_clicked([this](int id) { click(D::DataStatus, id); });
        ui->on_select([this](int row) {
            cm::dialog_list_select(D::DataStatus, cm::data_ctl::kList, row);
            refresh_data();
        });
        ui->on_activate([this](int row) {
            if (prompt_open(D::DataStatus)) return;
            cm::dialog_list_activate(D::DataStatus, cm::data_ctl::kList, row);
            slint::invoke_from_event_loop([this, alive = std::weak_ptr<bool>(alive_)] {
                if (!alive.expired()) refresh();
            });
        });
        ui->on_copy([this](slint::SharedString text) {
            copy_text(hwnd_[1], to_wide(std::string(text.data(), text.size())));
        });
        ui->on_answer([this](int button) { answer(D::DataStatus, button); });
        ui->window().on_close_requested([this] { return close_requested(1); });
    } else if (window == 2 && !chat_) {
        chat_ = ChatLinkDialog::create();
        const auto& ui = *chat_;
        apply_theme(ui);
        ui->on_clicked([this](int id) { click(D::ChatLink, id); });
        ui->on_link_edited([](slint::SharedString text) {
            cm::dialog_set_text(D::ChatLink, cm::chat_ctl::kInput, to_wide(std::string(text.data(), text.size())));
        });
        ui->on_copy([this](slint::SharedString text) {
            if (!copy_text(hwnd_[2], to_wide(std::string(text.data(), text.size())))) return;
            (*chat_)->set_copied(true);
            copied_timer_.start(slint::TimerMode::SingleShot, milliseconds(1400), [this] {
                if (chat_) (*chat_)->set_copied(false);
            });
        });
        ui->on_answer([this](int button) { answer(D::ChatLink, button); });
        ui->window().on_close_requested([this] { return close_requested(2); });
    }

    if (shown_[w]) {
        // Already on show: bring it forward, as the classic window does.
        if (hwnd_[w]) {
            if (IsIconic(hwnd_[w])) ShowWindow(hwnd_[w], SW_RESTORE);
            // Over the shell's other windows even when Windows refuses the foreground.
            BringWindowToTop(hwnd_[w]);
            SetForegroundWindow(hwnd_[w]);
        }
        return;
    }

    // Over the shell's window, inside the screen it is on.
    slint::Window& win = window == 0 ? (*setup_)->window() : window == 1 ? (*data_)->window() : (*chat_)->window();
    const float scale = app_.ui->window().scale_factor();
    RECT area{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    RECT over = area;
    if (app_.top) {
        GetWindowRect(app_.top, &over);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(MonitorFromWindow(app_.top, MONITOR_DEFAULTTONEAREST), &mi)) area = mi.rcWork;
    }
    const int caption = GetSystemMetrics(SM_CYCAPTION) + GetSystemMetrics(SM_CYSIZEFRAME) * 2 + 8;
    const int width = std::min(static_cast<int>(std::lround(static_cast<float>(kPreferred[w].cx) * scale)),
                               static_cast<int>(area.right - area.left) - 32);
    const int height = std::min(static_cast<int>(std::lround(static_cast<float>(kPreferred[w].cy) * scale)),
                                static_cast<int>(area.bottom - area.top) - caption - 16);
    const int x = std::clamp(static_cast<int>(over.left + (over.right - over.left - width) / 2), static_cast<int>(area.left) + 8,
                             std::max(static_cast<int>(area.left) + 8, static_cast<int>(area.right) - width - 16));
    const int y = std::clamp(static_cast<int>(over.top + (over.bottom - over.top - height) / 2 - caption / 2),
                             static_cast<int>(area.top) + 8,
                             std::max(static_cast<int>(area.top) + 8, static_cast<int>(area.bottom) - height - caption - 8));
    win.set_size(slint::PhysicalSize({static_cast<uint32_t>(std::max(200, width)), static_cast<uint32_t>(std::max(200, height))}));
    win.set_position(slint::PhysicalPosition({x, y}));

    if (window == 2) {
        // A fresh decoder starts empty, as the classic one does, with the caret in the link box.
        (*chat_)->set_link(slint::SharedString());
        (*chat_)->set_copied(false);
    }
    shown_[w] = true;
    hwnd_[w] = nullptr;
    ++presented;
    refresh();
    if (window == 0) (*setup_)->show();
    else if (window == 1) (*data_)->show();
    else (*chat_)->show();
    if (window == 2) (*chat_)->invoke_focus_link();
    dress(window);
    if (!timer_.running()) timer_.start(slint::TimerMode::Repeated, milliseconds(100), [this] { refresh(); });
}

void Dialogs::dress(int window) {
    const size_t w = static_cast<size_t>(window);
    if (!shown_[w]) return;
    slint::Window& win = window == 0 ? (*setup_)->window() : window == 1 ? (*data_)->window() : (*chat_)->window();
    const HWND h = reinterpret_cast<HWND>(win.win32_hwnd());
    if (!h || h == hwnd_[w]) return;
    hwnd_[w] = h;
    // Owned by the shell's window: over it, minimised with it, no taskbar button of its own.
    if (app_.top) SetWindowLongPtrW(h, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(app_.top));
    SetWindowLongPtrW(h, GWL_STYLE, GetWindowLongPtrW(h, GWL_STYLE) & ~static_cast<LONG_PTR>(WS_MINIMIZEBOX));
    SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    set_window_icon(h);
    cm::apply_titlebar(h);
    make_window_opaque(h);
    castlemist::ui::pace_paints(h);
    // What the dialog opens (a file picker, the API keys window) belongs to this window.
    cm::set_dialog_window(static_cast<D>(window), h);
    SetForegroundWindow(h);
}

void Dialogs::hide_window(int window) {
    const size_t w = static_cast<size_t>(window);
    if (!shown_[w]) return;
    shown_[w] = false;
    hwnd_[w] = nullptr;
    prompts_[w].clear();  // their answers are for a dialog that is gone
    cm::set_dialog_window(static_cast<D>(window), nullptr);
    if (window == 0 && setup_) {
        (*setup_)->set_prompt(DlgPrompt{});
        (*setup_)->set_locations_open(false);
        (*setup_)->hide();
    } else if (window == 1 && data_) {
        (*data_)->set_prompt(DlgPrompt{});
        (*data_)->hide();
    } else if (window == 2 && chat_) {
        (*chat_)->set_prompt(DlgPrompt{});
        (*chat_)->hide();
    }
    if (!shown_[0] && !shown_[1] && !shown_[2]) timer_.stop();
}

// --------------------------------------------- what the classic code asks --

void Dialogs::present(D d) {
    if (app_.quitting) return;
    if (d == D::Locations) {
        // A page of the setup window, which is where its button is.
        if (!shown_[0] && cm::dialog_open(D::Setup)) show_window(0);
        refresh();
        return;
    }
    // The model may have closed again before this ran.
    if (!cm::dialog_open(d)) return;
    show_window(window_of(d));
}

void Dialogs::dismissed(D d) {
    if (d == D::Locations) {
        refresh();
        return;
    }
    if (cm::dialog_open(d)) return;  // closed and opened again before this ran
    // The setup window takes its Locations editor with it.
    if (d == D::Setup && cm::dialog_open(D::Locations)) cm::locations_cancel();
    hide_window(window_of(d));
}

void Dialogs::ask(D d, std::wstring text, unsigned type, std::function<void(int)> answer) {
    const int window = window_of(d);
    const size_t w = static_cast<size_t>(window);
    if (!shown_[w]) {
        // Nowhere to ask (the dialog closed meanwhile): the cautious answer.
        const unsigned buttons = type & MB_TYPEMASK;
        cm::answer_dialog(std::move(answer), buttons == MB_YESNO ? IDNO : buttons == MB_OK ? IDOK : IDCANCEL);
        return;
    }
    prompts_[w].push_back({std::move(text), type, std::move(answer)});
    show_prompt(window);
    if (hwnd_[w]) SetForegroundWindow(hwnd_[w]);
}

void Dialogs::show_prompt(int window) {
    const auto& stack = prompts_[static_cast<size_t>(window)];
    const DlgPrompt p = stack.empty() ? DlgPrompt{} : prompt_of(stack.back().text, stack.back().type);
    if (window == 0 && setup_) (*setup_)->set_prompt(p);
    else if (window == 1 && data_) (*data_)->set_prompt(p);
    else if (window == 2 && chat_) (*chat_)->set_prompt(p);
}

void Dialogs::answer(D d, int button) {
    const int window = window_of(d);
    auto& stack = prompts_[static_cast<size_t>(window)];
    if (stack.empty()) return;
    Prompt p = std::move(stack.back());
    stack.pop_back();
    show_prompt(window);
    // Posted: what the answer starts (a file picker, a step) runs outside this callback.
    cm::answer_dialog(std::move(p.answer), button);
    slint::invoke_from_event_loop([this, alive = std::weak_ptr<bool>(alive_)] {
        if (!alive.expired()) refresh();
    });
}

void Dialogs::search(const std::wstring& text) {
    if (app_.quitting || !app_.top) return;
    // The whole catalogue, as the classic search has the whole list.
    if (app_.cat && app_.node != 0) app_.select_node(0);
    const std::string q = to_utf8(text);
    app_.ui->set_search_text(ss(q));
    app_.query = q;
    app_.request_list();
    SetForegroundWindow(app_.top);
    app_.focus_shell();
}

void Dialogs::click(D d, int id) {
    if (prompt_open(d)) return;  // as nothing under a message box can be clicked
    if (d == D::ChatLink && chat_) {
        // The link box is this window's own: the classic one gets what it holds.
        const slint::SharedString link = (*chat_)->get_link();
        cm::dialog_set_text(D::ChatLink, cm::chat_ctl::kInput, to_wide(std::string(link.data(), link.size())));
    }
    cm::dialog_click(d, id);
    // The click is posted; this runs after it.
    slint::invoke_from_event_loop([this, alive = std::weak_ptr<bool>(alive_)] {
        if (!alive.expired()) refresh();
    });
}

slint::CloseRequestResponse Dialogs::close_requested(int window) {
    const D d = static_cast<D>(window);
    if (prompt_open(d)) {
        // A question is open: closing answers it the cautious way and nothing else.
        const unsigned buttons = prompts_[static_cast<size_t>(window)].back().type & MB_TYPEMASK;
        answer(d, buttons == MB_YESNO ? IDNO : buttons == MB_OK ? IDOK : IDCANCEL);
    } else if (window == 0 && cm::dialog_open(D::Locations)) {
        cm::locations_cancel();  // the editor's own close button
    } else {
        cm::dialog_close(d);  // the classic window decides; dismissed() hides this one
    }
    return slint::CloseRequestResponse::KeepWindowShown;
}

void Dialogs::apply_palette() {
    if (setup_) apply_theme(*setup_);
    if (data_) apply_theme(*data_);
    if (chat_) apply_theme(*chat_);
    for (int w = 0; w < kWindows; ++w)
        if (shown_[static_cast<size_t>(w)] && hwnd_[static_cast<size_t>(w)]) cm::apply_titlebar(hwnd_[static_cast<size_t>(w)]);
}

// ---------------------------------------------------------------- refresh --

void Dialogs::refresh() {
    if (app_.quitting) return;
    for (int w = 0; w < kWindows; ++w)
        if (shown_[static_cast<size_t>(w)]) dress(w);  // a window gets its HWND from the loop
    if (shown_[0]) refresh_setup();
    if (shown_[1]) refresh_data();
    if (shown_[2]) refresh_chat();
}

void Dialogs::refresh_setup() {
    if (!setup_) return;
    const auto& ui = *setup_;
    namespace id = cm::setup_ctl;
    ui->set_intro(ctl(D::Setup, id::kIntro));
    std::vector<DlgStep> steps;
    for (int i = 0; i < id::kStepCount; ++i) {
        DlgStep s{};
        s.title = ctl(D::Setup, id::kTitleFirst + i);
        s.state = ctl(D::Setup, id::kStateFirst + i);
        s.detail = ctl(D::Setup, id::kDetailFirst + i);
        s.run = ctl(D::Setup, id::kRunFirst + i);
        s.progress = ctl(D::Setup, id::kProgressFirst + i);  // steps 2 and 3 have one
        const int extra = i == 0 ? id::kBrowse : i == 1 ? id::kLoadJson : i == 3 ? id::kBink : 0;
        if (extra) s.extra = ctl(D::Setup, extra);
        if (i == 3) s.footnote = ctl(D::Setup, id::kBinkNote);
        steps.push_back(s);
    }
    sync(*steps_, steps);
    ui->set_note(ctl(D::Setup, id::kNote));
    ui->set_no_startup(ctl(D::Setup, id::kNoStartup));
    ui->set_locations(ctl(D::Setup, id::kLocations));
    ui->set_all(ctl(D::Setup, id::kAll));
    ui->set_status(ctl(D::Setup, id::kStatus));
    ui->set_close_btn(ctl(D::Setup, id::kClose));

    namespace loc = cm::locations_ctl;
    const bool editing = cm::dialog_open(D::Locations);
    std::vector<DlgLocation> rows;
    if (editing) {
        const std::vector<cm::LocationRow> paths = cm::locations_rows();
        for (int i = 0; i < loc::kRowCount; ++i) {
            DlgLocation r{};
            r.label = ctl(D::Locations, loc::kLabelFirst + i);
            r.path = ctl(D::Locations, loc::kFieldFirst + i);
            r.browse = ctl(D::Locations, loc::kBrowseFirst + i);
            r.reset = ctl(D::Locations, loc::kResetFirst + i);
            r.automatic = static_cast<size_t>(i) >= paths.size() || paths[static_cast<size_t>(i)].path.empty();
            rows.push_back(r);
        }
        ui->set_loc_intro(ctl(D::Locations, loc::kIntro));
        ui->set_loc_save(ctl(D::Locations, loc::kSave));
        ui->set_loc_cancel(ctl(D::Locations, loc::kCancel));
    }
    sync(*locations_, rows);
    ui->set_locations_open(editing);
}

void Dialogs::refresh_data() {
    if (!data_) return;
    const auto& ui = *data_;
    namespace id = cm::data_ctl;
    ui->set_intro(ctl(D::DataStatus, id::kIntro));
    ui->set_note(ctl(D::DataStatus, id::kNote));
    ui->set_fix(ctl(D::DataStatus, id::kFix));
    ui->set_keys(ctl(D::DataStatus, id::kKeys));
    ui->set_refresh(ctl(D::DataStatus, id::kRefresh));
    ui->set_setup(ctl(D::DataStatus, id::kSetup));
    ui->set_close_btn(ctl(D::DataStatus, id::kClose));

    const cm::DialogList list = cm::dialog_list(D::DataStatus, id::kList);
    if (columns_->row_count() != list.columns.size()) {
        std::vector<slint::SharedString> titles;
        for (const std::wstring& c : list.columns) titles.push_back(text_of(c));
        columns_->set_vector(std::move(titles));
    }
    while (rows_->row_count() > list.rows.size()) rows_->erase(rows_->row_count() - 1);
    row_cells_.resize(list.rows.size());
    row_tones_.resize(list.rows.size(), -1);
    for (size_t i = 0; i < list.rows.size(); ++i) {
        const cm::DialogListRow& r = list.rows[i];
        const bool fresh = i >= rows_->row_count();
        if (!fresh && row_cells_[i] == r.cells && row_tones_[i] == r.tone) continue;
        row_cells_[i] = r.cells;
        row_tones_[i] = r.tone;
        DlgRow row{};
        std::vector<slint::SharedString> cells;
        for (const std::wstring& c : r.cells) cells.push_back(text_of(c));
        row.cells = std::make_shared<slint::VectorModel<slint::SharedString>>(std::move(cells));
        row.tone = r.tone;
        if (fresh) rows_->push_back(row);
        else rows_->set_row_data(i, row);
    }
    ui->set_selected(list.selected);
}

void Dialogs::refresh_chat() {
    if (!chat_) return;
    const auto& ui = *chat_;
    namespace id = cm::chat_ctl;
    ui->set_label(ctl(D::ChatLink, id::kLabel));
    ui->set_decode(ctl(D::ChatLink, id::kDecode));
    ui->set_output(ctl(D::ChatLink, id::kOutput));
    ui->set_resolve(ctl(D::ChatLink, id::kResolve));
    ui->set_rebuild(ctl(D::ChatLink, id::kRebuild));
    ui->set_status(ctl(D::ChatLink, id::kStatus));
    ui->set_open_model(ctl(D::ChatLink, id::kOpenModel));
    ui->set_open_texture(ctl(D::ChatLink, id::kOpenIcon));
    ui->set_search_base(ctl(D::ChatLink, id::kSearchBase));
    ui->set_search_file(ctl(D::ChatLink, id::kSearchFile));
    ui->set_close_btn(ctl(D::ChatLink, id::kClose));
}

} // namespace castlemist::shell
