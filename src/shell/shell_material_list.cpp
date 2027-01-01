/// @file
/// @brief The materials on models in the main window (shell_material_list.h).

#include "shell_material_list.h"

#include "drawn_side.h"

#include "shell_app.h"
#include "shown_text.h"
#include "windows_panel.h"

#include "castlemist/format/struct_template.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string_view>

namespace castlemist::shell {
namespace {

using std::chrono::milliseconds;
using List = cm::MaterialList;
using cm::NodeSpecial;

constexpr float kListRow = 48.0f;   // materials_browser.slint, row-h
constexpr size_t kPagesKept = 50;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

slint::Image image_of(const cm::ImagePixels& p) {
    if (!p.valid()) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(p.width), static_cast<uint32_t>(p.height));
    std::memcpy(buf.begin(), p.rgba->data(), static_cast<size_t>(p.width) * static_cast<size_t>(p.height) * 4);
    return slint::Image(buf);
}

/// The models of a page; its names come as its rows are shown.
class ModelNames final : public slint::Model<slint::SharedString> {
public:
    explicit ModelNames(const List& list) : list_(list) {}
    size_t row_count() const override { return list_.page().models.size(); }
    std::optional<slint::SharedString> row_data(size_t i) const override {
        if (i >= row_count()) return std::nullopt;
        const auto& m = list_.page().models[i];
        return ss(list_.model_label(m.base_id, m.file_id));
    }
private:
    const List& list_;
};

} // namespace

// Made when Slint asks for them: a list has tens of thousands.
class MaterialBrowser::Rows final : public slint::Model<MaterialRowItem> {
public:
    explicit Rows(List& list) : list_(list) {}
    size_t row_count() const override { return list_.count(); }
    std::optional<MaterialRowItem> row_data(size_t i) const override {
        if (i >= row_count()) return std::nullopt;
        const List::Row r = list_.row(i);
        MaterialRowItem it{};
        it.name = ss(r.name);
        it.guess = r.guess;
        it.more = ss(r.more);
        it.shader = ss(r.shader);
        it.textures = ss(r.textures);
        it.settings = ss(r.settings);
        it.models = ss(r.models);
        it.picture = image_of(r.picture);
        return it;
    }
    void reset() { this->notify_reset(); }
    void changed(size_t i) {
        if (i < row_count()) this->notify_row_changed(i);
    }
private:
    List& list_;
};

MaterialBrowser::MaterialBrowser(App& app) : app_(app), list_(List::app_host()) {
    rows_ = std::make_shared<Rows>(list_);
    cm::MaterialSession::Env env;
    env.post = [alive = std::weak_ptr<bool>(alive_)](std::function<void()> f) {
        slint::invoke_from_event_loop([alive, f = std::move(f)] {
            if (!alive.expired()) f();
        });
    };
    env.tpl = [] { return castlemist::tpl::get_or_auto_load(); };
    env.changed = [this] { show_picture(); };
    env.backdrop = [this]() -> std::array<float, 3> {
        const slint::Color c = app_.ui->global<Theme>().get_raised();
        return {c.red() / 255.0f, c.green() / 255.0f, c.blue() / 255.0f};
    };
    env.of_material = true;
    session_ = std::make_unique<cm::MaterialSession>(std::move(env));
    list_.on_change = [this](unsigned c) { changed(c); };
    list_.on_row = [this](size_t row) { rows_->changed(row); };
    wire();
}

MaterialBrowser::~MaterialBrowser() { shutdown(); }

void MaterialBrowser::shutdown() {
    alive_.reset();
    rest_.stop();
    list_.on_change = nullptr;
    list_.on_row = nullptr;
    session_.reset();   // joins the worker
}

void MaterialBrowser::wire() {
    const auto& v = app_.ui->global<MaterialsView>();
    v.set_rows(rows_);
    list_.set_picture_sides(drawn_side(app_.ui, v.get_row_side()), drawn_side(app_.ui, v.get_page_side()));
    // On the next turn of the loop: none of it runs inside the click's own callback.
    const auto later = [this](auto fn) {
        slint::invoke_from_event_loop([alive = std::weak_ptr<bool>(alive_), fn] {
            if (!alive.expired()) fn();
        });
    };
    v.on_sort_by([this](int column) {
        if (column >= static_cast<int>(cm::MaterialColumn::Shader) && column <= static_cast<int>(cm::MaterialColumn::Models))
            list_.sort_by(static_cast<cm::MaterialColumn>(column));
    });
    v.on_activated([this](int row, bool now) {
        rest_.stop();
        // The material, not the row: rows may move before the keys rest.
        const uint64_t look = row < 0 ? 0 : list_.look_at(static_cast<size_t>(row));
        if (now) return list_.open(look);
        rest_.start(slint::TimerMode::SingleShot, milliseconds(120), [this, look] { list_.open(look); });
    });
    v.on_every_shader([this] { list_.only_shader(0); });
    v.on_notice_clicked([this, later] {
        later([this] { app_.run_command(special_ == NodeSpecial::GameShaders ? "tools.exe-shaders" : "file.update-index"); });
    });
    v.on_close_page([this, later] { later([this] { close_page(); }); });
    v.on_open_shader([this, later] { later([this] { go(list_.page().shader_base); }); });
    v.on_same_shader([this, later] { later([this] { show_shader(list_.page().shader_base); }); });
    v.on_open_texture([this, later](int file) {
        later([this, file] { go(file > 0 ? cm::base_of_file_id(static_cast<uint32_t>(file)) : 0); });
    });
    v.on_open_model([this, later](int row) {
        later([this, row] {
            const auto& models = list_.page().models;
            if (row >= 0 && static_cast<size_t>(row) < models.size()) go(models[static_cast<size_t>(row)].base_id);
        });
    });
    v.on_preview_model([this](int row) {
        if (session_) session_->preview(row);
    });
    v.on_pick_shape([this](int shape) {
        if (shape >= 0 && shape <= static_cast<int>(cm::MaterialShape::Flat)) set_shape(static_cast<cm::MaterialShape>(shape));
    });
}

