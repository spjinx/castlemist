/// @file
/// @brief The star and the model of Tools > Favorites (shell_favorites.h).

#include "castlemist/ui/shell_favorites.h"

#include "castlemist/ui/shell_catalog.h"
#include "detail/tool_worker.h"

#include <algorithm>

namespace castlemist::ui::shell {

using character::kFavoritesList;
using character::kFileKind;

namespace {

constexpr UINT_PTR kWatchTimer = 1;
constexpr UINT kWatchMs = 700;
constexpr int kPictureJob = 1;
constexpr size_t kPicturesWaiting = 60;
constexpr char kDot[] = "  \xC2\xB7  ";

std::string things(size_t n) { return n == 1 ? "1 thing" : format_count(n) + " things"; }

}  // namespace

std::string favorite_number_name(const FavoriteThing& t) {
    return favorite_kind_word(t.kind) + (favorite_has_number(t.kind) ? " " + std::to_string(favorite_number(t.id)) : " without a name");
}

// ---------------------------------------------------------------- the star --

const FavoritesStore& Favorites::store() {
    if (!loaded_) {
        loaded_ = true;
        store_.load(problem_);
    }
    return store_;
}

const std::string& Favorites::problem() { return store(), problem_; }

std::optional<FavoriteThing> Favorites::file_thing(uint32_t base) {
    resolve();
    if (const auto known = key_of_.find(base); known != key_of_.end()) {
        FavoriteThing t = *store_.thing(known->second);
        t.base = base;
        if (const std::string name = host_.name_of_base(base); !name.empty()) t.name = name;
        return t;
    }
    const std::vector<uint32_t> files = host_.files_of_base(base);
    if (files.empty()) return std::nullopt;
    FavoriteThing t;
    t.kind = kFileKind;
    t.id = files.front();   // the one it keeps when its content changes
    t.base = base;
    t.name = host_.name_of_base(base);
    return t;
}

uint32_t Favorites::base_of(const FavoriteThing& t) {
    return t.kind == kFileKind && archive_open() ? host_.base_of_file(static_cast<uint32_t>(t.id)) : 0;
}

// Which entries of the open archive the things are. Again after a change and for another archive.
void Favorites::resolve() {
    store();
    const uint64_t now = host_.archive();
    if (resolved_ && now == archive_) return;
    resolved_ = true;
    archive_ = now;
    key_of_.clear();
    auto here = std::make_shared<std::vector<uint32_t>>();
    const std::vector<FavoriteList>& lists = store_.lists();
    for (const FavoriteList& l : lists)
        for (const std::string& key : l.keys)
            if (const uint32_t base = base_of(*store_.thing(key))) {
                key_of_.emplace(base, key);   // the favorites come first
                if (l.id == kFavoritesList) here->push_back(base);
            }
    std::sort(here->begin(), here->end());
    here->erase(std::unique(here->begin(), here->end()), here->end());
    elsewhere_ = lists.front().keys.size() - (std::min)(here->size(), lists.front().keys.size());
    starred_ = std::move(here);
}

std::shared_ptr<const std::vector<uint32_t>> Favorites::starred_files() { return resolve(), starred_; }
size_t Favorites::starred_elsewhere() { return resolve(), elsewhere_; }

bool Favorites::starred_file(uint32_t base) {
    resolve();
    return std::binary_search(starred_->begin(), starred_->end(), base);
}

std::string Favorites::toggle_in(const std::string& list, const FavoriteThing& t) {
    const std::string key = t.key();
    const bool in = store().has(list, key);
    const FavoriteList* l = store_.list(list);
    const std::string name = l ? l->name : std::string();
    std::string error;
    if (!change([&](FavoritesStore& s, std::string& e) { return in ? s.take_out(list, key, e) : s.put(list, t, e); }, error)) return error;
    return (in ? "Taken out of " : "Added to ") + name + ".";
}

bool Favorites::change(const std::function<bool(FavoritesStore&, std::string&)>& fn, std::string& error) {
    store();
    const bool ok = fn(store_, error);
    problem_ = ok ? std::string() : store_.state() == FavoritesStore::State::Fine ? std::string() : error;
    resolved_ = false;   // a failed change has read the file again too
    tell();
    return ok;
}

void Favorites::read_again() {
    loaded_ = true;
    problem_.clear();
    store_.load(problem_);
    resolved_ = false;
    tell();
}

int Favorites::listen(std::function<void()> changed) {
    listeners_.emplace(next_listener_, std::move(changed));
    return next_listener_++;
}

void Favorites::tell() {
    const auto all = listeners_;   // one may stop listening
    for (const auto& [id, fn] : all)
        if (listeners_.count(id)) fn();
}

// ---------------------------------------------------------------- the window --

struct FavoritesTool::Impl {
    ToolWorker worker;
};

FavoritesTool::FavoritesTool(Favorites& of, Host host) : of_(of), host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR) {
        // Another archive: other files are gone, and the pictures are its own.
        if (host_.dat_path() != dat_ || of_.archive() != archive_) {
            dat_ = host_.dat_path();
            archive_ = of_.archive();
            pictures_.clear();
            kept_.clear();
            wanted_.clear();
            list_again(Side | Status);
        }
        impl_->worker.set_timer(kWatchTimer, kWatchMs);
    };
    listener_ = of_.listen([this] {
        if (own_change_) return;
        words_ = of_.problem(), problem_ = !words_.empty();   // what was said before is of another list
        list_again(Side | Status);
    });
}

