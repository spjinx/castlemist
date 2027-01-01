/// @file
/// @brief The shell's object tree (shell_content_tree.h).

#include "shell_content_tree.h"

#include "shell_app.h"
#include "shown_text.h"
#include "tooltip_card.h"
#include "wiki_hook.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_portal.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string_view>

namespace castlemist::shell {
namespace {

using std::chrono::milliseconds;

constexpr uint32_t kNone = cm::ContentObjectStore::kNone;
constexpr int kViewKind = 68;
constexpr size_t kFilesListed = 200;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }
std::string number(size_t n) { return cm::portal_number(static_cast<int64_t>(n)); }

} // namespace

/// The open rows of the tree: a row's text is made only when it is drawn.
class ObjectRowsModel final : public slint::Model<ObjectTreeRow> {
public:
    explicit ObjectRowsModel(const cm::ContentTreeRows& rows) : rows_(rows) {}
    size_t row_count() const override { return rows_.rows().size(); }
    std::optional<ObjectTreeRow> row_data(size_t i) const override {
        if (i >= rows_.rows().size()) return std::nullopt;
        const cm::TreeRow& r = rows_.rows()[i];
        const cm::TreeRowText t = cm::content_tree_row_text(*rows_.store(), *rows_.view(), r);
        ObjectTreeRow it{};
        it.folder = r.kind == cm::TreeRow::Folder;
        it.type = ss(t.type);
        it.name = ss(t.name);
        it.proven = t.proven;
        it.count = ss(t.count);
        it.depth = r.depth;
        it.can_open = rows_.can_open(r);
        it.open = it.can_open && rows_.is_open(r);
        it.dim = t.dim;
        return it;
    }
    void changed() { notify_reset(); }

private:
    const cm::ContentTreeRows& rows_;
};

ContentTreeViewer::ContentTreeViewer(App& app) : app_(app), model_(std::make_shared<ObjectRowsModel>(rows_)) {
    const auto& v = app_.ui->global<ObjectTree>();
    v.set_rows(model_);
    v.set_fields(fields_);
    v.set_files(files_);
    v.on_filter_edited([this] {
        // Typing: the filter runs once the keys rest.
        type_timer_.start(slint::TimerMode::SingleShot, milliseconds(120), [this] {
            const auto& t = app_.ui->global<ObjectTree>();
            set_filter(str(t.get_type_text()), str(t.get_name_text()), filter_.show);
        });
    });
    v.on_show_picked([this](int mode) {
        const auto& t = app_.ui->global<ObjectTree>();
        set_filter(str(t.get_type_text()), str(t.get_name_text()), static_cast<cm::TreeShow>(std::clamp(mode, 0, 2)));
    });
    v.on_clear_file([this] {
        filter_.files.clear();
        push_filter();
    });
    v.on_retry([this] { ensure(); });
    v.on_row_clicked([this](int row) { pick(row); });
    v.on_row_toggled([this](int row) { toggle(row); });
    v.on_key([this](int key) { press(key); });
    v.on_field_opened([this](int i) { open_field(i); });
    v.on_file_opened([this](int i) { open_file(i); });
}

ContentTreeViewer::~ContentTreeViewer() { shutdown(); }

void ContentTreeViewer::shutdown() {
    alive_.reset();
    type_timer_.stop();
    scroll_timer_.stop();
    if (session_) session_->cancel();
    session_.reset();   // waits for the worker: at most the pack it reads
    retired_.clear();
}

void ContentTreeViewer::retire() {
    if (session_) {
        session_->cancel();
        retired_.push_back(std::move(session_));
    }
    std::erase_if(retired_, [](const auto& s) { return s->finished(); });
}

void ContentTreeViewer::archive_changed() {
    type_timer_.stop();
    scroll_timer_.stop();
    retire();
    rows_.clear();
    model_->changed();
    view_seen_ = fields_seen_ = nullptr;
    picked_ = wanted_ = {};
    pick_first_ = false;
    object_.reset();
    filter_.files.clear();   // the old archive's
    const auto& v = app_.ui->global<ObjectTree>();
    v.set_file_note("");
    v.set_ready(false);
    v.set_error("");
    v.set_current(-1);
    v.set_scroll_y(0);
    show_detail();
}

