/// @file
/// @brief The shell's composite data viewer (shell_composite.h): the CompositeView
///        global's data and callbacks, the parts list's model, and the part preview.

#include "shell_composite.h"

#include "image_view.h"
#include "shell_app.h"
#include "shell_pane_viewers.h"
#include "shown_text.h"

#include "castlemist/ui/shell_bridge.h"

#include <algorithm>
#include <string_view>

namespace castlemist::shell {
namespace {

using std::chrono::milliseconds;
namespace cmp = castlemist::composite;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }

int as_int(uint32_t v) { return v > 0x7FFFFFFFu ? 0 : static_cast<int>(v); }

/// A section as the Slint list draws it. A table's columns get a width from the
/// longest text they hold.
CompositeSection section_item(const cm::OverviewSection& s) {
    CompositeSection out{};
    out.kind = static_cast<int>(s.kind);
    out.title = ss(s.title);
    out.count = ss(s.count);
    out.note = ss(s.note);
    auto cols = std::make_shared<slint::VectorModel<slint::SharedString>>();
    for (const std::string& c : s.columns) cols->push_back(ss(c));
    out.columns = cols;
    auto cells = std::make_shared<slint::VectorModel<CompositeCell>>();
    for (const cm::OverviewCell& c : s.cells) {
        CompositeCell item{};
        item.text = ss(c.text);
        item.sub = ss(c.sub);
        item.kind = static_cast<int>(c.kind);
        item.value = as_int(c.value);
        item.tip = ss(c.tip);
        cells->push_back(item);
    }
    out.cells = cells;
    if (s.kind == cm::SectionKind::Table && !s.columns.empty()) {
        const size_t n = s.columns.size();
        size_t first = s.columns[0].size(), rest = 0;
        for (size_t i = 1; i < n; ++i) rest = std::max(rest, s.columns[i].size());
        for (size_t i = 0; i < s.cells.size(); ++i)
            (i % n == 0 ? first : rest) = std::max(i % n == 0 ? first : rest, s.cells[i].text.size());
        out.first_w = static_cast<int>(std::clamp<size_t>(first * 7 + 14, 28, 160));
        out.col_w = static_cast<int>(std::clamp<size_t>(rest * 7 + 14, 56, 150));
    }
    return out;
}

} // namespace

/// The parts list: one row per part the filter keeps, built when the list draws it.
class CompositePartModel final : public slint::Model<CompositePartItem> {
public:
    const cm::CompositeDoc* doc = nullptr;
    int race = -1;
    const std::vector<int>* rows = nullptr;

    size_t row_count() const override { return rows && doc ? rows->size() : 0; }
    std::optional<CompositePartItem> row_data(size_t i) const override {
        if (!doc || !rows || i >= rows->size() || race < 0 || static_cast<size_t>(race) >= doc->parts.size())
            return std::nullopt;
        const auto& parts = doc->parts[static_cast<size_t>(race)];
        const size_t p = static_cast<size_t>((*rows)[i]);
        if (p >= parts.size()) return std::nullopt;
        const cm::CompositePart& part = parts[p];
        const cmp::CompositeFileData& fd = *part.fd;
        CompositePartItem it{};
        it.name = ss(part.name);
        const std::string what = cm::composite_slot_name(fd.type);
        it.slot = ss(std::to_string(fd.type) + (what.empty() ? "" : " " + what));
        it.mesh = as_int(fd.mesh_base);
        it.overlap = as_int(fd.mesh_overlap);
        it.texture = as_int(fd.texture_base);
        it.normal = as_int(fd.texture_normal);
        it.dye1 = as_int(fd.mask_dye[0]);
        it.dye2 = as_int(fd.mask_dye[1]);
        it.dye3 = as_int(fd.mask_dye[2]);
        it.dye4 = as_int(fd.mask_dye[3]);
        it.repeat = part.same_name > 1;
        std::string tip = "entry " + std::to_string(part.entry);
        if (fd.mesh_overlap) tip += " · overlap mesh " + std::to_string(fd.mesh_overlap);
        if (fd.mask_cut) tip += " · cut mask " + std::to_string(fd.mask_cut);
        if (part.same_name > 1)
            tip += part.first ? " · the first of " + std::to_string(part.same_name) + " entries with this name"
                              : " · repeats an earlier entry's name (which one the game uses is UNPROVEN)";
        it.tip = ss(tip);
        return it;
    }
    void changed() { notify_reset(); }
};