FavoritesTool::~FavoritesTool() { of_.unlisten(listener_); }

void FavoritesTool::start() {
    dat_ = host_.dat_path();
    archive_ = of_.archive();
    own_change_ = true;
    of_.read_again();
    own_change_ = false;
    if (!of_.problem().empty()) words_ = of_.problem(), problem_ = true;
    list_again(~0u);
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
}

void FavoritesTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

// The list on show from the store; what was picked stays picked while it is there.
void FavoritesTool::list_again(unsigned also) {
    const FavoriteList* l = of_.store().list(list_);
    if (!l) {
        list_ = kFavoritesList;
        l = of_.store().list(list_);
        also |= Top;
    }
    keys_ = l->keys;
    if (std::find(keys_.begin(), keys_.end(), picked_) == keys_.end()) picked_ = keys_.empty() ? std::string() : keys_.front();
    gone_ = 0;
    if (of_.archive_open())
        for (const std::string& key : keys_)
            if (const FavoriteThing* t = of_.store().thing(key); t->kind == kFileKind && !of_.base_of(*t)) ++gone_;
    emit(Rows | Detail | also);
}

std::vector<FavoritesTool::SideRow> FavoritesTool::side() const {
    std::vector<SideRow> out;
    for (const FavoriteList& l : of_.store().lists()) out.push_back({l.id, l.name, l.keys.size(), l.id == list_});
    return out;
}

std::string FavoritesTool::list_name() const {
    const FavoriteList* l = of_.store().list(list_);
    return l ? l->name : std::string();
}

void FavoritesTool::pick_list(const std::string& id) {
    if (id == list_) return;
    list_ = id;
    picked_.clear();
    say({});
    list_again(Side | Status | Top);
}

FavoritesTool::Row FavoritesTool::row(size_t at) const {
    Row r;
    if (at >= keys_.size()) return r;
    const FavoriteThing* t = of_.store().thing(keys_[at]);
    if (!t) return r;
    r.key = keys_[at];
    r.name = t->name.empty() ? favorite_number_name(*t) : t->name;
    r.note = t->note;
    if (t->kind != kFileKind) {
        r.about = favorite_kind_word(t->kind);
        r.file = static_cast<uint32_t>(t->picture);
        r.icon = favorite_kind_icon(t->kind);
        return r;
    }
    if (!of_.archive_open()) {
        r.about = "File";
        return r;
    }
    const uint32_t base = of_.base_of(*t);
    if (!base) {
        r.gone = true;
        r.about = "Not in your game files any more";
        return r;
    }
    const FileFacts f = host_.facts ? host_.facts(base) : FileFacts{};
    r.about = f.type.empty() ? "File" : f.type;
    r.icon = f.icon;
    r.tone = f.tone;
    if (f.texture || f.model) r.file = static_cast<uint32_t>(t->id);
    r.model = f.model;
    return r;
}

int FavoritesTool::picked_row() const {
    const auto it = std::find(keys_.begin(), keys_.end(), picked_);
    return it == keys_.end() ? -1 : static_cast<int>(it - keys_.begin());
}

