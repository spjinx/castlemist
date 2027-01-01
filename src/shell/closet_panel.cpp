#include "closet_panel.h"

#include "drawn_side.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/core/write_atomic.h"
#include "castlemist/ui/char_wardrobe_link.h"
#include "castlemist/ui/shell_tools.h"
#include "castlemist/ui/shell_windows.h"

#include <commdlg.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <optional>
#include <utility>

namespace castlemist::shell {
namespace {

namespace ce = castlemist::ui::char_editor;
namespace cm = castlemist::ui::shell;
using castlemist::character::ClosetLook;
using castlemist::character::ClosetStore;
using castlemist::ui::CharacterView;
using std::chrono::milliseconds;

constexpr float kNamesHeight = 26.0f;   // over the two views, as in tools.slint
constexpr const char* kOnShow = "The look on show";

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

slint::Image to_image(const ce::ClosetPictures::Picture& p) {
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(p.w), static_cast<uint32_t>(p.h));
    std::memcpy(buf.begin(), p.px.data(), std::min(p.px.size(), static_cast<size_t>(p.w) * static_cast<size_t>(p.h) * 4));
    return slint::Image(buf);
}

// "30 Dec", with its year when that is not this one.
std::string day_of(int64_t when) {
    const std::time_t t = static_cast<std::time_t>(when), now = std::time(nullptr);
    std::tm at{}, today{};
    if (!when || localtime_s(&at, &t) != 0 || localtime_s(&today, &now) != 0) return {};
    char b[32];
    std::strftime(b, sizeof b, at.tm_year == today.tm_year ? "%d %b" : "%d %b %Y", &at);
    return b[0] == '0' ? b + 1 : b;
}

std::string counted(size_t n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); }

} // namespace

ClosetPanel::ClosetPanel(const slint::ComponentHandle<cmtools::CharEditorWindow>& ui, ClosetHost host)
    : ui_(ui), host_(std::move(host)), store_(castlemist::character::default_closet_file()),
      pictures_(std::make_unique<ce::ClosetPictures>(host_.top, *host_.dat)) {
    pictures_->on_picture = [this](const std::string& id) {
        const auto at = std::find(found_.begin(), found_.end(), id);
        const auto first = static_cast<size_t>(std::max(0, ui_->global<cmtools::Closet>().get_first()));
        const auto row = static_cast<size_t>(at - found_.begin());
        if (at != found_.end() && row >= first && row - first < cells_->row_count()) cells_->set_row_data(row - first, cell(row));
    };
    const auto& c = ui_->global<cmtools::Closet>();
    c.set_cells(cells_);
    c.set_lines(lines_);
    c.set_comparing(false);
    c.set_naming(0);
    wire();
    load();
}

ClosetPanel::~ClosetPanel() {
    *alive_ = false;
    ui_->global<cmtools::Closet>().set_comparing(false);
}

bool ClosetPanel::live() const { return host_.tool->live() && !host_.tool->building(); }

// A Slint callback never does the work itself: the list it came from can be filled anew by it.
void ClosetPanel::later(std::function<void()> fn) {
    slint::invoke_from_event_loop([weak = std::weak_ptr<bool>(alive_), fn = std::move(fn)] {
        if (const auto alive = weak.lock(); alive && *alive) fn();
    });
}

// Skins are numbers until the game's item data is read. Without an index that never comes: a look whose
// models are known goes on all the same, unless it is @p needed.
void ClosetPanel::when_ready(std::function<void()> fn, bool needed) {
    if (ce::wardrobe_links_ready()) return fn();
    if (const std::string missing = ce::want_wardrobe_links(host_.top); !missing.empty()) {
        if (!needed) return fn();
        return host_.say("This needs the index of your game files. " + castlemist::ui::shell::menu_place("tools.setup") + " builds it.");
    }
    host_.say("Reading the game's item data. It goes on right after.");
    waiting_ = true;
    wait_timer_.start(slint::TimerMode::Repeated, milliseconds(200), [this, fn = std::move(fn)] {
        if (!waiting_ || !ce::wardrobe_links_ready()) return;
        waiting_ = false;
        later([this, fn] {
            if (!waiting_) wait_timer_.stop();   // else another was asked for since
            fn();
        });
    });
}

