/// @file
/// @brief The shell's Game Content viewer (shell_content.h).

#include "shell_content.h"

#include "shell_app.h"
#include "tooltip_card.h"
#include "wiki_hook.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/format/content_schema.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_portal.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string_view>

namespace castlemist::shell {
namespace {

using std::chrono::milliseconds;

constexpr float kTypeRow = 28, kObjectRow = 42;   // ui/content.slint
constexpr size_t kRowsOnScreen = 80;              // more rows than any window shows at once
/// How long after the last look the packs stay in memory (well over half a gigabyte).
constexpr milliseconds kKeep = std::chrono::minutes(2);
constexpr size_t kLooseStep = SIZE_MAX;           // a file from disk is no step of the window's history

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }
std::string number(size_t n) { return cm::portal_number(static_cast<int64_t>(n)); }
std::string type_text(uint32_t type) { return cm::content_type_label(type).text; }
bool real_name(const cm::ContentTitle& t) {
    return t.from == cm::ContentTitle::From::Game || t.from == cm::ContentTitle::From::Map;
}

} // namespace

class ContentObjectModel final : public slint::Model<ContentObjectItem> {
public:
    explicit ContentObjectModel(const ContentViewer& v) : v_(v) {}
    size_t row_count() const override { return v_.objects_ ? v_.objects_->size() : 0; }
    std::optional<ContentObjectItem> row_data(size_t i) const override {
        if (i >= row_count()) return std::nullopt;
        return v_.object_item(i);
    }
    void changed() { notify_reset(); }
    void redraw(size_t from, size_t n) {
        for (size_t i = from; i < std::min(from + n, row_count()); ++i) notify_row_changed(i);
    }

private:
    const ContentViewer& v_;
};

class ContentFieldModel final : public slint::Model<ContentFieldItem> {
public:
    explicit ContentFieldModel(const ContentViewer& v) : v_(v) {}
    size_t row_count() const override { return v_.fields_.size(); }
    std::optional<ContentFieldItem> row_data(size_t i) const override {
        if (i >= row_count()) return std::nullopt;
        return v_.field_item(i);
    }
    void changed() { notify_reset(); }
    void redraw(size_t i) { notify_row_changed(i); }
    void redraw_links() {
        for (size_t i = 0; i < row_count(); ++i)
            if (v_.fields_[i].link) notify_row_changed(i);
    }

private:
    const ContentViewer& v_;
};

ContentViewer::ContentViewer(App& app)
    : app_(app), object_model_(std::make_shared<ContentObjectModel>(*this)),
      field_model_(std::make_shared<ContentFieldModel>(*this)) {
    const auto& v = app_.ui->global<ContentView>();
    v.set_types(type_items_);
    v.set_objects(object_model_);
    v.set_fields(field_model_);
    v.on_type_clicked([this](int row) { click_type(row); });
    v.on_object_clicked([this](int row) { click_object(row); });
    v.on_field_clicked([this](int row) { click_field(row); });
    v.on_field_open([this](int row) {
        // A followed link and an opened file both take away the row that was clicked:
        // from the event loop, not from inside its own handler.
        const std::weak_ptr<bool> alive = alive_;
        slint::invoke_from_event_loop([this, alive, row] {
            if (!alive.expired()) open_field(row);
        });
    });
    v.on_scope_toggled([this] { toggle_scope(); });
    v.on_sort_toggled([this] { toggle_sort(); });
    v.on_search_edited([this](slint::SharedString t) { edit_search(str(t)); });
    v.on_copy_picked([this] { copy_picked(); });
}

ContentViewer::~ContentViewer() { shutdown(); }

void ContentViewer::shutdown() {
    alive_.reset();
    open_ = false;
    for (slint::Timer* t : {&search_timer_, &scroll_timer_, &free_timer_}) t->stop();
    if (session_) session_->cancel();
    session_.reset();
    for (std::thread& t : closing_)
        if (t.joinable()) t.join();
    closing_.clear();
}

// --------------------------------------------------------------- session --

