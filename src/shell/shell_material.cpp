/// @file
/// @brief The shell's shader viewer (shell_material.h): the AmatView global's data
///        and callbacks, and the disassembly slot of the text viewer.

#include "shell_material.h"

#include "shell_app.h"
#include "shell_material_list.h"
#include "shell_pane_viewers.h"
#include "shown_text.h"
#include "text_view.h"

#include "castlemist/format/struct_template.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <string_view>

namespace castlemist::shell {
namespace {

using std::chrono::milliseconds;
namespace ex = castlemist::extract;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }

std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return std::wstring(s.begin(), s.end());
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string count_label(size_t shown, size_t all) {
    auto th = [](size_t n) {
        std::string s = std::to_string(n);
        for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
        return s;
    };
    const char* word = all == 1 ? " PROGRAM" : " PROGRAMS";
    return shown == all ? th(all) + word : th(shown) + " OF " + th(all) + word;
}

// A common AMAT can have thousands of users. Format just the visible rows.
class ModelList final : public slint::Model<slint::SharedString> {
public:
    explicit ModelList(std::shared_ptr<const cm::MaterialModels> rows) : rows_(std::move(rows)) {}
    size_t row_count() const override { return rows_ ? rows_->size() : 0; }
    std::optional<slint::SharedString> row_data(size_t i) const override {
        if (i >= row_count()) return std::nullopt;
        const auto& row = (*rows_)[i];
        return ss(row.file_id ? "Model " + std::to_string(row.file_id)
                              : "Base " + std::to_string(row.base_id));
    }
private:
    std::shared_ptr<const cm::MaterialModels> rows_;
};

slint::Image preview_image(const cm::ImagePixels& pixels) {
    if (!pixels.valid()) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(pixels.width),
                                                    static_cast<uint32_t>(pixels.height));
    std::memcpy(buf.begin(), pixels.rgba->data(), static_cast<size_t>(pixels.width) * pixels.height * 4);
    return slint::Image(buf);
}

AmatInfoItem info_item(const cm::MaterialInfoRow& r) {
    AmatInfoItem it{};
    it.kind = static_cast<int>(r.kind);
    it.a = ss(r.a);
    it.b = ss(r.b);
    it.c = ss(r.c);
    return it;
}

} // namespace

MaterialViewer::MaterialViewer(App& app) : app_(app) { wire(); }

MaterialViewer::~MaterialViewer() { shutdown(); }

void MaterialViewer::apply_palette() {
    if (session_) session_->backdrop_changed();
}

void MaterialViewer::shutdown() {
    alive_.reset();
    rest_.stop();
    note_timer_.stop();
    session_.reset();  // joins the worker
}

void MaterialViewer::wire() {
    const auto& v = app_.ui->global<AmatView>();
    v.set_facts(facts_);
    v.set_slots(slots_);
    v.set_tree(tree_);
    v.set_shaders(shaders_);
    v.set_left(left_);
    v.set_right(right_);

    cm::MaterialSession::Env env;
    const std::weak_ptr<bool> alive = alive_;
    env.post = [alive](std::function<void()> f) {
        slint::invoke_from_event_loop([alive, f = std::move(f)] {
            if (!alive.expired()) f();
        });
    };
    env.tpl = [] { return castlemist::tpl::get_or_auto_load(); };
    env.changed = [this] { sync(); };
    env.backdrop = [this]() -> std::array<float, 3> {   // what the picture's box is filled with
        const slint::Color c = app_.ui->global<Theme>().get_raised();
        return {c.red() / 255.0f, c.green() / 255.0f, c.blue() / 255.0f};
    };
    session_ = std::make_unique<cm::MaterialSession>(std::move(env));

    v.on_preview_model([this](int row) {
        if (session_) session_->preview(row);
    });
    v.on_pick_shape([this](int shape) {
        if (shape >= 0 && shape <= static_cast<int>(cm::MaterialShape::Flat)) set_shape(static_cast<cm::MaterialShape>(shape));
    });
    v.on_open_model([this](int row) {
        const auto* s = state();
        if (!s || !s->models || row < 0 || static_cast<size_t>(row) >= s->models->size()) return;
        app_.open_base((*s->models)[static_cast<size_t>(row)].base_id);
    });
    v.on_show_materials([this] {
        slint::invoke_from_event_loop([this, alive = std::weak_ptr<bool>(alive_)] {
            if (!alive.expired() && state() && app_.material_list) app_.material_list->show_shader(state()->base);
        });
    });
    v.on_open_borrowed([this] {
        slint::invoke_from_event_loop([this, alive = std::weak_ptr<bool>(alive_)] {
            if (!alive.expired()) open_borrowed();
        });
    });
    v.on_overview([this] { show_overview(); });
    v.on_shader_clicked([this](int row) {
        rest_.stop();
        click_row(row);
    });
    // By the keys: the shader opens once the selection rests, as the file list's does.
    // The timer keeps the shader, not the row: a filter edit moves the rows under it.
    v.on_shader_moved([this](int row) {
        if (row < 0 || static_cast<size_t>(row) >= rows_.size()) return;
        pending_ = rows_[static_cast<size_t>(row)];
        rest_.start(slint::TimerMode::SingleShot, milliseconds(70), [this] {
            const int s = pending_;
            pending_ = -1;
            if (s >= 0) show_shader(s);
        });
    });
    v.on_open_shader([this](int index) { open_shader(index); });
    v.on_filter_edited([this](slint::SharedString t) { set_filter(str(t)); });
}

