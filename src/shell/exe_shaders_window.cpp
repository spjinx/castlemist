/// @file
/// @brief The window of Tools > Shaders in the game program (tool_windows.h):
///        ui/exe_shaders.slint over the model of castlemist/ui/shell_exe_shaders.h.

#include "tool_windows.h"

#include "drawn_side.h"
#include "shell_app.h"
#include "shell_material.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "text_view.h"

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_exe_shaders.h"
#include "castlemist/ui/shell_tools.h"

#include <commdlg.h>
#include <dwmapi.h>

#include <chrono>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace ex = castlemist::extract;
namespace render = castlemist::render;
using std::chrono::milliseconds;
using Tool = cm::ExeShaderTool;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

slint::Image to_image(const cm::ImagePixels& im) {
    if (!im.valid()) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(im.width), static_cast<uint32_t>(im.height));
    std::memcpy(buf.begin(), im.rgba->data(), static_cast<size_t>(im.width) * static_cast<size_t>(im.height) * 4);
    return slint::Image(buf);
}

// The list's rows, made when Slint asks for them.
class Rows : public slint::Model<ExeRow> {
public:
    Tool* tool = nullptr;
    std::function<slint::Image(const render::ShaderPicture&)> small;   ///< as large as the list draws them
    size_t row_count() const override { return tool ? tool->row_count() : 0; }
    std::optional<ExeRow> row_data(size_t i) const override {
        if (i >= row_count()) return std::nullopt;
        const Tool::Row t = tool->row(i);
        ExeRow r{};
        r.kind = ss(t.kind);
        r.tone = t.tone;
        r.id = ss(t.id);
        r.use = ss(t.use);
        r.names = ss(t.names);
        r.size = ss(t.size);
        r.times = ss(t.times);
        r.materials = ss(t.materials);
        // Asking for a small picture that is not there puts it at the front: this row is on show.
        if (const int shader = tool->shader_at(i); shader >= 0) {
            r.shader = true;
            if (const render::ShaderPicture* p = tool->pictures().small(static_cast<uint32_t>(shader))) {
                r.small = small(*p);
                r.small_state = p->rgba.empty() ? 2 : 1;
            }
        }
        return r;
    }
    void painted(uint32_t shader) {
        if (const int row = tool ? tool->row_of(shader) : -1; row >= 0) this->notify_row_changed(static_cast<size_t>(row));
    }
    void reset() { this->notify_reset(); }
};