// ---------------------------------------------------------------- the list --

void MaterialBrowser::branch(NodeSpecial special) {
    special_ = special;
    if (listing()) list_.show();
    show_list();
}

void MaterialBrowser::search(const std::string& text) { list_.search(text); }

void MaterialBrowser::changed(unsigned c) {
    if (!alive_ || app_.quitting) return;
    if (c & List::List) {
        rows_->reset();
        const auto& v = app_.ui->global<MaterialsView>();
        v.set_list_scroll_y(0);
        v.set_current(list_.row_of_look(list_.page().look));
    }
    if (c & (List::List | List::Status)) show_list();
    if (c & List::Names) {
        const auto& v = app_.ui->global<MaterialsView>();
        const auto first = static_cast<size_t>(std::max(0.0f, -v.get_list_scroll_y() / kListRow));
        const auto shown = static_cast<size_t>(app_.ui->get_list_visible_height() / kListRow) + 2;
        for (size_t i = 0; listing() && i < shown; ++i) rows_->changed(first + i);
    }
    if (c & (List::Page | List::PagePictures | List::Names)) show_page();
}

void MaterialBrowser::show_list() {
    const auto& v = app_.ui->global<MaterialsView>();
    v.set_list_mode(special_ == NodeSpecial::None ? 0 : listing() ? 1 : 2);
    if (special_ == NodeSpecial::GameShaders) {
        v.set_notice_title("Shaders in the game program");
        v.set_notice_text("Some of the game's shaders are not files. They are inside its program, Gw2-64.exe, and have a window of their own.");
        v.set_notice_button("Open the window");
        return;
    }
    const cm::MaterialsNotice& n = list_.notice();
    v.set_notice_title(ss(n.title));
    const bool updating = n.update && app_.index_build.running;
    v.set_notice_text(updating ? slint::SharedString("The index is being updated. The list comes when it is done.") : ss(n.text));
    v.set_notice_button(n.update && !updating ? "Update the index" : "");
    v.set_sort_column(static_cast<int>(list_.query().column));
    v.set_sort_ascending(list_.query().ascending);
    v.set_status(ss(list_.status()));
    v.set_shader_filter(ss(list_.shader_filter()));
    v.set_empty_text(ss(list_.empty_text()));
    app_.update_counts();
}

void MaterialBrowser::show_shader(uint32_t shader_base) {
    if (!shader_base || !app_.cat) return;
    const int node = cm::node_by_path(*app_.cat, "Materials");
    if (node < 0) return;
    list_.only_shader(shader_base);
    app_.select_node(node);
}

void MaterialBrowser::open_row(int row) {
    if (row >= 0) list_.open(list_.look_at(static_cast<size_t>(row)));
}

// ---------------------------------------------------------------- the page --

void MaterialBrowser::open_slot(uint32_t model_base, uint32_t slot) { list_.open_slot(model_base, slot); }

void MaterialBrowser::close_page() {
    return_to_ = 0;
    list_.close_page();
}

void MaterialBrowser::go(uint32_t base) {
    if (base) app_.open_base(base);
}

void MaterialBrowser::leave(uint32_t base, bool covered) {
    if (!page_on_ || !base || !list_.page().look) return;
    if (left_.size() >= kPagesKept) left_.erase(left_.begin());
    left_.push_back({base, list_.page().look, covered});
}

void MaterialBrowser::show_covered() {
    leave(app_.selected_base, true);
    close_page();
    app_.update_history_buttons();
}

void MaterialBrowser::entry_opened(uint32_t base) {
    leave(base, false);
    if (const uint64_t look = std::exchange(return_to_, 0)) return list_.open(look);
    list_.close_page();
}

bool MaterialBrowser::can_back() const {
    return page_on_ || (!left_.empty() && app_.selected_base && left_.back().base == app_.selected_base);
}