void FavoritesTool::pick(int at) {
    if (keys_.empty() || at < 0) return;
    const std::string& key = keys_[(std::min)(static_cast<size_t>(at), keys_.size() - 1)];
    if (key == picked_) return;
    picked_ = key;
    say({});
    emit(Detail);
}

FavoritesTool::Picked FavoritesTool::picked() const {
    Picked p;
    const int at = picked_row();
    if (at < 0) return p;
    const FavoriteThing* t = of_.store().thing(picked_);
    p.any = true;
    p.row = row(static_cast<size_t>(at));
    p.can_up = at > 0;
    p.can_down = static_cast<size_t>(at) + 1 < keys_.size();
    p.can_open = !p.row.gone;
    if (t->kind == kFileKind) {
        const uint32_t base = of_.base_of(*t);
        p.line = (p.row.gone ? std::string("File") : p.row.about) + kDot + "file ID " + std::to_string(t->id);
        if (base) p.line += kDot + ("base ID " + std::to_string(base));
        else if (t->base) p.line += kDot + ("its base ID was " + std::to_string(t->base));
        if (p.row.gone) p.warning = "This file is not in your game files any more. A game update may have taken it out. It stays here until you take it out.";
        else if (!of_.archive_open()) p.warning = "Open your Gw2.dat to see this file.", p.can_open = false;
    } else {
        p.line = p.row.about;
        if (favorite_has_number(t->kind)) p.line += kDot + ("number " + std::to_string(favorite_number(t->id)));
        if (const std::string home = favorite_home_name(favorite_home(t->kind)); !home.empty()) p.line += kDot + ("opens in " + home);
    }
    for (const FavoriteList& l : of_.store().lists())
        if (l.id != list_) p.lists.push_back({l.id, l.name, std::find(l.keys.begin(), l.keys.end(), picked_) != l.keys.end()});
    return p;
}

// ---- pictures ----

const FavoritesTool::Picture* FavoritesTool::picture(uint32_t file, bool model, int side) {
    static const Picture kNone;
    if (!file || dat_.empty()) return &kNone;
    const uint64_t key = picture_key(file, model, side);
    if (const auto it = pictures_.find(key); it != pictures_.end()) return &it->second;
    std::erase(wanted_, key);
    wanted_.push_back(key);
    if (wanted_.size() > kPicturesWaiting) wanted_.erase(wanted_.begin());
    if (!drawing_) next_picture();
    return nullptr;
}

void FavoritesTool::next_picture() {
    if (wanted_.empty()) return;
    drawing_ = true;
    const uint64_t key = wanted_.back();
    impl_->worker.post(kPictureJob, dat_, [this, key, archive = archive_, draw = host_.picture](Gw2Dat* dat) -> ToolWorker::Done {
        Picture p;
        try {
            if (draw) p = draw(dat, file_of_key(key), side_of_key(key) < 0, std::abs(side_of_key(key)));
        } catch (...) {   // no picture then
        }
        return [this, key, archive, p = std::move(p)]() mutable {
            drawing_ = false;
            std::erase(wanted_, key);
            if (archive == archive_) {
                if (pictures_.insert_or_assign(key, std::move(p)).second) kept_.push_back(key);
                if (kept_.size() > kPicturesKept) {
                    pictures_.erase(kept_.front());
                    kept_.erase(kept_.begin());
                }
                if (on_picture) on_picture(file_of_key(key));
            }
            if (!drawing_) next_picture();
        };
    });
}

// ---- changes ----

bool FavoritesTool::change(const std::function<bool(FavoritesStore&, std::string&)>& fn, std::string words) {
    std::string error;
    own_change_ = true;
    const bool ok = of_.change(fn, error);
    own_change_ = false;
    words_ = ok ? std::move(words) : error;
    problem_ = !ok;
    return ok;
}

void FavoritesTool::open() {
    const Picked p = picked();
    if (!p.any) return;
    if (!p.can_open) {
        words_ = p.warning;
        problem_ = true;
        return emit(Status);
    }
    const FavoriteThing t = *of_.store().thing(picked_);
    std::string why;
    const bool ok = host_.open && host_.open(t, of_.base_of(t), why);
    words_ = ok ? "Opened " + p.row.name + "." : why.empty() ? "This cannot be opened here." : why;
    problem_ = !ok;
    emit(Status);
}