void ContentViewer::retire() {
    if (!session_) return;
    session_->cancel();
    // A worker may be inside a pack, and freeing a million objects takes a while.
    closing_.emplace_back([s = std::move(session_), db = std::move(db_), list = std::move(objects_)]() mutable {
        s.reset();
        list.reset();
        db.reset();
    });
    session_.reset();
    db_.reset();
    objects_.reset();
    db_seen_ = list_seen_ = text_seen_ = 0;
    types_.clear();
    fields_.clear();
    type_items_->set_vector({});
    object_model_->changed();
    field_model_->changed();
}

void ContentViewer::ensure_session(uint32_t base) {
    const uint64_t archive = cm::archive_generation();
    std::unique_ptr<cm::ContentSource> source;
    if (session_ && archive == session_archive_ && base) {
        const bool has = std::find(session_bases_.begin(), session_bases_.end(), base) != session_bases_.end();
        if (has && session_listed_) return;
        source = cm::content_dat_source(base);
        // Without an index before: read again only when one gives every pack now.
        if (has && !(source && source->all_listed)) return;
    } else {
        source = cm::content_dat_source(base);
    }
    std::vector<uint32_t> bases;
    if (source)
        for (const auto& s : source->slots)
            if (s.base_id) bases.push_back(s.base_id);
    // A place names a pack by its slot: kept only while the slots are the same.
    if (archive != session_archive_ || bases != session_bases_) history_ = {};
    retire();
    session_archive_ = archive;
    session_bases_ = std::move(bases);
    session_listed_ = source && source->all_listed;

    cm::ContentSession::Env env;
    const std::weak_ptr<bool> alive = alive_;
    env.post = [alive](std::function<void()> f) {
        slint::invoke_from_event_loop([alive, f = std::move(f)] {
            if (!alive.expired()) f();
        });
    };
    env.changed = [this] { sync(); };
    env.names = [](uint32_t type, uint32_t id) { return cm::content_game_name(type, id, false); };
    session_ = std::make_unique<cm::ContentSession>(std::move(env));
    session_->load(std::move(source), base);
}

bool ContentViewer::settled() const {
    return !session_ || (session_->idle() && !session_->state().listing && (!db_ || db_->complete));
}

int ContentViewer::own_pack() const { return db_ ? db_->pack_of_base(base_) : -1; }

// ----------------------------------------------------------------- entry --

void ContentViewer::entry_opened() {
    if (!open_) return;
    save_place();
    search_timer_.stop();
    scroll_timer_.stop();
    history_.leave();
    open_ = false;
    if (app_.tooltip) app_.tooltip->hide(this);
    free_timer_.start(slint::TimerMode::SingleShot, kKeep, [this] {
        if (!open_) retire();
    });
}

void ContentViewer::entry_applied(uint32_t base, int kind) {
    if (kind != 65) {
        if (!open_) return;
        entry_opened();
        app_.update_history_buttons();
        return;
    }
    if (open_) save_place();
    free_timer_.stop();
    // A file from disk is new each time: the last one's slot held other bytes.
    if (!base) history_.cut(kLooseStep);
    ensure_session(base);
    base_ = base;
    open_ = true;
    fresh_ = !history_.enter(base ? app_.history.at() : kLooseStep, base);
    reveal_ = false;
    show_place();
    app_.update_history_buttons();
}

void ContentViewer::index_changed() {
    if (open_ && base_ && !session_listed_) entry_applied(base_, 65);
}

// ----------------------------------------------------------------- place --

void ContentViewer::save_place() {
    if (!open_) return;
    const auto& v = app_.ui->global<ContentView>();
    cm::ContentPlace& p = history_.place();
    p.step = v.get_step();
    if (restoring_) return;   // the lists are still short: what was asked for holds
    p.field = v.get_current_field();
    p.type_y = v.get_type_y();
    p.list_y = v.get_list_y();
    p.field_y = v.get_field_y();
}

void ContentViewer::show_place() {
    const auto& v = app_.ui->global<ContentView>();
    const cm::ContentPlace& p = history_.place();
    search_timer_.stop();
    v.set_search(ss(p.query.text));
    v.set_by_name(p.query.by_name);
    v.set_step(p.step);
    v.set_status("");
    restoring_ = true;
    db_seen_ = 0;   // sync() builds everything again from the place
    sync();
}

