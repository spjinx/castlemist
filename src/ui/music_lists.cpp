/// @file
/// @brief castlemist/ui/music_lists.h.

#include "castlemist/ui/music_lists.h"

#include <windows.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <numeric>
#include <set>
#include <stdexcept>

#include <nlohmann/json.hpp>

#include "castlemist/character/look_store.h"
#include "castlemist/core/write_atomic.h"

namespace castlemist::ui {
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

std::string trimmed(const std::string& s) {
    const size_t b = s.find_first_not_of(" \t\r\n");
    return b == std::string::npos ? std::string() : s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}

bool has(const std::vector<uint32_t>& files, uint32_t f) { return std::ranges::find(files, f) != files.end(); }

} // namespace

// --------------------------------------------------------------- the lists --

bool MusicLists::load(const fs::path& file, std::string* error) {
    std::error_code ec;
    if (!fs::exists(file, ec)) {
        lists_.clear();
        return true;
    }
    std::ifstream f(file, std::ios::binary);
    if (!f) {
        if (error) *error = "cannot read " + file.string();
        return false;
    }
    const std::string text(std::istreambuf_iterator<char>(f), {});
    MusicLists read;
    try {
        const json j = json::parse(text);
        if (j.at("version").get<int>() != 1) throw std::runtime_error("it is from another version of castlemist");
        for (const json& l : j.at("lists")) {
            std::vector<uint32_t> files;
            for (const json& id : l.at("files")) {
                if (!id.is_number_integer() || id.get<int64_t>() <= 0 || id.get<int64_t>() > 0x7FFFFFFF) throw std::runtime_error("a file id is out of range");
                files.push_back(id.get<uint32_t>());
            }
            read.put(read.add(l.at("name").get<std::string>()), files);
        }
    } catch (const std::exception& e) {
        if (error) *error = file.string() + " is damaged: " + e.what();
        return false;
    }
    *this = std::move(read);
    return true;
}

bool MusicLists::save(const fs::path& file, std::string* error) const {
    json all = json::array();
    for (const MusicList& l : lists_) all.push_back({{"name", l.name}, {"files", l.files}});
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);   // the write says it when this fails
    std::string why;
    if (core::write_atomic(file, json{{"version", 1}, {"lists", std::move(all)}}.dump(2, ' ', false, json::error_handler_t::replace) + "\n", why)) return true;
    if (error) *error = "cannot write " + file.string() + ": " + why;
    return false;
}

size_t MusicLists::add(const std::string& name) {
    const std::string wanted = trimmed(name).empty() ? "New playlist" : trimmed(name);
    std::string free = wanted;
    const auto taken = [&] { return std::ranges::any_of(lists_, [&](const MusicList& l) { return l.name == free; }); };
    for (int n = 2; taken(); ++n) free = wanted + " " + std::to_string(n);
    lists_.push_back({free, {}});
    return lists_.size() - 1;
}

bool MusicLists::rename(size_t list, const std::string& name) {
    const std::string wanted = trimmed(name);
    if (list >= lists_.size() || wanted.empty()) return false;
    for (size_t i = 0; i < lists_.size(); ++i)
        if (i != list && lists_[i].name == wanted) return false;
    lists_[list].name = wanted;
    return true;
}

void MusicLists::remove(size_t list) {
    if (list < lists_.size()) lists_.erase(lists_.begin() + static_cast<std::ptrdiff_t>(list));
}

size_t MusicLists::put(size_t list, const std::vector<uint32_t>& files) {
    if (list >= lists_.size()) return 0;
    std::vector<uint32_t>& mine = lists_[list].files;
    const size_t before = mine.size();
    for (const uint32_t f : files)
        if (f && !has(mine, f)) mine.push_back(f);
    return mine.size() - before;
}

void MusicLists::take(size_t list, const std::vector<uint32_t>& files) {
    if (list < lists_.size()) std::erase_if(lists_[list].files, [&](uint32_t f) { return has(files, f); });
}

bool MusicLists::move(size_t list, const std::vector<uint32_t>& files, bool up) {
    if (list >= lists_.size()) return false;
    std::vector<uint32_t>& mine = lists_[list].files;
    if (!up) std::ranges::reverse(mine);
    bool moved = false;
    for (size_t i = 1; i < mine.size(); ++i)
        if (has(files, mine[i]) && !has(files, mine[i - 1])) {
            std::swap(mine[i], mine[i - 1]);
            moved = true;
        }
    if (!up) std::ranges::reverse(mine);
    return moved;
}

void MusicLists::reorder(size_t list, std::vector<uint32_t> files) {
    if (list < lists_.size() && std::ranges::is_permutation(files, lists_[list].files)) lists_[list].files = std::move(files);
}

fs::path default_music_lists_file() {
    wchar_t dir[1024];
    const DWORD n = GetEnvironmentVariableW(L"CASTLEMIST_KEY_DIR", dir, 1024);
    return (n && n < 1024 ? fs::path(dir) : character::default_look_file().parent_path()) / "music_lists.json";
}

// --------------------------------------------------------------- the queue --

void PlayQueue::set(std::vector<uint32_t> files, size_t at, std::vector<size_t> leads) {
    files_ = std::move(files);
    leads_ = std::move(leads);
    leads_.resize(files_.size(), kAlone);
    first_round_ = true;
    order_.resize(files_.size());
    std::iota(order_.begin(), order_.end(), size_t(0));
    step_ = files_.empty() ? 0 : std::min(at, files_.size() - 1);
    if (!shuffle_ || files_.empty()) return;
    std::swap(order_[0], order_[step_]);
    step_ = 0;
    mix(1);
}

void PlayQueue::clear() { set({}, 0); }

void PlayQueue::mix(size_t from) {
    if (from >= order_.size()) return;
    std::shuffle(order_.begin() + static_cast<std::ptrdiff_t>(from), order_.end(), random_);
    if (!first_round_) return;
    std::set<size_t> done;
    for (size_t i = from; i < order_.size(); ++i) {
        const size_t lead = leads_[order_[i]];
        if (lead == kAlone || !done.insert(lead).second) continue;
        const auto at = std::find(order_.begin() + static_cast<std::ptrdiff_t>(i), order_.end(), lead);
        if (at != order_.end()) std::iter_swap(order_.begin() + static_cast<std::ptrdiff_t>(i), at);
    }
}

void PlayQueue::set_shuffle(bool on) {
    if (on == shuffle_) return;
    shuffle_ = on;
    const size_t now = at();
    set(std::move(files_), now, std::move(leads_));
}

bool PlayQueue::ended() {
    if (repeat == MusicRepeat::One && !empty()) return true;
    return next();
}

bool PlayQueue::next() {
    if (empty()) return false;
    if (step_ + 1 < order_.size()) {
        ++step_;
        return true;
    }
    if (repeat == MusicRepeat::Off) return false;
    if (shuffle_ && order_.size() > 1) {
        const size_t last = order_[step_];
        first_round_ = false;
        mix(0);
        if (order_[0] == last) std::swap(order_[0], order_.back());   // not the same one twice
    }
    step_ = 0;
    return true;
}

bool PlayQueue::previous() {
    if (empty()) return false;
    if (step_ > 0) {
        --step_;
        return true;
    }
    if (repeat == MusicRepeat::Off) return false;
    step_ = order_.size() - 1;
    return true;
}

} // namespace castlemist::ui
