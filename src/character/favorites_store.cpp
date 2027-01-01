#include "castlemist/character/favorites_store.h"

#include <algorithm>
#include <fstream>
#include <random>
#include <set>

#include "castlemist/character/closet_store.h"
#include "castlemist/core/write_atomic.h"
#include "given_text.h"

namespace castlemist::character {
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

constexpr int kVersion = 1;
constexpr int kSharedVersion = 1;
constexpr size_t kStoreMost = 64u * 1024 * 1024;
constexpr int64_t kIdMost = 0x7FFFFFFF;

const json* field(const json& j, const char* key) {
    const auto it = j.find(key);
    return it == j.end() ? nullptr : &*it;
}

int64_t number(const json& j, const char* key) {
    const json* v = field(j, key);
    if (!v || !v->is_number_integer()) return 0;
    const int64_t n = v->get<int64_t>();
    return n >= 1 && n <= kIdMost ? n : 0;
}

std::string text(const json& j, const char* key) {
    const json* v = field(j, key);
    return v && v->is_string() ? v->get_ref<const std::string&>() : std::string();
}

std::string thing_name(std::string_view name) { return one_line(name, 200); }

bool read_thing(const json& j, FavoriteThing& out) {
    if (!j.is_object()) return false;
    out = {};
    out.kind = text(j, "kind");
    out.id = number(j, "id");
    if (!good_thing(out.kind, out.id)) return false;
    out.base = number(j, "base");
    out.picture = number(j, "picture");
    out.name = thing_name(text(j, "name"));
    out.note = favorite_note(text(j, "note"));
    return true;
}

bool good_key(const std::string& key) {
    const size_t colon = key.find(':');
    if (colon == std::string::npos || key.size() - colon > 11) return false;
    int64_t id = 0;
    for (size_t i = colon + 1; i < key.size(); ++i) {
        if (key[i] < '0' || key[i] > '9') return false;
        id = id * 10 + (key[i] - '0');
    }
    return good_thing(std::string_view(key).substr(0, colon), id) && key == key.substr(0, colon + 1) + std::to_string(id);
}

bool good_id(const std::string& id) {
    return !id.empty() && id.size() <= 32 && id != kFavoritesList &&
           std::all_of(id.begin(), id.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z'); });
}

std::string new_id() {
    static constexpr char kLetters[] = "0123456789abcdefghijklmnopqrstuvwxyz";
    static std::mt19937_64 dice{std::random_device{}() ^ (static_cast<uint64_t>(std::random_device{}()) << 32)};
    std::string id;
    for (int i = 0; i < 12; ++i) id += kLetters[dice() % 36];
    return id;
}

// Names are the same for the user when only the size of the (plain) letters differs.
std::string folded(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

bool fail(std::string& error, const char* words) {
    error = words;
    return false;
}

// The collection with this id that index() shows: the first one with a list of things.
json* collection_of(json& root, const std::string& id) {
    for (json& c : root["collections"])
        if (c.is_object() && text(c, "id") == id && c.contains("things") && c["things"].is_array()) return &c;
    return nullptr;
}

fs::path free_path(const fs::path& folder, const std::string& stem) {
    std::error_code ec;
    for (int n = 1;; ++n) {
        fs::path p = folder / (stem + std::to_string(n) + ".json");
        if (!fs::exists(p, ec)) return p;
    }
}

}  // namespace

std::string FavoriteThing::key() const { return kind + ":" + std::to_string(id); }

bool good_thing(std::string_view kind, int64_t id) {
    return !kind.empty() && kind.size() <= 24 && id >= 1 && id <= kIdMost &&
           std::all_of(kind.begin(), kind.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '-'; });
}

std::string favorite_name(std::string_view text) { return one_line(text, 80); }
std::string favorite_note(std::string_view text) { return one_line(text, 500); }

// ---- reading ----

void FavoritesStore::reset() {
    root_ = {{"version", kVersion}, {"things", json::array()}, {"favorites", json::array()}, {"collections", json::array()}};
    state_ = State::Fine;
    index();
}

// lists_ and things_ from root_. What cannot be read stays in root_ and is counted.
void FavoritesStore::index() {
    lists_.clear();
    things_.clear();
    places_.clear();
    unreadable_ = 0;
    const json& things = root_["things"];
    for (size_t i = 0; i < things.size(); ++i) {
        FavoriteThing t;
        if (!read_thing(things[i], t) || !places_.emplace(t.key(), i).second) {
            ++unreadable_;
            continue;
        }
        std::string key = t.key();
        things_.emplace(std::move(key), std::move(t));
    }
    const auto read_keys = [&](const json& keys, FavoriteList& to) {
        std::set<std::string> seen;
        for (const json& k : keys) {
            const std::string key = k.is_string() ? k.get<std::string>() : std::string();
            if (!good_key(key) || !seen.insert(key).second) {
                ++unreadable_;
                continue;
            }
            if (!things_.count(key)) {   // a line of "things" was lost: the key still says what it is
                FavoriteThing t;
                t.kind = key.substr(0, key.find(':'));
                t.id = std::stoll(key.substr(key.find(':') + 1));
                things_.emplace(key, std::move(t));
            }
            to.keys.push_back(key);
        }
    };
    lists_.push_back({kFavoritesList, "Favorites", {}});
    read_keys(root_["favorites"], lists_.front());
    std::set<std::string> ids;
    for (const json& c : root_["collections"]) {
        const json* keys = c.is_object() ? field(c, "things") : nullptr;
        FavoriteList l;
        if (keys) l.id = text(c, "id");
        if (!keys || !keys->is_array() || !good_id(l.id) || !ids.insert(l.id).second) {
            ++unreadable_;
            continue;
        }
        l.name = favorite_name(text(c, "name"));
        if (l.name.empty()) l.name = "Collection";
        read_keys(*keys, l);
        lists_.push_back(std::move(l));
    }
}

bool FavoritesStore::load(std::string& error) {
    reset();
    std::error_code ec;
    const fs::file_status there = fs::status(file_, ec);
    if (there.type() == fs::file_type::not_found) return true;
    const auto locked = [&] {
        state_ = State::Locked;
        return fail(error, "Your favorites cannot be read right now. Is the file open in another program?");
    };
    if (!fs::is_regular_file(there)) return locked();
    const uintmax_t size = fs::file_size(file_, ec);
    if (ec) return locked();
    json j;
    if (size <= kStoreMost) {
        std::ifstream f(file_, std::ios::binary);
        std::string all(static_cast<size_t>(size), '\0');
        if (!f || !f.read(all.data(), static_cast<std::streamsize>(all.size()))) return locked();
        if (!too_deep(all)) j = json::parse(all, nullptr, false);
    }
    const json* version = j.is_object() ? field(j, "version") : nullptr;
    bool fine = version && version->is_number_integer() && version->get<int64_t>() >= 0;
    if (fine) {
        for (const char* key : {"things", "favorites", "collections"}) {
            const json* part = field(j, key);
            if (!part) j[key] = json::array();
            else if (!part->is_array()) fine = false;
        }
    }
    if (!fine) {
        state_ = State::Broken;
        return fail(error, "The file with your favorites is damaged. It is kept: the next star starts a new file beside it.");
    }
    const int64_t of = j["version"].get<int64_t>();
    root_ = std::move(j);
    index();
    if (of < kVersion) state_ = State::Older;
    if (of <= kVersion) return true;
    state_ = State::Newer;
    return fail(error, "Your favorites are from a newer Castlemist. You can look at them, but not change them here.");
}

const FavoriteList* FavoritesStore::list(const std::string& id) const {
    const auto it = std::find_if(lists_.begin(), lists_.end(), [&](const FavoriteList& l) { return l.id == id; });
    return it == lists_.end() ? nullptr : &*it;
}

const FavoriteThing* FavoritesStore::thing(const std::string& key) const {
    const auto it = things_.find(key);
    return it == things_.end() ? nullptr : &it->second;
}

bool FavoritesStore::has(const std::string& list_id, const std::string& key) const {
    const FavoriteList* l = list(list_id);
    return l && std::find(l->keys.begin(), l->keys.end(), key) != l->keys.end();
}

// ---- writing ----

bool FavoritesStore::ready_to_write(std::string& error) {
    std::string why;
    load(why);
    if (state_ != State::Newer && state_ != State::Locked) return true;
    error = why;
    return false;
}

bool FavoritesStore::write(std::string& error) {
    std::error_code ec;
    fs::create_directories(file_.parent_path(), ec);
    fs::path aside;
    if (state_ == State::Broken) {
        aside = free_path(file_.parent_path(), "favorites.broken-");
        fs::rename(file_, aside, ec);
        if (ec) return fail(error, "The damaged file with your favorites could not be moved aside, so nothing was changed.");
    } else if (state_ == State::Older) {
        fs::copy_file(file_, free_path(file_.parent_path(), "favorites.older-"), ec);
        if (ec) return fail(error, "The older file with your favorites could not be copied, so nothing was changed.");
    }
    root_["version"] = kVersion;
    core::WriteAtomicOptions options;
    options.replace_budget = std::chrono::milliseconds(500);
    std::string why;
    if (core::write_atomic(file_, root_.dump(1, ' ', false, json::error_handler_t::replace) + "\n", why, options)) {
        state_ = State::Fine;
        index();
        return true;
    }
    if (!aside.empty()) fs::rename(aside, file_, ec);
    error = "Your favorites could not be saved: " + why;
    load(why);
    return false;
}

json* FavoritesStore::keys_of(const std::string& id) {
    if (id == kFavoritesList) return &root_["favorites"];
    json* c = collection_of(root_, id);
    return c ? &(*c)["things"] : nullptr;
}

json* FavoritesStore::entry_of(const std::string& key) {
    const auto it = places_.find(key);
    return it == places_.end() ? nullptr : &root_["things"][it->second];
}

// A thing that is there keeps its note; a new name, base id and picture take the place of the old.
void FavoritesStore::add_thing(const FavoriteThing& what) {
    const std::string key = what.key();
    json* entry = entry_of(key);
    if (!entry) {
        root_["things"].push_back({{"kind", what.kind}, {"id", what.id}});
        places_[key] = root_["things"].size() - 1;
        entry = &root_["things"].back();
        if (const std::string note = favorite_note(what.note); !note.empty()) (*entry)["note"] = note;
    }
    if (what.base > 0) (*entry)["base"] = what.base;
    if (what.picture > 0) (*entry)["picture"] = what.picture;
    if (const std::string name = thing_name(what.name); !name.empty()) (*entry)["name"] = name;
}

// Things in no list and without a note. Entries that cannot be read stay.
void FavoritesStore::forget_unused() {
    std::set<std::string> used;
    const auto note_keys = [&](const json& keys) {
        for (const json& k : keys)
            if (k.is_string()) used.insert(k.get<std::string>());
    };
    note_keys(root_["favorites"]);
    for (const json& c : root_["collections"])
        if (const json* keys = c.is_object() ? field(c, "things") : nullptr; keys && keys->is_array()) note_keys(*keys);
    json left = json::array();
    for (json& entry : root_["things"]) {
        FavoriteThing t;
        if (read_thing(entry, t) && t.note.empty() && !used.count(t.key())) continue;
        left.push_back(std::move(entry));
    }
    root_["things"] = std::move(left);
}

bool FavoritesStore::put(std::string id, FavoriteThing what, std::string& error) {
    if (!good_thing(what.kind, what.id)) return fail(error, "This cannot be kept: it has no number of its own.");
    if (!ready_to_write(error)) return false;
    json* keys = keys_of(id);
    if (!keys) return fail(error, "This collection is not there any more.");
    if (!has(id, what.key())) {
        if (keys->size() >= kListThingsMost) return fail(error, "This list is full (20,000 things).");
        keys->push_back(what.key());
    }
    add_thing(what);
    return write(error);
}

bool FavoritesStore::take_out(std::string id, std::string key, std::string& error) {
    if (!ready_to_write(error)) return false;
    json* keys = keys_of(id);
    if (!keys) return fail(error, "This collection is not there any more.");
    if (!has(id, key)) return true;
    for (size_t i = keys->size(); i-- > 0;)
        if ((*keys)[i].is_string() && (*keys)[i].get_ref<const std::string&>() == key) keys->erase(i);
    forget_unused();
    return write(error);
}

bool FavoritesStore::move(std::string id, std::string key, size_t to, std::string& error) {
    if (!ready_to_write(error)) return false;
    json* keys = keys_of(id);
    if (!keys || !has(id, key)) return fail(error, "This is not in the list any more.");
    // The new order of what can be read; what cannot goes to the end.
    std::vector<std::string> order = list(id)->keys;
    order.erase(std::find(order.begin(), order.end(), key));
    order.insert(order.begin() + static_cast<std::ptrdiff_t>((std::min)(to, order.size())), key);
    json next = order;
    const std::set<std::string> known(order.begin(), order.end());
    for (const json& k : *keys)
        if (!k.is_string() || !known.count(k.get<std::string>())) next.push_back(k);
    *keys = std::move(next);
    return write(error);
}

bool FavoritesStore::set_note(std::string key, std::string note, std::string& error) {
    if (!ready_to_write(error)) return false;
    const FavoriteThing* t = thing(key);
    if (!t) return fail(error, "This is not in your favorites any more.");
    const std::string fit = favorite_note(note);
    if (t->note == fit) return true;
    if (!entry_of(key)) add_thing(*t);
    json& entry = *entry_of(key);
    if (fit.empty()) entry.erase("note");
    else entry["note"] = fit;
    forget_unused();
    return write(error);
}

std::string FavoritesStore::free_name(const std::string& wanted) const {
    const auto taken = [&](const std::string& n) {
        return std::any_of(lists_.begin(), lists_.end(), [&](const FavoriteList& l) { return folded(l.name) == folded(n); });
    };
    std::string name = favorite_name(wanted);
    if (name.empty()) name = "Collection";
    if (!taken(name)) return name;
    for (int n = 2;; ++n) {
        const std::string end = " (" + std::to_string(n) + ")";
        const std::string next = one_line(name, 80 - end.size()) + end;
        if (!taken(next)) return next;
    }
}

bool FavoritesStore::create(std::string name, std::string& id, std::string& error) {
    if (!ready_to_write(error)) return false;
    if (root_["collections"].size() >= kCollectionsMost) return fail(error, "There are 500 collections already. Delete one first.");
    do id = new_id();
    while (list(id));
    root_["collections"].push_back({{"id", id}, {"name", free_name(name)}, {"things", json::array()}});
    return write(error);
}

bool FavoritesStore::rename(std::string id, std::string name, std::string& error) {
    const std::string fit = favorite_name(name);
    if (fit.empty()) return fail(error, "Type a name.");
    if (!ready_to_write(error)) return false;
    if (id == kFavoritesList || !list(id)) return fail(error, "This collection is not there any more.");
    if (list(id)->name == fit) return true;
    for (const FavoriteList& l : lists_)
        if (l.id != id && folded(l.name) == folded(fit)) return fail(error, "Another collection has this name.");
    (*collection_of(root_, id))["name"] = fit;
    return write(error);
}

bool FavoritesStore::remove(std::string id, std::string& error) {
    if (!ready_to_write(error)) return false;
    if (id == kFavoritesList || !list(id)) return fail(error, "This collection is not there any more.");
    json& all = root_["collections"];
    all.erase(static_cast<size_t>(collection_of(root_, id) - &all[0]));
    forget_unused();
    return write(error);
}

// ---- sharing ----

std::string FavoritesStore::shared_text(const std::string& id, bool with_notes) const {
    const FavoriteList* l = list(id);
    if (!l) return {};
    // Field by field: a field that is added to the store later does not leave by itself.
    nlohmann::ordered_json out;
    out["castlemist_collection"] = kSharedVersion;
    out["name"] = l->name;
    out["things"] = nlohmann::ordered_json::array();
    for (const std::string& key : l->keys) {
        if (out["things"].size() >= kSharedThingsMost) break;
        const FavoriteThing& t = things_.at(key);
        nlohmann::ordered_json j;
        j["kind"] = t.kind;
        j["id"] = t.id;
        if (t.picture) j["picture"] = t.picture;
        if (!t.name.empty()) j["name"] = t.name;
        if (with_notes && !t.note.empty()) j["note"] = t.note;
        out["things"].push_back(std::move(j));
    }
    return out.dump(1, ' ', false, json::error_handler_t::replace) + "\n";
}

bool read_shared(std::string_view given, SharedCollection& out, std::string& error) {
    out = {};
    constexpr char kNotOne[] = "This is not a Castlemist collection.";
    if (given.size() > kSharedBytesMost) return fail(error, "This is too big for a collection (more than 4 MB).");
    if (given.substr(0, 3) == "\xEF\xBB\xBF") given.remove_prefix(3);
    if (given.find_first_not_of(" \t\r\n") == std::string_view::npos || too_deep(given)) return fail(error, kNotOne);
    const json j = json::parse(given, nullptr, false);
    const json* version = j.is_object() ? field(j, "castlemist_collection") : nullptr;
    const json* things = j.is_object() ? field(j, "things") : nullptr;
    if (!version || !version->is_number_integer() || version->get<int64_t>() < 1) return fail(error, kNotOne);
    if (version->get<int64_t>() > kSharedVersion) return fail(error, "This collection is from a newer Castlemist. Update to open it.");
    if (!things || !things->is_array()) return fail(error, kNotOne);

    std::set<std::string> seen;
    for (const json& entry : *things) {
        FavoriteThing t;
        if (out.things.size() >= kSharedThingsMost) {
            ++out.cut;
        } else if (read_thing(entry, t) && seen.insert(t.key()).second) {
            t.base = 0;   // a row of somebody else's archive
            out.things.push_back(std::move(t));
        } else {
            ++out.skipped;
        }
    }
    if (out.things.empty() && !things->empty()) return fail(error, "Nothing in this collection can be read.");
    out.name = favorite_name(text(j, "name"));
    return true;
}

bool FavoritesStore::add_shared(std::string_view given, SharedResult& result, std::string& error) {
    result = {};
    SharedCollection shared;
    if (!read_shared(given, shared, error)) return false;
    if (!ready_to_write(error)) return false;
    if (root_["collections"].size() >= kCollectionsMost) return fail(error, "There are 500 collections already. Delete one first.");
    do result.id = new_id();
    while (list(result.id));
    result.name = free_name(shared.name);
    result.added = shared.things.size();
    result.skipped = shared.skipped;
    result.cut = shared.cut;
    json keys = json::array();
    for (const FavoriteThing& t : shared.things) {
        const std::string key = t.key();
        keys.push_back(key);
        if (json* own = entry_of(key)) {   // yours stays; an empty note takes theirs
            if (favorite_note(text(*own, "note")).empty() && !t.note.empty()) (*own)["note"] = t.note;
        } else {
            add_thing(t);
        }
    }
    root_["collections"].push_back({{"id", result.id}, {"name", result.name}, {"things", std::move(keys)}});
    return write(error);
}

bool read_shared_file(const fs::path& file, std::string& all, std::string& error) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return fail(error, "This file cannot be opened.");
    const uintmax_t size = fs::file_size(file, ec);
    if (ec) return fail(error, "This file cannot be opened.");
    if (size > kSharedBytesMost) return fail(error, "This is too big for a collection (more than 4 MB).");
    std::ifstream f(file, std::ios::binary);
    all.assign(static_cast<size_t>(size), '\0');
    if (!f || !f.read(all.data(), static_cast<std::streamsize>(all.size()))) return fail(error, "This file cannot be read.");
    return true;
}

std::string shared_file_name(const std::string& collection) {
    std::string name = one_line(collection, 60);
    for (char& c : name)
        if (std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos) c = '-';
    while (!name.empty() && (name.back() == '.' || name.back() == ' ')) name.pop_back();
    return "Castlemist - " + (name.empty() ? std::string("Collection") : name) + ".json";
}

fs::path default_favorites_file() { return default_closet_file().parent_path() / "favorites.json"; }

} // namespace castlemist::character