CompositeViewer::CompositeViewer(App& app) : app_(app), part_model_(std::make_shared<CompositePartModel>()) {
    part_model_->rows = &part_rows_;
    if (app_.pane_viewers) {
        mesh_slot_ = app_.pane_viewers->images().add();
        texture_slot_ = app_.pane_viewers->images().add();
    }
    wire();
}

CompositeViewer::~CompositeViewer() { shutdown(); }

void CompositeViewer::shutdown() {
    alive_.reset();
    race_rest_.stop();
    part_rest_.stop();
    session_.reset();  // joins the worker
}

void CompositeViewer::wire() {
    const auto& v = app_.ui->global<CompositeView>();
    v.set_races(races_);
    v.set_atlases(atlases_);
    v.set_sections(section_items_);
    v.set_parts(part_model_);
    v.set_variants(variant_items_);
    v.set_variant_detail(detail_items_);
    v.set_mesh_slot(std::max(mesh_slot_, 0));
    v.set_texture_slot(std::max(texture_slot_, 0));
    v.set_atlas_note(ss("Where each part is drawn in a character's 1024 \xC3\x97 1024 texture. Numbers are each rect's "
                        "place in the file. Point at a rect to see its corners. The file groups the rects into slots; "
                        "that reading is UNPROVEN."));

    // Opening another entry may run a loop of its own: from the event loop, never from
    // inside the Slint callback of the click.
    const std::weak_ptr<bool> alive = alive_;
    auto later = [alive](std::function<void()> f) {
        slint::invoke_from_event_loop([alive, f = std::move(f)] {
            if (!alive.expired()) f();
        });
    };
    v.on_race_clicked([this](int race) {
        race_rest_.stop();
        select_race(race);
    });
    v.on_race_moved([this](int race) {
        pending_race_ = race;
        race_rest_.start(slint::TimerMode::SingleShot, milliseconds(70), [this] {
            const int r = pending_race_;
            pending_race_ = -2;
            if (r >= -1) select_race(r);
        });
    });
    v.on_tab_selected([this](int tab) { select_tab(tab); });
    v.on_filter_edited([this](slint::SharedString t) { set_filter(str(t)); });
    v.on_part_clicked([this](int row) {
        part_rest_.stop();
        click_part(row);
    });
    // By the keys: the part is drawn once the selection rests, as the file list's does.
    // The timer keeps the part, not the row: a filter edit moves the rows under it.
    v.on_part_moved([this](int row) {
        if (row < 0 || static_cast<size_t>(row) >= part_rows_.size()) return;
        part_row_ = row;
        pending_part_ = part_rows_[static_cast<size_t>(row)];
        part_rest_.start(slint::TimerMode::SingleShot, milliseconds(70), [this] {
            const auto it = std::find(part_rows_.begin(), part_rows_.end(), pending_part_);
            pending_part_ = -1;
            if (it != part_rows_.end()) click_part(static_cast<int>(it - part_rows_.begin()));
        });
    });
    v.on_variant_clicked([this](int row) { click_variant(row); });
    v.on_open_file([this, later](int id) { later([this, id] { open_file(static_cast<uint32_t>(id)); }); });
    v.on_show_part([this](int part) { show_part(part); });
}

// ----------------------------------------------------------------- entries --

void CompositeViewer::ensure_session(const std::string& dat_path) {
    if (session_ && dat_path == dat_path_) return;
    session_.reset();
    dat_path_ = dat_path;
    doc_seen_ = nullptr;
    preview_seen_ = 0;
    cm::CompositeSession::Env env = cm::composite_session_env(dat_path);
    const std::weak_ptr<bool> alive = alive_;
    env.post = [alive](std::function<void()> f) {
        slint::invoke_from_event_loop([alive, f = std::move(f)] {
            if (!alive.expired()) f();
        });
    };
    env.changed = [this] { sync(); };
    env.thumb = 320;
    session_ = std::make_unique<cm::CompositeSession>(std::move(env));
}