bool MaterialBrowser::back() {
    if (page_on_) return close_page(), true;
    if (!can_back()) return false;
    const auto [base, look, covered] = left_.back();
    left_.pop_back();
    // Over the entry it was opened from, when there is one.
    if (const uint32_t before = covered ? 0 : app_.history.step(-1)) {
        return_to_ = look;
        app_.open_base(before);
    } else {
        list_.open(look);
    }
    return true;
}

void MaterialBrowser::show_page() {
    const List::PageData& p = list_.page();
    const bool on = p.loading || p.look || !p.error.empty();
    if (p.loading && app_.windows) app_.windows->leave_page();
    const auto& v = app_.ui->global<MaterialsView>();
    if (on != page_on_) {
        page_on_ = on;
        v.set_page_on(on);
        app_.update_history_buttons();
    }
    if (!on || p.loading || p.look != pictured_) {
        pictured_ = 0;
        session_->close();
    }
    v.set_page_loading(p.loading);
    v.set_page_error(ss(p.error));
    v.set_page_title(ss(p.title));
    v.set_page_guess(p.guess);
    v.set_page_line(ss(p.line));
    v.set_shader_name(ss(p.shader_file ? "Shader " + std::to_string(p.shader_file) : "No shader"));
    v.set_shader_line(ss(p.shader_line));
    std::vector<MaterialTextureItem> textures;
    for (size_t i = 0; i < p.textures.size(); ++i) {
        const cm::MaterialTextureLine& l = p.textures[i];
        MaterialTextureItem t{};
        t.slot = ss(l.slot);
        t.tip = ss(l.tip);
        t.file = static_cast<int>(l.file_id);
        t.note = ss(l.note);
        if (i < p.pictures.size()) t.picture = image_of(p.pictures[i]);
        textures.push_back(std::move(t));
    }
    v.set_textures(std::make_shared<slint::VectorModel<MaterialTextureItem>>(std::move(textures)));
    std::vector<MaterialSettingItem> settings;
    for (const cm::MaterialSettingLine& l : p.settings) {
        MaterialSettingItem s{};
        s.name = ss(l.name);
        s.value = ss(l.value);
        s.start = ss(l.start);
        s.changed = l.changed;
        settings.push_back(std::move(s));
    }
    v.set_settings(std::make_shared<slint::VectorModel<MaterialSettingItem>>(std::move(settings)));
    v.set_settings_note(ss(p.settings_note));
    v.set_has_starts(p.has_starts);
    v.set_models(std::make_shared<ModelNames>(list_));
    if (!p.look || p.loading || p.look == pictured_) return;
    // Another material: its row, its top, and its picture on the models that wear it.
    pictured_ = p.look;
    v.set_page_scroll_y(0);
    if (const int row = list_.row_of_look(p.look); row >= 0) v.set_current(row);
    if (!p.shader_bytes) return;
    auto models = std::make_shared<cm::MaterialModels>();
    for (const auto& m : p.models) {
        castlemist::db::MaterialModel on_model;
        on_model.base_id = m.base_id;
        on_model.file_id = m.file_id;
        on_model.material_file_id = p.shader_file;
        on_model.slot = static_cast<int>(m.slot);
        models->push_back(std::move(on_model));
    }
    session_->open(p.shader_base, p.shader_bytes, List::app_host().dat_path(), std::move(models));
}

void MaterialBrowser::show_picture() {
    if (!alive_ || app_.quitting || !session_) return;
    const cm::MaterialState& s = session_->state();
    const auto& v = app_.ui->global<MaterialsView>();
    v.set_preview_row(s.preview_row);
    v.set_has_models(s.has_models);
    v.set_can_preview(s.can_preview);
    v.set_shape(static_cast<int>(s.shown));
    v.set_picture_label(ss(s.picture.label));
    v.set_picture_note(ss(s.picture.note));
    if (s.picture.pixels.rgba != picture_seen_) {
        picture_seen_ = s.picture.pixels.rgba;
        v.set_picture(image_of(s.picture.pixels));
    }
}

void MaterialBrowser::set_shape(cm::MaterialShape shape) {
    if (session_) session_->set_shape(shape);
}

// ----------------------------------------------------------------- the app --

void MaterialBrowser::index_build_changed() { show_list(); }
void MaterialBrowser::index_changed() { list_.index_changed(listing()); }

void MaterialBrowser::archive_closed() {
    rest_.stop();
    left_.clear();
    return_to_ = 0;
    list_.close();
}

void MaterialBrowser::names_changed() {
    if (listing() || page_on_) list_.names_changed();
}

void MaterialBrowser::rescaled() {
    const auto& v = app_.ui->global<MaterialsView>();
    list_.set_picture_sides(drawn_side(app_.ui, v.get_row_side()), drawn_side(app_.ui, v.get_page_side()));
    rows_->reset();
}

void MaterialBrowser::apply_palette() {
    if (session_) session_->backdrop_changed();
}

bool MaterialBrowser::settled() const {
    return !list_.pending() && !list_.loading() && !list_.page().loading && session_ && session_->idle() &&
           !session_->state().loading && !session_->state().previewing;
}

} // namespace castlemist::shell