void ClosetPanel::wire() {
    const auto& c = ui_->global<cmtools::Closet>();
    const auto on = [this](void (ClosetPanel::*member)()) { return [this, member] { later([this, member] { (this->*member)(); }); }; };
    c.on_save_asked(on(&ClosetPanel::ask_name));
    c.on_rename_asked([this] {
        later([this] {
            if (!current()) return;
            const auto& g = ui_->global<cmtools::Closet>();
            g.set_name(ss(current()->name));
            g.set_naming(2);
        });
    });
    c.on_name_given([this](slint::SharedString name) { later([this, name = str(name)] { name_given(name); }); });
    c.on_open_file(on(&ClosetPanel::open_file));
    c.on_save_file(on(&ClosetPanel::save_file));
    c.on_delete_asked(on(&ClosetPanel::ask_delete));
    c.on_wear(on(&ClosetPanel::wear));
    c.on_clothes(on(&ClosetPanel::clothes));
    c.on_compare(on(&ClosetPanel::compare));
    c.on_compare_done(on(&ClosetPanel::stop));
    c.on_searched([this](slint::SharedString) {
        search_timer_.start(slint::TimerMode::SingleShot, milliseconds(120), [this] {
            const auto& g = ui_->global<cmtools::Closet>();
            g.set_to_top(g.get_to_top() + 1);
            list();
        });
    });
    c.on_picked([this](int at) {
        later([this, at] {
            if (at >= 0 && static_cast<size_t>(at) < found_.size()) select(found_[static_cast<size_t>(at)]);
        });
    });
    c.on_cells_moved([this] { later([this] { fill(); }); });
    c.on_pick_left([this](float x, float y) { later([this, x, y] { menu(true, x, y); }); });
    c.on_pick_right([this](float x, float y) { later([this, x, y] { menu(false, x, y); }); });
}

// ---- the list ----

void ClosetPanel::load() {
    load_error_.clear();
    store_.load(load_error_);
    list();
}

void ClosetPanel::list() {
    const auto& c = ui_->global<cmtools::Closet>();
    found_.clear();
    for (const size_t i : ce::find_in_closet(store_.looks(), str(c.get_query()))) found_.push_back(store_.looks()[i].id);
    if (!current()) current_.clear();
    std::string note = load_error_;
    if (store_.unreadable())
        note += (note.empty() ? "" : " ") + counted(store_.unreadable(), "look", "looks") + " could not be read. " +
                (store_.unreadable() == 1 ? "It stays" : "They stay") + " in the file.";
    c.set_note(ss(note));
    c.set_empty_text(ss(!store_.looks().empty() ? "No look with that name." : "Nothing in the closet yet. Dress a character and press Save this look."));
    c.set_count(static_cast<int>(found_.size()));
    fill();
    select(current_);
}

cmtools::ClosetCell ClosetPanel::cell(size_t at) {
    cmtools::ClosetCell out{};
    out.at = static_cast<int>(at);
    const ClosetLook* look = store_.find(found_[at]);
    if (!look) return out;
    out.name = ss(look->name);
    out.detail = ss(ce::race_label(look->race_key()));
    out.when = ss(day_of(look->saved));
    if (!ce::wardrobe_links_ready()) {   // an outfit's pieces are not known yet
        out.state = ce::want_wardrobe_links(host_.top).empty() ? 0 : 2;
        if (!out.state && !fill_timer_.running())
            fill_timer_.start(slint::TimerMode::Repeated, milliseconds(300), [this] {
                if (!ce::wardrobe_links_ready()) return;
                later([this] {
                    fill_timer_.stop();
                    fill();
                });
            });
    } else if (const auto* p = pictures_->get(*look, store_.picture(look->id), host_.tool->editor().composite_file())) {
        out.state = p->px.empty() ? 2 : 1;
        if (out.state == 1) {
            const float high = ui_->global<cmtools::Closet>().get_picture_h();
            out.picture = fitted_image(ui_, high, high, p->w, p->h, p->px);
        }
    }
    return out;
}