bool ContentViewer::step(int by) {
    if (!can_step(by)) return false;
    save_place();
    history_.step(by);
    reveal_ = false;
    show_place();
    app_.update_history_buttons();
    return true;
}

// A ListView learns its new height when it next lays its rows out, and until then it
// clamps the offset to the old rows' range (App::set_list_scroll): the offsets are set
// again for the few frames that takes.
void ContentViewer::set_scrolls(bool types, bool list, bool fields) {
    const auto put = [this] {
        const auto& v = app_.ui->global<ContentView>();
        const cm::ContentPlace& p = history_.place();
        if (scroll_types_ && v.get_type_y() != p.type_y) v.set_type_y(p.type_y);
        if (scroll_list_ && v.get_list_y() != p.list_y) v.set_list_y(p.list_y);
        if (scroll_fields_ && v.get_field_y() != p.field_y) v.set_field_y(p.field_y);
    };
    const bool running = scroll_timer_.running();
    scroll_types_ = types || (running && scroll_types_);
    scroll_list_ = list || (running && scroll_list_);
    scroll_fields_ = fields || (running && scroll_fields_);
    scroll_ticks_ = 0;
    put();
    scroll_timer_.start(slint::TimerMode::Repeated, milliseconds(16), [this, put] {
        put();
        if (++scroll_ticks_ < 5) return;
        scroll_timer_.stop();
        // Later snapshots only add to what this place shows, so it stands from here on.
        const bool waits = history_.place().object.ok() && db_ && !db_->object(history_.place().object) && !db_->complete;
        if (session_ && !session_->state().listing && !waits) restoring_ = false;
    });
}

// ------------------------------------------------------------------ sync --

void ContentViewer::sync() {
    if (!open_ || !session_) return;
    const cm::ContentState& s = session_->state();
    const auto& v = app_.ui->global<ContentView>();
    v.set_progress(ss(s.progress));
    v.set_error(ss(s.error));
    if (!s.db) {
        v.set_ready(false);
        return;
    }
    if (s.db_serial != db_seen_) {
        if (!restoring_) save_place();   // the rows are made again: the view stays where it is
        db_seen_ = s.db_serial;
        db_ = s.db;
        if (fresh_) {
            fresh_ = false;
            // This entry's own file first; every file when it did not read.
            const int own = own_pack();
            history_.place().query.pack =
                own >= 0 && db_->states[static_cast<size_t>(own)] == cm::ContentDb::State::Read ? own : -1;
        }
        rebuild_types();
        run_list();
        show_object();
        set_scrolls(true, false, true);
    }
    if (s.list_serial != list_seen_ && !s.listing) {
        list_seen_ = s.list_serial;
        push_objects();
    }
    if (s.text_serial != text_seen_) {
        text_seen_ = s.text_serial;
        if (s.texts) {
            // Texts that did not read stay "…"; asking for them again would never end.
            cm::put_content_texts(fields_, *s.texts);
            for (size_t i = 0; i < fields_.size(); ++i)
                if (fields_[i].text || fields_[i].label_text) field_model_->redraw(i);
            push_picked();
        }
    }
    push_list_head();
    v.set_ready(true);
}

void ContentViewer::rebuild_types() {
    const auto& v = app_.ui->global<ContentView>();
    const cm::ContentQuery& q = history_.place().query;
    types_ = cm::content_type_rows(*db_, q.pack);
    std::vector<ContentTypeItem> items;
    int row = -1;
    for (size_t i = 0; i < types_.size(); ++i) {
        ContentTypeItem it{};
        it.label = ss(types_[i].name.text);
        it.count = ss(number(types_[i].count));
        it.known = types_[i].name.known;
        it.note = types_[i].name.known && !types_[i].name.proven ? "name not checked" : "";
        items.push_back(it);
        if (types_[i].type == q.type) row = static_cast<int>(i);
    }
    type_items_->set_vector(std::move(items));
    v.set_current_type(row);
    v.set_scope_choice(db_->packs.size() > 1);
    v.set_scope_all(q.pack < 0);
    v.set_scope_label(q.pack < 0 ? "All files" : "This file");
    if (reveal_ && row >= 0) {
        float& y = history_.place().type_y;
        const float top = static_cast<float>(row) * kTypeRow;
        if (top < -y || top > -y + 10 * kTypeRow) y = -std::max(0.0f, top - 4 * kTypeRow);
    }
}