void CompositeViewer::close() {
    race_rest_.stop();
    part_rest_.stop();
    if (session_ && session_->state().open) {
        session_->close();
        sync();
    }
}

void CompositeViewer::entry_opened() { close(); }

void CompositeViewer::entry_applied(uint32_t) {
    const cm::CompositeDocEntry e = cm::composite_doc_entry();
    if (!e.open) {
        close();
        return;
    }
    ensure_session(e.dat_path);
    race_ = -1;
    tab_ = 0;
    filter_.clear();
    part_row_ = variant_row_ = -1;
    const auto& v = app_.ui->global<CompositeView>();
    v.set_current_race(-1);
    v.set_tab(0);
    v.set_filter("");
    v.set_hint("");
    v.set_race_scroll_y(0);
    v.set_overview_scroll_y(0);
    session_->open(e.base, e.bytes);
    sync();
}

const cm::CompositeState* CompositeViewer::state() const { return session_ ? &session_->state() : nullptr; }

bool CompositeViewer::settled() const {
    if (!session_) return true;
    const cm::CompositeState& s = session_->state();
    return !s.loading && !s.preview_loading && session_->idle();
}

void CompositeViewer::sync() {
    if (!session_) return;
    const cm::CompositeState& s = session_->state();
    const auto& v = app_.ui->global<CompositeView>();
    if (s.loading != loading_seen_ || s.error != error_seen_) {
        loading_seen_ = s.loading;
        error_seen_ = s.error;
        v.set_loading(s.loading);
        v.set_error(ss(s.error));
    }
    if (s.doc.get() != doc_seen_) {
        doc_seen_ = s.doc.get();
        rebuild_doc();
    }
    if (s.preview_serial != preview_seen_) {
        preview_seen_ = s.preview_serial;
        push_preview();
    }
}

// ------------------------------------------------------------------- views --

void CompositeViewer::rebuild_doc() {
    const cm::CompositeState* s = state();
    const cm::CompositeDoc* doc = s ? s->doc.get() : nullptr;
    const auto& v = app_.ui->global<CompositeView>();
    races_->clear();
    atlases_->clear();
    part_model_->doc = doc;
    if (!doc) {
        v.set_summary("");
        v.set_races_title("");
        race_ = -1;
        rebuild_race();
        return;
    }
    v.set_summary(ss(cm::composite_summary(*doc)));
    for (const cm::RaceRow& r : cm::composite_race_rows(*doc)) {
        CompositeRaceItem it{};
        it.name = ss(r.name);
        it.counts = ss(r.counts);
        races_->push_back(it);
    }
    v.set_races_title(ss(std::to_string(doc->comp->races.size()) + " RACES AND SEXES"));
    for (const cm::AtlasView& a : cm::composite_atlases(*doc->comp)) {
        CompositeAtlasItem it{};
        it.name = ss(a.name);
        it.facts = ss(a.facts);
        auto rects = std::make_shared<slint::VectorModel<CompositeRectItem>>();
        for (const cm::AtlasRectView& r : a.rects) {
            CompositeRectItem ri{};
            ri.x = r.x;
            ri.y = r.y;
            ri.w = r.w;
            ri.h = r.h;
            ri.label = ss(r.label);
            ri.tip = ss(r.tip);
            rects->push_back(ri);
        }
        it.rects = rects;
        atlases_->push_back(it);
    }
    rebuild_race();
}