void ContentTreeViewer::ensure() {
    const uint64_t archive = cm::archive_generation();
    if (archive != archive_) archive_changed();
    archive_ = archive;
    if (!session_) {
        cm::ContentTreeSession::Env env;
        const std::weak_ptr<bool> alive = alive_;
        env.post = [alive](std::function<void()> f) {
            slint::invoke_from_event_loop([alive, f = std::move(f)] {
                if (!alive.expired()) f();
            });
        };
        env.changed = [this] { sync(); };
        session_ = std::make_unique<cm::ContentTreeSession>(std::move(env));
        session_->set_filter(filter_);
    }
    const cm::ContentTreeState& s = session_->state();
    if (s.store ? !s.error.empty() : !s.loading) session_->load(cm::content_tree_dat_source());
    sync();
}

void ContentTreeViewer::entry_applied(int kind) {
    if (kind != kViewKind) {
        if (app_.tooltip) app_.tooltip->hide(this);
        return;
    }
    ensure();
    show_tooltip();
    if (const int row = app_.ui->global<ObjectTree>().get_current(); row >= 0) scroll_to_row(row);
}

void ContentTreeViewer::show() {
    cm::set_content_tree_view(true);
    cm::set_preview_tab(cm::PreviewTab::Preview);
    app_.ui->set_preview_tab(static_cast<int>(cm::preview_tab()));
    if (cm::content_entry_open()) {
        app_.refresh_viewer();
        entry_applied(app_.view_kind);
        return;
    }
    const uint32_t base = cm::content_root_base();
    if (base) app_.open_base(base);   // entry_applied follows
    else app_.ui->set_status_task("Open a Gw2.dat first: the object tree is read from it.");
}

bool ContentTreeViewer::used(uint32_t base) const {
    if (!base || !session_ || archive_ != cm::archive_generation() || !session_->state().store) return false;
    for (const uint32_t f : cm::file_ids_of_base(base))
        if (!session_->state().store->users_of(f).empty()) return true;
    return false;
}

void ContentTreeViewer::show_file() {
    const uint32_t base = app_.applied_base;
    std::vector<uint32_t> files;
    if (base) files = cm::file_ids_of_base(base);
    if (files.empty()) {
        app_.ui->set_status_task("Pick a file of the archive first.");
        return;
    }
    if (archive_ != cm::archive_generation()) {
        archive_changed();
        archive_ = cm::archive_generation();
    }
    filter_ = {};
    filter_.files = std::move(files);
    const auto& v = app_.ui->global<ObjectTree>();
    v.set_type_text("");
    v.set_name_text("");
    v.set_show_mode(0);
    pick_first_ = true;
    object_.reset();
    wanted_ = {};
    push_filter();
    show();
}

void ContentTreeViewer::show_object(const cschema::ContentObjectId& id) {
    if (archive_ != cm::archive_generation()) {
        archive_changed();
        archive_ = cm::archive_generation();
    }
    object_ = id;
    pick_first_ = false;
    wanted_ = {};
    filter_.files.clear();
    set_filter("", "", cm::TreeShow::All);
    show();
}

void ContentTreeViewer::set_filter(const std::string& type, const std::string& name, cm::TreeShow show) {
    const auto& v = app_.ui->global<ObjectTree>();
    v.set_type_text(ss(type));
    v.set_name_text(ss(name));
    v.set_show_mode(static_cast<int>(show));
    filter_.type = type;
    filter_.name = name;
    filter_.show = show;
    push_filter();
}

void ContentTreeViewer::push_filter() {
    type_timer_.stop();
    std::string note;
    if (!filter_.files.empty()) note = "Uses file " + std::to_string(filter_.files.front());
    app_.ui->global<ObjectTree>().set_file_note(ss(note));
    if (!session_) return;
    session_->set_filter(filter_);
    // The view on show is this filter's already: no new one comes to pick a row in.
    const cm::ContentTreeState& s = session_->state();
    if ((pick_first_ || object_ || wanted_.id != kNone) && s.view && !s.filtering && s.view->filter == filter_) show_rows();
}