void ContentViewer::run_list() {
    session_->list(history_.place().query);
    push_list_head();
}

void ContentViewer::push_list_head() {
    const auto& v = app_.ui->global<ContentView>();
    const cm::ContentQuery& q = history_.place().query;
    const bool listing = session_->state().listing;
    v.set_list_title(ss(q.type < 0 ? std::string("All types") : type_text(static_cast<uint32_t>(q.type))));
    v.set_list_count(ss(listing ? std::string("Listing…")
                                : number(objects_ ? objects_->size() : 0) + (q.text.empty() ? "" : " found")));
    v.set_list_empty(ss(listing          ? ""
                        : q.text.empty() ? "No objects here."
                                         : "Nothing found. A game name is found only after Castlemist has looked it up."));
}

void ContentViewer::push_objects() {
    const auto& v = app_.ui->global<ContentView>();
    if (!restoring_) save_place();
    const auto next = session_->state().objects;
    cm::ContentPlace& p = history_.place();
    const bool same = next && objects_ && listed_type_ == p.query.type && *next == *objects_;
    objects_ = next;
    listed_type_ = p.query.type;
    if (!same) object_model_->changed();
    int row = -1;
    if (p.object.ok() && objects_) {
        const auto it = std::find(objects_->begin(), objects_->end(), p.object);
        if (it != objects_->end()) row = static_cast<int>(it - objects_->begin());
    }
    v.set_current_object(row);
    if (reveal_ && row >= 0) {
        reveal_ = false;
        p.list_y = -std::max(0.0f, static_cast<float>(row - 3) * kObjectRow);
    }
    set_scrolls(false, true, false);
}

// ---------------------------------------------------------------- object --

cm::ContentTitle ContentViewer::title_of(const cm::ContentKey& k) const {
    return cm::content_title(*db_, k, [](uint32_t type, uint32_t id) { return cm::content_game_name(type, id, true); });
}

ContentObjectItem ContentViewer::object_item(size_t i) const {
    ContentObjectItem it{};
    const cm::ContentKey k = (*objects_)[i];
    const castlemist::cntc::Object* o = db_ ? db_->object(k) : nullptr;
    if (!o) return it;
    const cm::ContentTitle t = title_of(k);
    it.title = ss(t.text);
    it.game_name = real_name(t);
    const std::string note = cm::content_object_note(*db_, k);
    it.note = ss(listed_type_ < 0 ? type_text(o->type) + " · " + note : note);
    return it;
}

ContentFieldItem ContentViewer::field_item(size_t i) const {
    using Kind = cm::ContentFieldRow::Kind;
    const cm::ContentFieldRow& r = fields_[i];
    ContentFieldItem it{};
    it.kind = static_cast<int>(r.kind);
    it.label = ss(r.proven ? r.label : r.label + " (?)");
    it.value = ss(r.value);
    it.link = r.link;
    std::string note = r.note;
    if (r.kind == Kind::File && r.file_id) {
        const uint32_t base = cm::base_of_file_id(r.file_id);
        if (!base) {
            it.link = false;
            note = "Not in this Gw2.dat";
        } else {
            note = cm::viewer_name_of_file(r.file_id);
            if (app_.cat) {
                const auto at = app_.cat->row_of_base.find(base);
                if (at != app_.cat->row_of_base.end()) {
                    it.badge = ss(app_.cat->labels[app_.cat->label[at->second]]);
                    it.badge_cat = app_.cat->leaf_tone[app_.cat->leaf[at->second]];
                }
            }
        }
    } else if (r.kind == Kind::Object && r.target.ok() && db_) {
        if (const castlemist::cntc::Object* o = db_->object(r.target)) {
            it.value = ss(title_of(r.target).text);
            const std::string what = type_text(o->type) + " · ID " + r.value;
            note = note.empty() ? what : what + " · " + note;
        }
    }
    if (!r.proven) note = note.empty() ? "Label not checked" : note + " · label not checked";
    it.note = ss(note);
    return it;
}