void CompositeViewer::rebuild_race() {
    const cm::CompositeState* s = state();
    const cm::CompositeDoc* doc = s ? s->doc.get() : nullptr;
    const auto& v = app_.ui->global<CompositeView>();
    if (!doc || race_ < 0 || static_cast<size_t>(race_) >= doc->comp->races.size()) race_ = -1;
    v.set_current_race(race_);
    section_items_->clear();
    sections_.clear();
    if (race_ >= 0) {
        const cmp::CompositeRace& r = doc->comp->races[static_cast<size_t>(race_)];
        v.set_race_title(ss(r.name));
        v.set_parts_tab(ss("Parts (" + cm::composite_count_label(r.file_data_entries.size()) + ")"));
        v.set_variants_tab(ss("Variants (" + cm::composite_count_label(r.variants.size()) + ")"));
        sections_ = cm::composite_race_overview(*doc, race_);
        for (const cm::OverviewSection& sec : sections_) section_items_->push_back(section_item(sec));
    }
    v.set_overview_scroll_y(0);
    part_model_->race = race_;
    rebuild_parts();
    rebuild_variants();
}

void CompositeViewer::rebuild_parts() {
    const cm::CompositeState* s = state();
    const cm::CompositeDoc* doc = s ? s->doc.get() : nullptr;
    // Keep the part on show selected when the filter still holds it.
    const int keep = part_row_ >= 0 && static_cast<size_t>(part_row_) < part_rows_.size()
                         ? part_rows_[static_cast<size_t>(part_row_)]
                         : -1;
    part_rows_ = doc && race_ >= 0 ? cm::composite_part_filter(*doc, race_, filter_) : std::vector<int>{};
    part_row_ = -1;
    if (keep >= 0) {
        const auto it = std::find(part_rows_.begin(), part_rows_.end(), keep);
        if (it != part_rows_.end()) part_row_ = static_cast<int>(it - part_rows_.begin());
    }
    part_model_->changed();
    app_.ui->global<CompositeView>().set_current_part(part_row_);
    push_counts();
}

void CompositeViewer::rebuild_variants() {
    const cm::CompositeState* s = state();
    const cm::CompositeDoc* doc = s ? s->doc.get() : nullptr;
    variant_rows_ = doc && race_ >= 0 ? cm::composite_variant_rows(*doc, race_, filter_) : std::vector<cm::VariantRow>{};
    variant_items_->clear();
    for (const cm::VariantRow& r : variant_rows_) {
        CompositeVariantItem it{};
        it.name = ss(r.name);
        it.components = ss(r.components);
        it.preset = ss(r.preset);
        it.skin = ss(r.skin);
        it.names = ss(r.names);
        variant_items_->push_back(it);
    }
    variant_row_ = -1;
    detail_items_->clear();
    app_.ui->global<CompositeView>().set_current_variant(-1);
    push_counts();
}

void CompositeViewer::push_counts() {
    const cm::CompositeState* s = state();
    const cm::CompositeDoc* doc = s ? s->doc.get() : nullptr;
    std::string count;
    if (doc && race_ >= 0) {
        const cmp::CompositeRace& r = doc->comp->races[static_cast<size_t>(race_)];
        count = tab_ == 2 ? cm::composite_filter_count(variant_rows_.size(), r.variants.size(), "variant")
                          : cm::composite_filter_count(part_rows_.size(), r.file_data_entries.size(), "part");
        if (tab_ == 1) count += " \xC2\xB7 click a part to see its mesh and texture";
    }
    app_.ui->global<CompositeView>().set_filter_count(ss(count));
}