// ----------------------------------------------------------------- entries --

void MaterialViewer::entry_opened() {
    rest_.stop();
    if (session_ && (session_->state().base || session_->state().doc || session_->state().loading))
        session_->entry_pending();
}

void MaterialViewer::close() {
    rest_.stop();
    if (session_) session_->close();
}

void MaterialViewer::index_changed() {
    if (session_) session_->refresh_models();
}

void MaterialViewer::entry_applied(uint32_t base) {
    const cm::MaterialDocEntry e = cm::material_doc_entry();
    if (!e.kind || !session_) {
        close();
        return;
    }
    if (text_slot_ < 0 && app_.pane_viewers) {
        text_slot_ = app_.pane_viewers->texts().add();
        app_.ui->global<AmatView>().set_text_slot(text_slot_);
    }
    filter_.clear();
    shader_ = -1;
    const auto& v = app_.ui->global<AmatView>();
    v.set_filter("");
    v.set_current(-1);
    v.set_list_scroll_y(0);
    v.set_tree_scroll_y(0);
    session_->open(base, e.bytes, e.dat_path);
}

const cm::MaterialState* MaterialViewer::state() const { return session_ ? &session_->state() : nullptr; }

bool MaterialViewer::settled() const {
    if (!session_ || session_->state().loading || session_->state().previewing || !session_->idle()) return false;
    return !app_.pane_viewers || app_.pane_viewers->texts().settled();
}

// -------------------------------------------------------------------- sync --