bool ContentTreeViewer::settled() const {
    return session_ && !session_->state().loading && !session_->state().filtering && !type_timer_.running() &&
           (session_->state().view || !session_->state().error.empty());
}

void ContentTreeViewer::sync() {
    if (!session_) return;
    const cm::ContentTreeState& s = session_->state();
    const auto& v = app_.ui->global<ObjectTree>();
    v.set_loading(s.loading);
    v.set_error(ss(s.error));
    v.set_progress(s.packs_total ? static_cast<float>(s.packs_done) / static_cast<float>(s.packs_total) : -1.0f);
    std::string step;
    if (s.packs_done == 0) step = "This takes a few seconds the first time.";
    else if (s.packs_total && s.packs_done >= s.packs_total) step = "Sorting";
    else step = "Pack " + std::to_string(s.packs_done) + (s.packs_total ? " of " + std::to_string(s.packs_total) : std::string());
    v.set_progress_text(ss(step));
    const bool first = !view_seen_;
    if (s.view && s.view.get() != view_seen_) show_rows();
    if (s.fields.get() != fields_seen_) {
        fields_seen_ = s.fields.get();
        if (s.fields && s.fields->object == picked_.id && picked_.kind != cm::TreeRow::Folder) show_detail();
    }
    v.set_ready(s.view != nullptr && s.error.empty());
    if (s.view) {
        std::string summary = s.filtering ? "Looking..." : cm::content_tree_summary(*s.store, *s.view);
        if (s.packs_done < s.packs_total)
            summary += " \xC2\xB7 only " + std::to_string(s.packs_done) + " of " + std::to_string(s.packs_total) + " packs could be read";
        v.set_summary(ss(summary));
    }
    // The file on show may have got its way into the tree.
    if (first && view_seen_ && app_.view_kind != kViewKind) app_.refresh_viewer();
}

void ContentTreeViewer::show_rows() {
    const cm::ContentTreeState& s = session_->state();
    const size_t old_rows = rows_.rows().size();
    view_seen_ = s.view.get();
    rows_.show(s.store, s.view);
    int row = -1;
    if (object_ && s.view->filter == filter_) {
        if (const uint32_t id = s.store->find(*object_); id != kNone)
            wanted_ = {id, 0, s.store->top(id) == kNone ? cm::TreeRow::Object : cm::TreeRow::Part};
        object_.reset();
    }
    if (pick_first_) {
        pick_first_ = false;
        const auto hit = std::find_if(s.view->state.begin(), s.view->state.end(),
                                      [](uint8_t x) { return (x & cm::TreeView::kHit) != 0; });
        if (hit != s.view->state.end()) {
            const auto id = static_cast<uint32_t>(hit - s.view->state.begin());
            picked_ = {id, 0, s.store->top(id) == kNone ? cm::TreeRow::Object : cm::TreeRow::Part};
            row = rows_.reveal(picked_.kind, picked_.id);
        }
    } else if (wanted_.id != kNone) {
        picked_ = wanted_;
        row = rows_.reveal(picked_.kind, picked_.id);
    } else if (picked_.id != kNone) {
        // The row picked stays picked; without a filter its folders open so it is seen.
        row = s.view->filter.narrowed() ? rows_.row_of(picked_.kind, picked_.id) : rows_.reveal(picked_.kind, picked_.id);
    }
    wanted_ = {};
    model_->changed();
    const auto& v = app_.ui->global<ObjectTree>();
    v.set_empty_note(ss(cm::content_tree_empty_note(*s.view)));
    v.set_current(row);
    const float h = v.get_list_height(), row_h = v.get_row_h();
    set_scroll(row < 0 ? 0.0f : std::max(0.0f, static_cast<float>(row) * row_h - std::max(0.0f, h - row_h) / 2), old_rows);
    show_detail();
}