void CompositeViewer::push_preview() {
    const cm::CompositeState* s = state();
    const auto& v = app_.ui->global<CompositeView>();
    ImageHub* hub = app_.pane_viewers ? &app_.pane_viewers->images() : nullptr;
    const bool has = s && s->preview_part >= 0 && s->doc;
    v.set_has_preview(has);
    if (!has) {
        if (hub && mesh_slot_ >= 0) hub->clear(mesh_slot_);
        if (hub && texture_slot_ >= 0) hub->clear(texture_slot_);
        return;
    }
    const auto& parts = s->doc->parts;
    std::string title;
    if (s->preview_race >= 0 && static_cast<size_t>(s->preview_race) < parts.size() &&
        static_cast<size_t>(s->preview_part) < parts[static_cast<size_t>(s->preview_race)].size()) {
        const cm::CompositePart& p = parts[static_cast<size_t>(s->preview_race)][static_cast<size_t>(s->preview_part)];
        const std::string what = cm::composite_slot_name(p.fd->type);
        title = p.name + " \xC2\xB7 " + std::to_string(p.fd->type) + (what.empty() ? "" : " " + what);
    }
    v.set_preview_title(ss(title));
    v.set_preview_loading(s->preview_loading);
    v.set_preview_error(ss(s->preview_error));
    const cm::PartPreview* pv = s->preview.get();
    v.set_preview_mesh_note(ss(pv ? pv->mesh_note : ""));
    v.set_preview_texture_note(ss(pv ? pv->texture_note : ""));
    if (!hub) return;
    if (s->preview_loading) return;   // the last pictures stay until the new ones are drawn
    if (pv && pv->mesh.valid()) hub->set_pixels(mesh_slot_, pv->mesh);
    else hub->clear(mesh_slot_, pv ? pv->mesh_note : s->preview_error);
    if (pv && pv->texture.valid()) hub->set_pixels(texture_slot_, pv->texture);
    else hub->clear(texture_slot_, pv ? pv->texture_note : "");
}

// ------------------------------------------------------------------ clicks --

void CompositeViewer::select_race(int race) {
    if (race == race_ && race >= -1) {
        app_.ui->global<CompositeView>().set_current_race(race_);
        return;
    }
    race_ = race;
    part_row_ = -1;
    app_.ui->global<CompositeView>().set_parts_scroll_y(0);
    app_.ui->global<CompositeView>().set_variants_scroll_y(0);
    rebuild_race();
}

void CompositeViewer::select_tab(int tab) {
    tab_ = std::clamp(tab, 0, 2);
    app_.ui->global<CompositeView>().set_tab(tab_);
    app_.ui->global<CompositeView>().set_hint("");
    push_counts();
}

void CompositeViewer::set_filter(const std::string& text) {
    if (text == filter_) return;
    filter_ = text;
    rebuild_parts();
    rebuild_variants();
}

void CompositeViewer::click_part(int row) {
    if (!session_ || row < 0 || static_cast<size_t>(row) >= part_rows_.size()) return;
    part_row_ = row;
    app_.ui->global<CompositeView>().set_current_part(row);
    session_->preview_part(race_, part_rows_[static_cast<size_t>(row)]);
    sync();
}

void CompositeViewer::click_variant(int row) {
    const cm::CompositeState* s = state();
    if (!s || !s->doc || row < 0 || static_cast<size_t>(row) >= variant_rows_.size()) return;
    variant_row_ = row;
    app_.ui->global<CompositeView>().set_current_variant(row);
    detail_items_->clear();
    detail_items_->push_back(
        section_item(cm::composite_variant_detail(*s->doc, race_, variant_rows_[static_cast<size_t>(row)].variant)));
    app_.ui->global<CompositeView>().set_detail_scroll_y(0);
}

void CompositeViewer::open_file(uint32_t fileId) {
    if (!fileId) return;
    const uint32_t base = cm::base_of_file_id(fileId);
    if (base) app_.open_base(base);
}

void CompositeViewer::show_part(int part) {
    const cm::CompositeState* s = state();
    if (!s || !s->doc || race_ < 0 || part < 0 || static_cast<size_t>(part) >= s->doc->parts[static_cast<size_t>(race_)].size())
        return;
    const std::string name = s->doc->parts[static_cast<size_t>(race_)][static_cast<size_t>(part)].name;
    const auto& v = app_.ui->global<CompositeView>();
    filter_ = name;
    v.set_filter(ss(name));
    part_row_ = -1;
    rebuild_parts();
    rebuild_variants();
    select_tab(1);
    const auto it = std::find(part_rows_.begin(), part_rows_.end(), part);
    if (it != part_rows_.end()) click_part(static_cast<int>(it - part_rows_.begin()));
}

} // namespace castlemist::shell