void MaterialViewer::sync() {
    if (!session_ || !alive_ || app_.quitting) return;
    const cm::MaterialState& s = session_->state();
    const auto& v = app_.ui->global<AmatView>();
    v.set_preview_row(s.preview_row);
    v.set_shape(static_cast<int>(s.shown));
    v.set_has_models(s.has_models);
    v.set_can_preview(s.can_preview);
    v.set_picture_label(ss(s.picture.label));
    v.set_picture_note(ss(s.picture.note));
    // Each picture is an immutable buffer. Leave Slint's image (and the uploaded
    // texture) alone until another one is on show.
    if (s.picture.pixels.rgba != picture_seen_) {
        picture_seen_ = s.picture.pixels.rgba;
        v.set_picture(preview_image(s.picture.pixels));
    }
    if (s.models != models_seen_) {
        models_seen_ = s.models;
        v.set_models(std::make_shared<ModelList>(s.models));
    }
    // The picture is of one material that uses the shader: say whose textures those are.
    const cm::MaterialModels* on = s.models && s.preview_row >= 0 && static_cast<size_t>(s.preview_row) < s.models->size() ? s.models.get() : nullptr;
    v.set_has_materials(s.materials && *s.materials);
    v.set_borrowed(ss(on && s.picture_slot >= 0 && s.picture.pixels.valid() && app_.material_list
                          ? "Shown in the material on " + app_.material_list->list().model_label((*on)[static_cast<size_t>(s.preview_row)].base_id,
                                                                                                (*on)[static_cast<size_t>(s.preview_row)].file_id)
                          : std::string()));
    const auto rejection = s.base && !s.models ? cm::material_index_error() : std::string{};
    v.set_usage(ss(rejection.empty() ? s.usage : rejection));
    // A thumbnail arriving while a shader is open must leave the shader alone.
    if (s.serial == serial_seen_) return;
    serial_seen_ = s.serial;
    v.set_loading(s.loading);
    v.set_error(ss(s.error));
    std::vector<AmatFactItem> facts;
    std::vector<AmatChipItem> slots;
    std::vector<AmatTreeItem> tree;
    all_rows_.clear();
    if (s.doc) {
        const ex::AmatView& d = *s.doc;
        v.set_summary(ss(cm::material_summary(d)));
        for (const cm::MaterialFact& f : cm::material_facts(d)) {
            AmatFactItem it{};
            it.label = ss(f.label);
            it.value = ss(f.value);
            facts.push_back(it);
        }
        for (const cm::MaterialSlotChip& c : cm::material_slot_chips(d)) {
            AmatChipItem it{};
            it.index = ss(c.index);
            it.name = ss(c.name);
            it.tip = ss(c.tip);
            slots.push_back(it);
        }
        for (const cm::MaterialTreeRow& r : cm::material_tree_rows(d)) {
            AmatTreeItem it{};
            it.kind = static_cast<int>(r.kind);
            it.title = ss(r.title);
            it.sub = ss(r.sub);
            it.state = ss(r.state);
            it.flags = ss(r.flags);
            it.pixel = r.pixel;
            std::vector<AmatVsItem> vs;
            for (const cm::MaterialVsChip& c : r.vertex) {
                AmatVsItem x{};
                x.variant = c.variant;
                x.shader = c.shader;
                vs.push_back(x);
            }
            it.vs = std::make_shared<slint::VectorModel<AmatVsItem>>(std::move(vs));
            tree.push_back(std::move(it));
        }
        all_rows_ = cm::material_shader_rows(d);
    } else {
        v.set_summary("");
    }
    facts_->set_vector(std::move(facts));
    slots_->set_vector(std::move(slots));
    tree_->set_vector(std::move(tree));
    rows_ = s.doc ? cm::material_shader_filter(*s.doc, filter_) : std::vector<int>{};
    rebuild_list();
    show_overview();
}

void MaterialViewer::rebuild_list() {
    const auto& v = app_.ui->global<AmatView>();
    std::vector<AmatShaderItem> items;
    items.reserve(rows_.size());
    int current = -1;
    for (size_t i = 0; i < rows_.size(); ++i) {
        const int index = rows_[i];
        if (index < 0 || static_cast<size_t>(index) >= all_rows_.size()) continue;
        const cm::MaterialShaderRow& r = all_rows_[static_cast<size_t>(index)];
        AmatShaderItem it{};
        it.index = r.index;
        it.label = ss(r.label);
        it.stage = ss(r.stage);
        it.instr = ss(r.instructions);
        it.users = ss(r.users);
        it.unproven = r.unproven;
        items.push_back(it);
        if (index == shader_) current = static_cast<int>(items.size()) - 1;
    }
    shaders_->set_vector(std::move(items));
    v.set_shader_count(ss(count_label(rows_.size(), all_rows_.size())));
    v.set_current(shader_ < 0 ? -1 : current);
}

// ----------------------------------------------------------------- actions --

void MaterialViewer::show_overview() {
    // A keyboard selection still resting must not open a shader over the overview.
    rest_.stop();
    pending_ = -1;
    shader_ = -1;
    const auto& v = app_.ui->global<AmatView>();
    v.set_current(-1);
    left_->set_vector({});
    right_->set_vector({});
    v.set_shader_title("");
    v.set_shader_facts("");
    v.set_listing_note("");
    note_timer_.stop();
    if (text_slot_ >= 0 && app_.pane_viewers) app_.pane_viewers->texts().clear(text_slot_, "Pick a program.");
}

void MaterialViewer::click_row(int row) {
    if (row < 0 || static_cast<size_t>(row) >= rows_.size()) return;
    show_shader(rows_[static_cast<size_t>(row)]);
}