void ContentTreeViewer::select(cm::TreeRow::Kind kind, uint32_t id, int row) {
    picked_ = {id, 0, kind};
    app_.ui->global<ObjectTree>().set_current(row);
    show_detail();
}

void ContentTreeViewer::pick(int row) {
    if (row < 0 || static_cast<size_t>(row) >= rows_.rows().size()) return;
    const cm::TreeRow r = rows_.rows()[static_cast<size_t>(row)];
    select(r.kind, r.id, row);
}

void ContentTreeViewer::toggle(int row) {
    if (row < 0 || static_cast<size_t>(row) >= rows_.rows().size()) return;
    rows_.toggle(static_cast<size_t>(row));
    model_->changed();
    // The row picked may have moved, or gone into a closed folder.
    app_.ui->global<ObjectTree>().set_current(picked_.id == kNone ? -1 : rows_.row_of(picked_.kind, picked_.id));
}

void ContentTreeViewer::press(int key) {
    const auto& v = app_.ui->global<ObjectTree>();
    const int at = v.get_current();
    if (key == 8) return toggle(at);
    if (key < 0 || key > 7) return;
    const int page = static_cast<int>(v.get_list_height() / v.get_row_h()) - 1;
    const size_t before = rows_.rows().size();
    const int row = rows_.key(static_cast<cm::TreeKey>(key), at, page);
    if (rows_.rows().size() != before) model_->changed();
    if (row < 0) return;
    pick(row);
    scroll_to_row(row);
}

void ContentTreeViewer::scroll_to_row(int row) {
    const auto& v = app_.ui->global<ObjectTree>();
    const float h = v.get_list_height(), row_h = v.get_row_h(), top = static_cast<float>(row) * row_h;
    const float y = -(scroll_timer_.running() ? scroll_target_ : v.get_scroll_y());
    if (top < y) set_scroll(top, rows_.rows().size());
    else if (top + row_h > y + h) set_scroll(top + row_h - h, rows_.rows().size());
}

// As App::set_list_scroll: until the new rows are laid out the list clamps the offset to the
// old rows' range, so an offset found at one of those bounds is set again for a few frames.
void ContentTreeViewer::set_scroll(float y, size_t old_rows) {
    const auto& v = app_.ui->global<ObjectTree>();
    scroll_target_ = -std::max(0.0f, y);
    scroll_old_bottom_ = -std::max(0.0f, static_cast<float>(old_rows) * v.get_row_h() - v.get_list_height());
    scroll_ticks_ = 0;
    v.set_scroll_y(scroll_target_);
    scroll_timer_.start(slint::TimerMode::Repeated, milliseconds(16), [this] {
        const auto& t = app_.ui->global<ObjectTree>();
        const float now = t.get_scroll_y();
        const bool stale = now != scroll_target_ && (std::abs(now) < 0.5f || std::abs(now - scroll_old_bottom_) < 0.5f);
        if (++scroll_ticks_ > 12 || (now != scroll_target_ && !stale)) scroll_timer_.stop();
        else if (stale) t.set_scroll_y(scroll_target_);
    });
}