// The cells on show; the others do not exist.
void ClosetPanel::fill() {
    const auto& c = ui_->global<cmtools::Closet>();
    const size_t first = std::min(found_.size(), static_cast<size_t>(std::max(0, c.get_first())));
    const size_t n = std::min(found_.size() - first, static_cast<size_t>(std::max(0, c.get_shown())));
    while (cells_->row_count() > n) cells_->erase(cells_->row_count() - 1);
    for (size_t i = 0; i < n; ++i) {
        if (i < cells_->row_count()) cells_->set_row_data(i, cell(first + i));
        else cells_->push_back(cell(first + i));
    }
}

void ClosetPanel::select(const std::string& id) {
    const auto& c = ui_->global<cmtools::Closet>();
    if (id != current_ && c.get_naming() == 2) c.set_naming(0);   // it was the other one's name
    current_ = id;
    const auto at = std::find(found_.begin(), found_.end(), id);
    c.set_current(at == found_.end() ? -1 : static_cast<int>(at - found_.begin()));
}

// A new look is the newest: at the top, and picked.
void ClosetPanel::show_added(const std::string& id) {
    load_error_.clear();
    const auto& c = ui_->global<cmtools::Closet>();
    c.set_naming(0);
    c.set_query("");
    c.set_to_top(c.get_to_top() + 1);
    current_ = id;
    list();
}

bool ClosetPanel::pick(const std::string& name) {
    for (const ClosetLook& l : store_.looks())
        if (l.name == name) return select(l.id), true;
    return false;
}

// ---- saving, names, files ----

void ClosetPanel::ask_name() {
    const auto look = live() ? ce::closet_look_on_show(host_.tool->editor()) : std::nullopt;
    if (!look) return host_.say("Build a character first.");
    const auto& c = ui_->global<cmtools::Closet>();
    c.set_name(ss(ce::closet_name_for(*look, store_.looks())));
    c.set_naming(1);
}

void ClosetPanel::save_as(const std::string& name) {
    std::optional<ClosetLook> look = live() ? ce::closet_look_on_show(host_.tool->editor()) : std::nullopt;
    if (!look) return host_.say("Build a character first.");
    look->name = name;
    std::string error;
    if (!store_.add(*look, error)) {
        load();
        return host_.say(error);
    }
    show_added(look->id);
    host_.say("Saved \"" + look->name + "\" in the closet.");
}

void ClosetPanel::name_given(const std::string& name) {
    const auto& c = ui_->global<cmtools::Closet>();
    if (castlemist::character::closet_name(name).empty()) return host_.say("Type a name.");
    if (c.get_naming() == 1) return save_as(name);
    if (c.get_naming() != 2 || !current()) return;
    std::string error;
    const bool ok = store_.rename(current_, name, error);
    if (ok) c.set_naming(0);
    list();
    host_.say(ok ? std::string("Renamed.") : error);
}