void ContentViewer::push_title() {
    const auto& v = app_.ui->global<ContentView>();
    const cm::ContentKey k = history_.place().object;
    const castlemist::cntc::Object* o = db_ && k.ok() ? db_->object(k) : nullptr;
    if (app_.wiki) {
        cm::WikiThing thing;
        if (o) {
            const cm::ContentId id = cm::content_id(*db_, k);
            if (const cm::WikiKind kind = cm::wiki_kind_of(o->type); id.data && kind != cm::WikiKind::None)
                thing = {kind, id.value, cm::content_game_name(o->type, id.value, true).value_or(std::string())};
        }
        app_.wiki->pick(thing);
    }
    v.set_has_object(o != nullptr);
    if (!o) return;
    const cm::ContentTitle t = title_of(k);
    v.set_title(ss(t.text));
    v.set_title_game_name(real_name(t));
    v.set_subtitle(ss(type_text(o->type) + " · " + cm::content_object_note(*db_, k)));
}

void ContentViewer::show_object() {
    const auto& v = app_.ui->global<ContentView>();
    const cm::ContentPlace& p = history_.place();
    const castlemist::cntc::Object* o = db_ && p.object.ok() ? db_->object(p.object) : nullptr;
    fields_ = o ? cm::content_field_rows(*db_, p.object) : std::vector<cm::ContentFieldRow>{};
    static const cm::ContentTexts kNoTexts;
    const auto texts = session_ ? session_->state().texts : nullptr;
    if (auto ids = cm::put_content_texts(fields_, texts ? *texts : kNoTexts); !ids.empty()) session_->texts(std::move(ids));
    field_model_->changed();
    push_title();
    if (app_.tooltip) {
        if (o) app_.tooltip->show(this, o->type, {db_->pack(p.object.pack)->file_id, p.object.begin});
        else app_.tooltip->hide(this, true);
    }
    v.set_current_field(p.field < static_cast<int>(fields_.size()) ? p.field : -1);
    push_picked();
    // The Details panel's "Game content" follows, for the entry it is about.
    if (o && p.object.pack == own_pack())
        cm::content_pick_for_info(o->type, db_->pack(p.object.pack)->u32(*o, castlemist::cschema::CONTENT_UID_OFFSET));
    else
        cm::content_pick_for_info(0, 0);
}

void ContentViewer::push_picked() {
    const auto& v = app_.ui->global<ContentView>();
    const int row = v.get_current_field();
    std::string t;
    if (row >= 0 && static_cast<size_t>(row) < fields_.size()) {
        const ContentFieldItem it = field_item(static_cast<size_t>(row));
        if (it.kind != 0) {
            t = str(it.label) + ": " + str(it.value);
            if (!it.badge.empty()) t += " · " + str(it.badge);
            if (!it.note.empty()) t += " · " + str(it.note);
        }
    }
    v.set_picked(ss(t));
}

void ContentViewer::names_changed() {
    if (!open_ || !db_) return;
    const float y = -app_.ui->global<ContentView>().get_list_y();
    object_model_->redraw(y > 0 ? static_cast<size_t>(y / kObjectRow) : 0, kRowsOnScreen);
    field_model_->redraw_links();
    push_title();
}

// ---------------------------------------------------------------- clicks --

void ContentViewer::click_type(int row) {
    if (!open_ || !db_ || row < 0 || static_cast<size_t>(row) >= types_.size()) return;
    const int type = types_[static_cast<size_t>(row)].type;
    cm::ContentPlace& p = history_.place();
    if (p.query.type == type) return;
    save_place();
    restoring_ = reveal_ = false;
    p.query.type = type;
    p.object = {};
    p.list_y = p.field_y = 0;
    p.field = -1;
    app_.ui->global<ContentView>().set_status("");
    run_list();
    show_object();
    set_scrolls(false, true, true);
}