void ContentTreeViewer::show_detail() {
    const auto& v = app_.ui->global<ObjectTree>();
    const cm::ContentObjectStore* store = rows_.store();
    const bool has = store && picked_.id != kNone;
    detail_ = has ? cm::content_tree_detail(*store, picked_, cm::content_object_game_name) : cm::TreeDetail{};
    if (has && picked_.kind != cm::TreeRow::Folder && session_) {
        const auto& f = session_->state().fields;
        if (f && f->object == picked_.id) detail_.fields.insert(detail_.fields.end(), f->fields.begin(), f->fields.end());
        else session_->read_fields(picked_.id);
    }
    v.set_has_detail(has);
    v.set_detail_type(ss(detail_.type));
    v.set_detail_name(ss(detail_.name));
    v.set_detail_proven(detail_.proven);
    show_tooltip();
    std::vector<ObjectTreeField> fields;
    for (const cm::TreeField& f : detail_.fields) {
        ObjectTreeField it{};
        it.label = ss(f.label);
        it.value = ss(f.value);
        it.link = f.link.kind != cm::TreeLink::None;
        fields.push_back(it);
    }
    fields_->set_vector(std::move(fields));
    std::vector<ObjectTreeFile> files;
    for (const cm::TreeFile& f : detail_.files) {
        if (files.size() == kFilesListed) break;
        ObjectTreeFile it{};
        it.id = ss(std::to_string(f.file_id));
        it.name = ss(cm::viewer_name_of_file(f.file_id));
        it.note = ss(f.note);
        it.link = cm::base_of_file_id(f.file_id) != 0;
        files.push_back(it);
    }
    files_->set_vector(std::move(files));
    std::string title;
    if (has && picked_.kind != cm::TreeRow::Folder)
        title = detail_.files.empty() ? "It uses no files" : "Files it uses (" + number(detail_.files.size()) + ")";
    v.set_files_title(ss(title));
    v.set_files_note(ss(detail_.files.size() > kFilesListed ? "The first " + number(kFilesListed) + " are listed." : std::string()));
}

/// The card is the page's own while the page is on show; Game content has it else.
void ContentTreeViewer::show_tooltip() {
    if (!app_.tooltip || app_.view_kind != kViewKind) return;
    const cm::ContentObjectStore* store = rows_.store();
    if (store && picked_.id != kNone && picked_.kind != cm::TreeRow::Folder) app_.tooltip->show(this, store->type(picked_.id), store->id(picked_.id));
    else app_.tooltip->hide(this, true);
    if (!app_.wiki) return;
    cm::WikiThing thing;
    if (store && picked_.id != kNone && picked_.kind != cm::TreeRow::Folder)
        if (const auto id = store->data_id(picked_.id)) {
            const uint32_t type = store->type(picked_.id);
            if (const cm::WikiKind kind = cm::wiki_kind_of(type); kind != cm::WikiKind::None)
                thing = {kind, *id, cm::content_object_game_name(type, *id)};
        }
    app_.wiki->pick(thing);
}

void ContentTreeViewer::go_to(cm::TreeRow::Kind kind, uint32_t id) {
    const cm::ContentObjectStore* store = rows_.store();
    if (!store) return;
    if (kind != cm::TreeRow::Folder) kind = store->top(id) == kNone ? cm::TreeRow::Object : cm::TreeRow::Part;
    const size_t old_rows = rows_.rows().size();
    const int row = rows_.reveal(kind, id);
    if (row < 0) {
        wanted_ = {id, 0, kind};
        filter_.files.clear();
        set_filter("", "", cm::TreeShow::All);
        return;
    }
    if (rows_.rows().size() != old_rows) model_->changed();
    select(kind, id, row);
    scroll_to_row(row);
}

void ContentTreeViewer::open_field(int i) {
    if (i < 0 || static_cast<size_t>(i) >= detail_.fields.size()) return;
    const cm::TreeLink link = detail_.fields[static_cast<size_t>(i)].link;
    if (link.kind == cm::TreeLink::Object) go_to(cm::TreeRow::Object, link.id);
    else if (link.kind == cm::TreeLink::Folder) go_to(cm::TreeRow::Folder, link.id);
    else if (link.kind == cm::TreeLink::File) open_base_later(cm::base_of_file_id(link.id));
}

void ContentTreeViewer::open_file(int i) {
    if (i < 0 || static_cast<size_t>(i) >= detail_.files.size()) return;
    open_base_later(cm::base_of_file_id(detail_.files[static_cast<size_t>(i)].file_id));
}

void ContentTreeViewer::open_base_later(uint32_t base) {
    if (!base) return;
    // From the event loop, not the click: opening an entry changes the page that was clicked.
    const std::weak_ptr<bool> alive = alive_;
    slint::invoke_from_event_loop([this, alive, base, archive = archive_] {
        if (!alive.expired() && archive == cm::archive_generation()) app_.open_base(base);
    });
}

} // namespace castlemist::shell