void FavoritesTool::move(int by) {
    const int at = picked_row(), to = at + by;
    if (at < 0 || to < 0 || to >= static_cast<int>(keys_.size())) return;
    change([&](FavoritesStore& s, std::string& e) { return s.move(list_, picked_, static_cast<size_t>(to), e); });
    list_again(Status);
}

void FavoritesTool::take_out() {
    const int at = picked_row();
    if (at < 0) return;
    const std::string key = picked_;
    const std::string next = static_cast<size_t>(at) + 1 < keys_.size() ? keys_[static_cast<size_t>(at) + 1]
                             : at > 0                                   ? keys_[static_cast<size_t>(at) - 1]
                                                                        : std::string();
    const std::string words = "Taken out of " + list_name() + ".";
    if (change([&](FavoritesStore& s, std::string& e) { return s.take_out(list_, key, e); }, words)) picked_ = next;
    list_again(Side | Status);
}

void FavoritesTool::set_note(const std::string& note) {
    const FavoriteThing* t = picked_.empty() ? nullptr : of_.store().thing(picked_);
    if (!t || t->note == character::favorite_note(note)) return;
    change([&](FavoritesStore& s, std::string& e) { return s.set_note(picked_, note, e); }, "Note saved.");
    list_again(Status);
}

void FavoritesTool::toggle_in(const std::string& id) {
    const FavoriteThing* t = picked_.empty() ? nullptr : of_.store().thing(picked_);
    const FavoriteList* l = of_.store().list(id);
    if (!t || !l) return;
    const FavoriteThing what = *t;
    const bool in = of_.store().has(id, picked_);
    const std::string words = (in ? "Taken out of " : "Added to ") + l->name + ".";
    change([&](FavoritesStore& s, std::string& e) { return in ? s.take_out(id, what.key(), e) : s.put(id, what, e); }, words);
    list_again(Side | Status);
}

bool FavoritesTool::create(const std::string& name) {
    std::string id;
    const bool ok = change([&](FavoritesStore& s, std::string& e) { return s.create(name.empty() ? "New collection" : name, id, e); },
                           "New collection. Give it a name.");
    if (ok) list_ = id, picked_.clear();
    list_again(Side | Status | (ok ? Top : 0));
    return ok;
}

bool FavoritesTool::rename(const std::string& name) {
    if (!is_collection()) return false;
    const bool ok = change([&](FavoritesStore& s, std::string& e) { return s.rename(list_, name, e); });
    list_again(Side | Status);
    return ok;
}

bool FavoritesTool::remove() {
    if (!is_collection()) return false;
    const std::string gone = list_;
    const bool ok = change([&](FavoritesStore& s, std::string& e) { return s.remove(gone, e); }, "Deleted " + list_name() + ".");
    list_again(Side | Status);
    return ok;
}

std::string FavoritesTool::shared_text(bool with_notes) {
    if (keys_.empty()) {
        words_ = "There is nothing in this list to share.";
        problem_ = true;
        emit(Status);
        return {};
    }
    return of_.store().shared_text(list_, with_notes);
}

bool FavoritesTool::add_shared(const std::string& text) {
    character::SharedResult r;
    const bool ok = change([&](FavoritesStore& s, std::string& e) { return s.add_shared(text, r, e); });
    if (ok) {
        list_ = r.id;
        picked_.clear();
        words_ = "New collection \"" + r.name + "\" with " + things(r.added) + ".";
        if (r.skipped) words_ += " " + format_count(r.skipped) + " could not be read.";
        if (r.cut) words_ += " " + format_count(r.cut) + " were left out: " + format_count(character::kSharedThingsMost) + " is the most.";
    }
    list_again(Side | Status | (ok ? Top : 0));
    return ok;
}

void FavoritesTool::say(std::string words) {
    words_ = std::move(words);
    problem_ = false;
    emit(Status);
}

std::string FavoritesTool::status() const {
    if (!words_.empty()) return words_;
    std::string s = things(keys_.size());
    if (gone_) s += kDot + format_count(gone_) + " not in your game files any more";
    return s;
}

std::string FavoritesTool::empty_text() const {
    return is_collection() ? "Nothing here yet. Right-click a file in the main list and pick Collections."
                           : "No favorites yet. Right-click a file in the main list, or press Ctrl+D.";
}

} // namespace castlemist::ui::shell