void MaterialViewer::open_shader(int index) {
    const cm::MaterialState* s = state();
    if (!s || !s->doc || index < 0 || static_cast<size_t>(index) >= s->doc->shaders.size()) return;
    // An effect's shader link wins over a keyboard selection still resting.
    rest_.stop();
    pending_ = -1;
    if (std::find(rows_.begin(), rows_.end(), index) == rows_.end()) {
        filter_.clear();
        app_.ui->global<AmatView>().set_filter("");
        rows_ = cm::material_shader_filter(*s->doc, filter_);
    }
    show_shader(index);
    // Bring its row into view.
    const auto it = std::find(rows_.begin(), rows_.end(), index);
    if (it != rows_.end()) {
        const float row_h = 44.0f;
        const float y = static_cast<float>(it - rows_.begin()) * row_h;
        const auto& v = app_.ui->global<AmatView>();
        const float top = -v.get_list_scroll_y();
        if (y < top || y > top + 400.0f) v.set_list_scroll_y(-std::max(0.0f, y - 3 * row_h));
    }
}

void MaterialViewer::set_filter(const std::string& text) {
    filter_ = text;
    const cm::MaterialState* s = state();
    rows_ = s && s->doc ? cm::material_shader_filter(*s->doc, filter_) : std::vector<int>{};
    app_.ui->global<AmatView>().set_list_scroll_y(0);
    rebuild_list();
}

void MaterialViewer::open_borrowed() {
    const cm::MaterialState* s = state();
    if (!s || !s->models || s->preview_row < 0 || static_cast<size_t>(s->preview_row) >= s->models->size() || s->picture_slot < 0) return;
    if (app_.material_list)
        app_.material_list->open_slot((*s->models)[static_cast<size_t>(s->preview_row)].base_id, static_cast<uint32_t>(s->picture_slot));
}

void MaterialViewer::set_shape(cm::MaterialShape shape) {
    if (session_) session_->set_shape(shape);
}

void MaterialViewer::show_shader(int index) {
    const cm::MaterialState* s = state();
    if (!s || !s->doc || index < 0 || static_cast<size_t>(index) >= s->doc->shaders.size()) return;
    shader_ = index;
    rebuild_list();
    const ex::AmatView& d = *s->doc;
    const auto& v = app_.ui->global<AmatView>();
    v.set_shader_title(ss(cm::material_shader_title(d, index)));
    v.set_shader_facts(ss(cm::material_shader_facts(d, index)));
    std::vector<AmatInfoItem> left, right;
    for (const cm::MaterialInfoRow& r : cm::material_shader_left(d, index)) left.push_back(info_item(r));
    for (const cm::MaterialInfoRow& r : cm::material_shader_right(d, index)) right.push_back(info_item(r));
    left_->set_vector(std::move(left));
    right_->set_vector(std::move(right));
    if (text_slot_ < 0 || !app_.pane_viewers) return;
    // The listing is made on the text viewer's worker; the document stays alive in the
    // closure even if another material opens meanwhile.
    std::shared_ptr<const ex::AmatView> doc = s->doc;
    // 0 while the listing is being made, else 1 + ShaderListingStatus.
    auto listing = std::make_shared<std::atomic<int>>(0);
    cm::TextOptions options;
    options.detect = false;
    options.lang = cm::TextLang::Plain;
    v.set_listing_note("");
    app_.pane_viewers->texts().set_source(text_slot_, [doc, index, listing]() -> std::wstring {
        ex::ShaderListingStatus status = ex::ShaderListingStatus::Unreadable;
        std::string why;
        const std::string text = ex::shader_disassembly(doc->shaders[static_cast<size_t>(index)], &status, &why);
        listing->store(1 + static_cast<int>(status));
        return wide(text.empty() ? "// " + why : text);
    }, options);
    // Say where the listing came from once it has landed.
    note_flag_ = listing;
    note_timer_.start(slint::TimerMode::Repeated, milliseconds(30), [this] {
        const int f = note_flag_ ? note_flag_->load() : 1 + static_cast<int>(ex::ShaderListingStatus::Unreadable);
        if (!f) return;
        note_timer_.stop();
        if (shader_ < 0) return;
        app_.ui->global<AmatView>().set_listing_note(
            ex::shader_listing_note(static_cast<ex::ShaderListingStatus>(f - 1)));
    });
}

} // namespace castlemist::shell