// (dwmapi is not linked: CMakeLists.txt.)
bool on_another_desktop(HWND w) {
    using Get = HRESULT(WINAPI*)(HWND, DWORD, void*, DWORD);
    static const Get get = [] {
        const HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
        return dwm ? reinterpret_cast<Get>(reinterpret_cast<void*>(GetProcAddress(dwm, "DwmGetWindowAttribute"))) : nullptr;
    }();
    DWORD cloaked = 0;
    return get && SUCCEEDED(get(w, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked;
}

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height

struct ExeShadersWin {
    App& app;
    slint::ComponentHandle<ExeShadersWindow> ui = ExeShadersWindow::create();
    std::shared_ptr<TextHub> texts = TextHub::create(ui);
    std::shared_ptr<Rows> rows = std::make_shared<Rows>();
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, search_timer, material_timer, look_timer, size_timer;
    float small_side = 36;   ///< of the pictures in the list, points
    std::chrono::steady_clock::time_point opened = std::chrono::steady_clock::now();
    cm::Palette palette{};
    HWND top = nullptr;
    std::shared_ptr<const ex::ExeShaders> text_of;   ///< whose shader the text viewer shows
    int text_shader = -1;
    std::vector<render::StandInShape> look_shapes;   ///< as the window has them
    std::vector<std::string> look_views;
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit ExeShadersWin(App& a) : app(a) {}
    ~ExeShadersWin() { *alive = false; }

    // Runs @p fn on the tool on the next turn of the event loop, never inside a Slint callback.
    void act(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock() && tool) fn(*tool);
        });
    }

    slint::Image fitted(const render::ShaderPicture& p, float points) const {
        return p.rgba.empty() ? slint::Image() : fitted_image(ui, points, points, p.size, p.size, p.rgba);
    }

    // The list or the grid draws its pictures at another size, or the screen has another scale.
    void size_pictures() {
        small_side = ui->get_small_side();
        if (!tool) return;
        tool->pictures().set_side(drawn_side(ui, small_side));
        rows->reset();
        show_look();
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    static std::shared_ptr<slint::VectorModel<AmatInfoItem>> info(const std::vector<cm::MaterialInfoRow>& from) {
        auto out = std::make_shared<slint::VectorModel<AmatInfoItem>>();
        for (const cm::MaterialInfoRow& r : from) {
            AmatInfoItem i{};
            i.kind = static_cast<int>(r.kind);
            i.a = ss(r.a);
            i.b = ss(r.b);
            i.c = ss(r.c);
            out->push_back(i);
        }
        return out;
    }

    void show_picked() {
        const Tool::Picked& p = tool->picked();
        ui->set_is_picture(p.is_picture);
        ui->set_picked_title(ss(p.title));
        ui->set_picked_facts(ss(p.facts));
        ui->set_picked_use(ss(p.use));
        ui->set_picked_why(ss(p.why));
        ui->set_picked_passes(ss(p.passes));
        ui->set_picked_places(ss(p.places));
        ui->set_picked_materials(ss(p.materials));
        auto files = std::make_shared<slint::VectorModel<slint::SharedString>>();
        for (const cm::ExeMaterial& f : p.files) files->push_back(ss(std::to_string(f.base) + " #" + std::to_string(f.shader)));
        ui->set_picked_files(files);
        ui->set_picture(to_image(p.picture));
        show_code(p.shader);
        ui->set_picked(p.any);
    }

    // How the shader picked looks, and what else can be asked of it.
    void show_look() {
        cm::ExeShaderPictures& pictures = tool->pictures();
        const render::ShaderPicture& p = pictures.picture();
        const int shader = tool->picked().shader;
        ui->set_has_look(shader >= 0);
        if (shader < 0) return ui->set_look({});
        // Until it is there, the small one, larger.
        const render::ShaderPicture* small = pictures.drawing() ? pictures.small(static_cast<uint32_t>(shader)) : nullptr;
        ui->set_look(fitted(small ? *small : p, ui->get_look_side()));
        ui->set_look_wait(ss(small && !small->rgba.empty() ? "" : pictures.drawing() ? "Drawing..." : p.rgba.empty() ? "No picture" : ""));
        ui->set_look_note(ss(p.note));
        ui->set_look_partner(ss(render::shader_picture_partner_line(*tool->shaders(), static_cast<uint32_t>(shader), p)));
        ui->set_look_has_partner(p.partner >= 0);
        const auto shapes = pictures.shapes();
        const int shape = static_cast<int>(p.shape);
        if (shapes != look_shapes) {   // not at every step of a moving one: a click would lose its button
            look_shapes = shapes;
            auto list = std::make_shared<slint::VectorModel<ExeTab>>();
            for (const render::StandInShape s : shapes) {
                ExeTab t{};
                t.id = static_cast<int>(s);
                t.label = ss(render::standin_shape_name(s));
                list->push_back(t);
            }
            ui->set_look_shapes(list);
        }
        ui->set_look_shape(shape);
        if (p.views != look_views) {
            look_views = p.views;
            auto list = std::make_shared<slint::VectorModel<slint::SharedString>>();
            for (const std::string& v : p.views) list->push_back(ss(v));
            ui->set_look_views(list);
        }
        ui->set_look_view(ss(p.view));
    }

    // The tables of the shader viewer and the shell's text viewer, for this one shader.
    void show_code(int shader) {
        const auto all = tool->shaders();
        if (shader == text_shader && all == text_of) return;
        text_shader = shader;
        text_of = all;
        if (shader < 0) {
            ui->set_left(info({}));
            ui->set_right(info({}));
            return texts->clear(0);
        }
        ex::AmatView doc;
        doc.shaders.push_back(all->shaders[static_cast<size_t>(shader)].view);
        ui->set_left(info(cm::material_shader_left(doc, 0)));
        ui->set_right(info(cm::material_shader_right(doc, 0)));
        cm::TextOptions options;
        options.detect = false;
        options.lang = cm::TextLang::Plain;
        texts->set_source(0, [all, shader] { return to_wide(ex::exe_shader_text(all->shaders[static_cast<size_t>(shader)])); }, options);
    }

    void changed(unsigned c) {
        if (c & Tool::Rows) {
            rows->reset();
            auto tabs = std::make_shared<slint::VectorModel<ExeTab>>();
            for (const Tool::Tab& t : tool->tabs()) {
                ExeTab m{};
                m.id = t.id;
                m.label = ss(t.label);
                m.count = ss(cm::format_count(t.count));
                tabs->push_back(m);
            }
            ui->set_tabs(tabs);
            ui->set_tab(tool->tab());
            ui->set_column(static_cast<int>(tool->column()));
            ui->set_ascending(tool->ascending());
            ui->set_failed(tool->failed());
        }
        if (c & (Tool::Rows | Tool::Detail)) {
            ui->set_row_at(tool->picked_row());
            show_picked();
            show_look();
        }
        ui->set_empty_text(ss(tool->empty_text()));
        ui->set_status(ss(tool->status()));
        ui->set_save_all(ss(tool->save_all_label()));
        ui->set_busy(tool->reading() || tool->comparing() || tool->saving());
        ui->set_saving(tool->saving());
        ui->set_progress(tool->progress());
        if (c & Tool::Top) {
            ui->invoke_to_top();
            if (tool->picked_row() >= 0) ui->invoke_reveal(tool->picked_row());
        }
    }

    // A dialog's own message loop runs meanwhile, and the window may close: nullopt then.
    std::optional<std::wstring> ask(const std::function<std::optional<std::wstring>()>& dialog) {
        const std::weak_ptr<bool> here = alive;
        auto answer = dialog();
        if (!here.lock() || !tool) return std::nullopt;
        return answer;
    }

    void choose() {
        const auto path = ask([this]() -> std::optional<std::wstring> {
            wchar_t file[MAX_PATH] = L"";
            OPENFILENAMEW ofn{};
            ofn.lStructSize = sizeof ofn;
            ofn.hwndOwner = top;
            ofn.lpstrFilter = L"The game's program (Gw2-64.exe)\0Gw2-64.exe\0Programs (*.exe)\0*.exe\0All files\0*.*\0";
            ofn.lpstrFile = file;
            ofn.nMaxFile = MAX_PATH;
            ofn.lpstrTitle = L"Choose the game's program, Gw2-64.exe";
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
            if (!GetOpenFileNameW(&ofn)) return std::nullopt;
            return std::wstring(file);
        });
        if (path) tool->choose(*path);
    }

    void save(const wchar_t* title, const wchar_t* filter, const wchar_t* ext, bool text) {
        const std::string name = tool->file_name();
        if (name.empty()) return;
        const auto path = ask([&] { return cm::pick_save_file(top, title, filter, ext, to_wide(name)); });
        if (path && tool->file_name() == name) tool->save_picked(*path, text);
    }

    void copy() {
        if (tool->picked().shader < 0) return;
        const std::string text = texts->copy_text(0, -1, 0);
        tool->say(!text.empty() && copy_text(top, to_wide(text)) ? "Copied the text." : "The text could not be copied.");
    }

    // The shader file in the main window, and its program once the file has been read there.
    void open_material(uint32_t base, int shader) {
        app.open_base(base);
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        material_timer.start(slint::TimerMode::Repeated, milliseconds(100), [this, base, shader, until] {
            const cm::MaterialState* s = app.material && !app.quitting ? app.material->state() : nullptr;
            const bool there = s && s->base == base && !s->loading;
            if (!there && !app.quitting && std::chrono::steady_clock::now() < until) return;
            const int number = shader;   // stopping the timer lets go of this function
            App& a = app;
            material_timer.stop();
            if (there && s->doc) a.material->open_shader(number);
        });
    }

    void wire() {
        rows->small = [this](const render::ShaderPicture& p) { return fitted(p, small_side); };
        ui->set_rows(rows);
        ui->on_small_sized([this] { size_timer.start(slint::TimerMode::SingleShot, milliseconds(80), [this] { size_pictures(); }); });   // once it rests
        ui->global<Theme>().on_rescaled([this] { act([this](Tool&) { size_pictures(); }); });
        texts->set_copy([this](const std::string& utf8) { copy_text(top, to_wide(utf8)); });
        ui->on_tab_picked([this](int tab) { act([tab](Tool& t) { t.pick_tab(tab); }); });
        ui->on_row_picked([this](int row) { act([row](Tool& t) { t.pick(row); }); });
        ui->on_sorted([this](int column) { act([column](Tool& t) { t.sort_by(static_cast<cm::ExeColumn>(column)); }); });
        ui->on_search_edited([this](slint::SharedString text) {
            search_timer.start(slint::TimerMode::SingleShot, milliseconds(120), [this, text] {
                if (tool) tool->search(str(text));
            });
        });
        ui->on_file_picked([this](int i) { act([i](Tool& t) { t.open_material(static_cast<size_t>(i)); }); });
        ui->on_shape_picked([this](int shape) { act([shape](Tool& t) { t.pictures().pick_shape(static_cast<render::StandInShape>(shape)); }); });
        ui->on_view_picked([this](slint::SharedString view) { act([view](Tool& t) { t.pictures().pick_view(str(view)); }); });
        ui->on_partner_picked([this] {
            act([this](Tool& t) {
                t.pick_partner();
                ui->set_typed(ss(t.typed()));
            });
        });
        ui->on_grid_picked([this](bool) { act([this](Tool& t) { t.picked_row() >= 0 ? ui->invoke_reveal(t.picked_row()) : ui->invoke_to_top(); }); });
        ui->on_save_look([this] {
            act([this](Tool&) {
                const std::string name = tool->file_name();
                const auto path = ask([&] { return cm::pick_save_file(top, L"Save the picture", L"PNG picture (*.png)\0*.png\0All files\0*.*\0", L"png", to_wide(name)); });
                if (path && tool->file_name() == name) tool->save_picture(*path);
            });
        });
        ui->on_copy_text([this] { act([this](Tool&) { copy(); }); });
        ui->on_save_code([this] {
            act([this](Tool&) { save(L"Save the shader", L"Compiled shader (*.dxbc)\0*.dxbc\0All files\0*.*\0", L"dxbc", false); });
        });
        ui->on_save_text([this] {
            act([this](Tool&) { save(L"Save the shader's text", L"Text (*.txt)\0*.txt\0All files\0*.*\0", L"txt", true); });
        });
        ui->on_save_picture([this] {
            act([this](Tool&) { save(L"Save the picture", L"PNG picture (*.png)\0*.png\0All files\0*.*\0", L"png", false); });
        });
        ui->on_save_all_clicked([this] {
            act([this](Tool&) {
                const auto folder = ask([this] { return cm::pick_folder(top, L"Save what is listed, each shader with its picture. It goes into a new folder, gw2-exe-shaders, in:"); });
                if (folder) tool->save_all(*folder);
            });
        });
        ui->on_stop_saving([this] { act([](Tool& t) { t.stop_saving(); }); });
        ui->on_choose_file([this] { act([this](Tool&) { choose(); }); });
        ui->on_read_again([this] { act([](Tool& t) { t.start(); }); });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_exe_shaders_window(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_exe_shaders_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void open() {
        wire();
        Tool::Host host = Tool::app_host();
        host.materials = [this]() -> std::optional<std::vector<uint32_t>> {
            if (!app.cat || !app.cat->indexed) return std::nullopt;
            std::vector<uint32_t> out;
            for (uint32_t row = 0; row < app.cat->rows(); ++row)
                if (app.cat->kind_of_row(row) == cm::Kind::Material) out.push_back(app.cat->base_id[row]);
            return out;
        };
        host.open_material = [this](uint32_t base, int shader) { open_material(base, shader); };
        tool = std::make_unique<Tool>(std::move(host));
        rows->tool = tool.get();
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->pictures().on_picture = [this] { show_look(); };
        tool->pictures().on_small = [this](uint32_t shader) {
            rows->painted(shader);
            if (tool->picked().shader == static_cast<int>(shader) && tool->pictures().drawing()) show_look();
        };
        colours();
        changed(~0u);
        ui->show();
        tool->start();
        // The native window exists once the event loop has made it.
        open_timer.start(slint::TimerMode::Repeated, milliseconds(10), [this] {
            const HWND h = reinterpret_cast<HWND>(ui->window().win32_hwnd());
            if (!h) return;
            open_timer.stop();
            top = h;
            make_window_opaque(top);
            castlemist::ui::pace_paints(top);
            if (app.top && app.top != top) SetWindowLongPtrW(top, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(app.top));
            dress_tool_window(top, app.top);
            if (g_place) place_exe_shaders_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        });
        // Pictures are painted, and a moving one moves, only while the window can be seen.
        look_timer.start(slint::TimerMode::Repeated, milliseconds(50), [this] {
            const bool seen = top && IsWindowVisible(top) && !IsIconic(top) && !on_another_desktop(top);
            tool->pictures().set_awake(seen);
            if (seen) tool->pictures().tick(std::chrono::duration<double>(std::chrono::steady_clock::now() - opened).count());
        });
        // View > Theme changes the palette under the open window.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
        });
    }

    void close() {
        *alive = false;
        for (slint::Timer* t : {&open_timer, &theme_timer, &search_timer, &material_timer, &look_timer, &size_timer}) t->stop();
        rows->tool = nullptr;
        tool.reset();
        texts->shutdown();
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<ExeShadersWin> g_win;

} // namespace

void install_exe_shaders_window(App& app) { g_app_shell = &app; }

void open_exe_shaders_window() {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (g_win) {
        if (g_win->top) raise_tool_window(g_win->top);
        return;
    }
    g_win = std::make_unique<ExeShadersWin>(*g_app_shell);
    if (g_place) place_exe_shaders_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
    g_win->open();
}

void close_exe_shaders_window() {
    if (!g_win) return;
    g_win->close();
    g_win.reset();
}

HWND exe_shaders_top() { return g_win ? g_win->top : nullptr; }
cm::ExeShaderTool* exe_shaders_tool() { return g_win ? g_win->tool.get() : nullptr; }
void search_exe_shaders(const std::string& text) {
    if (!g_win || !g_win->tool) return;
    g_win->ui->set_typed(ss(text));
    g_win->tool->search(text);
}
void show_exe_shaders_grid(bool grid) {
    if (g_win) g_win->ui->set_grid(grid);
}
bool exe_shaders_text_ready() { return g_win && g_win->texts->settled(); }

void place_exe_shaders_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_win) return;
    g_win->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_win->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

} // namespace castlemist::shell