void ClosetPanel::ask_delete() {
    if (!current()) return;
    const std::string id = current_, name = current()->name;
    const std::weak_ptr<bool> alive = alive_;
    const int answer = MessageBoxW(host_.top, to_wide("Delete \"" + name + "\" from the closet?").c_str(), L"Closet", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
    if (const auto still = alive.lock(); !still || !*still || answer != IDYES) return;
    std::string error;
    const bool ok = store_.remove(id, error);
    list();
    host_.say(ok ? "Deleted \"" + name + "\"." : error);
}

void ClosetPanel::save_file() {
    if (!current()) return;
    const std::string id = current_, name = current()->name;
    const std::weak_ptr<bool> alive = alive_;
    const auto path = cm::pick_save_file(host_.top, L"Save the look", L"Castlemist look (*.json)\0*.json\0", L"json", cm::file_safe_name(to_wide(name)));
    if (const auto still = alive.lock(); !still || !*still || !path) return;
    const std::string text = store_.file_text(id);
    if (text.empty()) return host_.say("That look is not in the closet any more.");
    std::string error;
    const bool ok = castlemist::core::write_atomic(std::filesystem::path(*path), text, error);
    host_.say(ok ? "Saved \"" + name + "\" as a file. A friend can add it with Open file." : "The file was not saved: " + error);
}

void ClosetPanel::open_file() {
    wchar_t path[2048] = L"";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = host_.top;
    ofn.lpstrTitle = L"Open a look";
    ofn.lpstrFilter = L"Castlemist look (*.json)\0*.json\0All files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = 2048;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
    const std::weak_ptr<bool> alive = alive_;
    const bool picked = GetOpenFileNameW(&ofn) != 0;
    if (const auto still = alive.lock(); !still || !*still || !picked) return;
    std::string error, id;
    const std::string text = ClosetStore::read_look_file(path, error);
    if (text.empty() || !store_.add_file_text(text, id, error)) {
        load();
        return host_.say(error);
    }
    show_added(id);
    host_.say("Added \"" + name_of(id) + "\" to the closet. Press Wear to see it.");
}

// ---- on the character ----

void ClosetPanel::wear() {
    if (!current()) return;
    ui_->global<cmtools::Closet>().set_naming(0);   // the name was for what goes now
    when_ready([this, id = current_] {
        const ClosetLook* look = store_.find(id);
        const auto comp = host_.tool->editor().composite_file();
        if (!look || !comp) return host_.say("This look cannot be put on: the game's list of body parts did not read.");
        const ce::ClosetChange to = ce::with_closet_look(*look, *comp);
        if (!to.error.empty()) return host_.say(to.error);
        host_.wear(to, "Wearing \"" + look->name + "\"." + (to.left_out.empty() ? "" : " Not in your game files: " + ce::words_of(to.left_out) + "."));
    }, false);
}

void ClosetPanel::clothes() {
    if (!current()) return;
    if (!live()) return host_.say(host_.tool->building() ? "Wait until the character is built." : "Build a character first.");
    ui_->global<cmtools::Closet>().set_naming(0);
    when_ready([this, id = current_] {
        const ClosetLook* look = store_.find(id);
        if (!look) return;
        host_.tool->settle();   // an undo on its way ends first
        if (!live()) return;
        const ce::ClosetChange to = ce::with_closet_clothes(host_.tool->editor(), *look);
        if (!to.error.empty()) return host_.say(to.error);
        std::string said = "The clothes of \"" + look->name + "\" are on.";
        for (const std::string& what : to.left_out) said += " " + what;
        host_.wear(to, said);
    }, true);
}

// ---- side by side ----

std::string ClosetPanel::name_of(const std::string& id) const {
    if (id.empty()) return kOnShow;
    const ClosetLook* look = store_.find(id);
    return look ? look->name : std::string();
}

void ClosetPanel::compare() {
    if (!current()) return;
    ui_->global<cmtools::Closet>().set_naming(0);
    if (live()) return compare_with({}, current_);
    for (const std::string& id : found_)
        if (id != current_) return compare_with(id, current_);
    host_.say("Build a character, or save a second look, to compare.");
}

void ClosetPanel::compare_with(const std::string& left_id, const std::string& right_id) {
    when_ready([this, left_id, right_id] {
        const ClosetLook *left = store_.find(left_id), *right = store_.find(right_id);
        const auto comp = host_.tool->editor().composite_file();
        if (!right || !comp || (!left && !left_id.empty())) return;
        if (!side_) {
            was_free_ = host_.tool->camera() == CharacterView::Camera::Free;
            if (was_free_) host_.tool->set_camera(CharacterView::Camera::Preview);   // the free one turns each by itself
            side_ = std::make_unique<ce::SideBySide>(host_.top, *host_.dat, *host_.tool);
            side_->on_change = [this] {
                later([this] {
                    if (!side_) return;
                    host_.place();
                    host_.say({});
                });
            };
        }
        std::string error;
        if (!side_->show(left, *right, *comp, error)) {
            stop();
            return host_.say(error);
        }
        left_ = left_id;
        right_ = right_id;
        const auto& c = ui_->global<cmtools::Closet>();
        c.set_left(ss(name_of(left_)));
        c.set_right(ss(name_of(right_)));
        c.set_comparing(true);
        lines();
        host_.place();
        host_.say({});
    }, true);
}

void ClosetPanel::stop() {
    if (!side_) return;
    side_.reset();
    if (was_free_) host_.tool->set_camera(CharacterView::Camera::Free);
    was_free_ = false;
    ui_->global<cmtools::Closet>().set_comparing(false);
    host_.place();
    host_.say({});
}

void ClosetPanel::menu(bool left, float x, float y) {
    std::vector<std::string> ids, names;
    if (left && live()) {
        ids.emplace_back();
        names.emplace_back(kOnShow);
    }
    for (const ClosetLook& l : store_.looks()) {
        ids.push_back(l.id);
        names.push_back(l.name + "  (" + ce::race_label(l.race_key()) + ")");
    }
    std::vector<const char*> items;
    for (const std::string& n : names) items.push_back(n.c_str());
    const auto now = std::find(ids.begin(), ids.end(), left ? left_ : right_);
    const std::weak_ptr<bool> alive = alive_;
    const int at = pick_from_menu(host_.top, items, now == ids.end() ? -1 : static_cast<int>(now - ids.begin()),
                                  tool_to_screen(host_.top, ui_->window().scale_factor(), x, y));
    if (const auto still = alive.lock(); !still || !*still || at < 0 || !side_) return;
    const std::string id = ids[static_cast<size_t>(at)];
    compare_with(left ? id : left_, left ? right_ : id);
}

void ClosetPanel::lines() {
    if (!side_) return;
    const ClosetLook* right = store_.find(right_);
    const std::optional<ClosetLook> shown = left_.empty() ? ce::closet_look_on_show(host_.tool->editor()) : std::nullopt;
    const ClosetLook* left = left_.empty() ? (shown ? &*shown : nullptr) : store_.find(left_);
    if (!left || !right) return;
    std::vector<cmtools::ClosetLine> rows;
    for (const ce::ClosetDifference& d : ce::closet_differences(*left, *right)) {
        cmtools::ClosetLine l{};
        l.what = ss(d.what);
        l.left = ss(d.left);
        l.right = ss(d.right);
        rows.push_back(l);
    }
    const auto& c = ui_->global<cmtools::Closet>();
    c.set_lines_note(ss(rows.empty() ? std::string("These two are the same.") : counted(rows.size(), "thing differs.", "things differ.") + " Left first, then right."));
    lines_->set_vector(std::move(rows));
}

void ClosetPanel::character_changed() {
    ui_->global<cmtools::Closet>().set_live(live());
    if (!side_ || !left_.empty()) return;
    lines_timer_.start(slint::TimerMode::SingleShot, milliseconds(150), [this] {
        if (live()) lines();
    });
}

void ClosetPanel::pose_changed() {
    if (side_) side_->follow();
}

void ClosetPanel::place(const RECT& r) {
    if (!side_) return;
    const float scale = ui_->window().scale_factor();
    RECT under = r;
    under.top = std::min(r.bottom, r.top + static_cast<LONG>(kNamesHeight * scale + 0.5f));
    side_->place(under, std::max(1, static_cast<int>(2 * scale)));
}

void ClosetPanel::hide() {
    if (side_) side_->hide();
}

} // namespace castlemist::shell