void ContentViewer::click_object(int row) {
    if (!open_ || !objects_ || row < 0 || static_cast<size_t>(row) >= objects_->size()) return;
    cm::ContentPlace& p = history_.place();
    const cm::ContentKey k = (*objects_)[static_cast<size_t>(row)];
    if (p.object == k) return;
    save_place();
    restoring_ = reveal_ = false;
    p.object = k;
    p.field_y = 0;
    p.field = -1;
    app_.ui->global<ContentView>().set_status("");
    show_object();
    set_scrolls(false, false, true);
}

void ContentViewer::click_field(int row) {
    if (!open_) return;
    history_.place().field = row;
    app_.ui->global<ContentView>().set_status("");
    push_picked();
}

void ContentViewer::open_field(int row) {
    if (!open_ || !db_ || row < 0 || static_cast<size_t>(row) >= fields_.size()) return;
    const cm::ContentFieldRow r = fields_[static_cast<size_t>(row)];
    if (!r.link) return;
    click_field(row);
    if (r.kind == cm::ContentFieldRow::Kind::Object) {
        go_to(r.target);
        return;
    }
    const uint32_t base = cm::base_of_file_id(r.file_id);
    if (!base) {
        app_.ui->global<ContentView>().set_status(ss("File " + std::to_string(r.file_id) + " is not in this Gw2.dat."));
        return;
    }
    // As a click in the main list: the file becomes the entry on show, in its own viewer.
    // The place here is kept by entry_opened(), and Back brings it up again.
    app_.open_base(base);
}

void ContentViewer::go_to(const cm::ContentKey& k) {
    const castlemist::cntc::Object* o = db_ ? db_->object(k) : nullptr;
    if (!open_ || !o) return;
    save_place();
    const cm::ContentPlace from = history_.place();
    cm::ContentPlace next;
    next.query = from.query;
    next.query.text.clear();
    next.query.type = static_cast<int>(o->type);
    if (next.query.pack != k.pack) next.query.pack = -1;   // the target is in another file
    next.object = k;
    next.type_y = from.type_y;
    next.step = 2;
    history_.follow(std::move(next));
    // A new step: what Forward led to is gone, as when another entry is opened.
    if (base_ && app_.history.cut_forward()) history_.cut(app_.history.at() + 1);
    reveal_ = true;
    show_place();
    app_.update_history_buttons();
}

void ContentViewer::toggle_scope() {
    if (!open_ || !db_) return;
    cm::ContentPlace& p = history_.place();
    const int own = own_pack();
    if (p.query.pack < 0 && own < 0) return;
    save_place();
    if (p.query.pack < 0) {
        p.query.pack = own;
        const auto rows = cm::content_type_rows(*db_, own);
        if (std::none_of(rows.begin(), rows.end(), [&](const auto& r) { return r.type == p.query.type; })) p.query.type = -1;
    } else {
        p.query.pack = -1;
    }
    p.list_y = 0;
    restoring_ = reveal_ = true;   // the picked type and object are at other rows now
    rebuild_types();
    run_list();
    set_scrolls(true, false, false);
}

void ContentViewer::toggle_sort() {
    if (!open_ || !db_) return;
    save_place();
    cm::ContentPlace& p = history_.place();
    p.query.by_name = !p.query.by_name;
    p.list_y = 0;
    app_.ui->global<ContentView>().set_by_name(p.query.by_name);
    run_list();
    set_scrolls(false, true, false);
}

void ContentViewer::edit_search(const std::string& text) {
    if (!open_) return;
    history_.place().query.text = text;
    search_timer_.start(slint::TimerMode::SingleShot, milliseconds(150), [this] {
        if (!open_ || !db_) return;
        save_place();
        history_.place().list_y = 0;
        run_list();
        set_scrolls(false, true, false);
    });
}

void ContentViewer::copy_picked() {
    const std::string t = str(app_.ui->global<ContentView>().get_picked());
    if (!t.empty()) copy_text(app_.top, to_wide(t));
}

} // namespace castlemist::shell
