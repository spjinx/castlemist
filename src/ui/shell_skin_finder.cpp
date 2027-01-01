/// @file
/// @brief The skins that go with a color (castlemist/ui/shell_skin_finder.h).

#include "castlemist/ui/shell_skin_finder.h"
#include "castlemist/ui/shell_windows.h"

#include "detail/app_state.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <fstream>
#include <iterator>
#include <mutex>
#include <thread>
#include <tuple>

#include "castlemist/core/write_atomic.h"
#include "castlemist/native/gw2dat.h"

namespace castlemist::ui::shell {

namespace rp = castlemist::ripper;

namespace {

constexpr unsigned kThreads = 6;            // at most
constexpr ULONGLONG kListEveryMs = 1000;    // while more skins come in

} // namespace

struct SkinFinder::Reading {
    std::atomic<bool> stop{false};
    std::atomic<size_t> next{0};
    std::mutex mutex;                    // guards the four below
    std::vector<rp::SkinColours> fresh;
    size_t all = 0, done = 0;            // skins
    int running = 1;
    std::string error;
    Gw2Dat dat;
    std::vector<rp::SkinPaint> todo;     // written before the helpers start
    std::vector<size_t> firsts;          // the first of each look in todo
    std::vector<std::thread> helpers;
    std::thread first;
};

SkinFinder::SkinFinder(Host host) : host_(std::move(host)) {}
SkinFinder::~SkinFinder() { stop(); }

void SkinFinder::say(const std::string& status) {
    if (status_ == status) return;
    status_ = status;
    if (on_change) on_change();
}

// ---- reading -------------------------------------------------------------------------------

void SkinFinder::show(bool on) {
    shown_ = on;
    poll();
}

void SkinFinder::start() {
    book_.clear();
    dirty_ = true;
    std::ifstream f(host_.kept(), std::ios::binary);
    if (f && !of_.empty()) {
        const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (auto kept = rp::unpack_skin_colours(bytes, of_)) book_ = std::move(*kept);
    }
    auto have = std::make_shared<std::set<uint32_t>>();
    for (const rp::SkinColours& s : book_) have->insert(s.skin);
    reading_ = std::make_unique<Reading>();
    host_.hold_map();
    progress_ = 0;
    reading_->first = std::thread([r = reading_.get(), have, path = host_.dat_path(), list = host_.list, read = host_.read] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        const auto work = [r, read, with_dat = !path.empty()] {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            for (size_t k; !r->stop && (k = r->next++) < r->firsts.size();) {
                const size_t from = r->firsts[k], to = k + 1 < r->firsts.size() ? r->firsts[k + 1] : r->todo.size();
                rp::SkinColours one;
                try {
                    one = read(with_dat ? &r->dat : nullptr, r->todo[from]);
                } catch (const std::exception&) {   // one broken skin: it has no colors
                    one = {r->todo[from].skin, r->todo[from].file, false, {}};
                }
                const std::lock_guard lock(r->mutex);
                for (size_t i = from; i < to; ++i) {
                    one.skin = r->todo[i].skin;
                    r->fresh.push_back(one);
                }
                r->done += to - from;
            }
            const std::lock_guard lock(r->mutex);
            --r->running;
        };
        try {
            if (!path.empty()) load_dat_file(r->dat, path);
            std::vector<rp::SkinPaint> all = list(path.empty() ? nullptr : &r->dat);
            for (rp::SkinPaint& p : all)
                if (!have->contains(p.skin)) r->todo.push_back(std::move(p));
            for (size_t i = 0; i < r->todo.size(); ++i)
                if (!i || !r->todo[i].same_look(r->todo[i - 1])) r->firsts.push_back(i);
            const std::lock_guard lock(r->mutex);
            r->all = all.size();
            r->done = all.size() - r->todo.size();
            const unsigned more = r->firsts.size() < 2 ? 0 : std::clamp(std::thread::hardware_concurrency() / 3, 1u, kThreads) - 1;
            for (unsigned i = 0; i < more; ++i) r->helpers.emplace_back(work), ++r->running;
        } catch (const std::exception& e) {
            const std::lock_guard lock(r->mutex);
            r->error = e.what();
            r->stop = true;
        }
        work();
    });
}

void SkinFinder::take() {
    std::vector<rp::SkinColours> fresh;
    size_t all = 0, done = 0;
    bool over = false;
    {
        const std::lock_guard lock(reading_->mutex);
        fresh.swap(reading_->fresh);
        all = reading_->all;
        done = reading_->done;
        over = !reading_->running;
        trouble_ = reading_->error;
    }
    if (!fresh.empty()) {
        book_.insert(book_.end(), std::make_move_iterator(fresh.begin()), std::make_move_iterator(fresh.end()));
        dirty_ = true;
    }
    const float now = all ? static_cast<float>(done) / static_cast<float>(all) : 0.0f;
    if (over) {
        const bool more = reading_->todo.size() > 0;
        for (std::thread& t : reading_->helpers) t.join();
        reading_->first.join();
        reading_.reset();
        host_.let_map_go();
        whole_ = trouble_.empty();
        progress_ = -1;
        dirty_ = true;
        listed_at_ = 0;
        if (more && !of_.empty()) keep();
    } else if (std::floor(now * 100) != std::floor(progress_ * 100)) {
        progress_ = now;
        if (on_change) on_change();
    }
}

void SkinFinder::stop() {
    if (!reading_) return;
    reading_->stop = true;
    reading_->first.join();   // it starts the others
    for (std::thread& t : reading_->helpers) t.join();
    const bool more = !reading_->fresh.empty() || reading_->next > 0;
    book_.insert(book_.end(), std::make_move_iterator(reading_->fresh.begin()), std::make_move_iterator(reading_->fresh.end()));
    reading_.reset();
    host_.let_map_go();
    progress_ = -1;
    if (more && !of_.empty()) keep();
}

void SkinFinder::keep() const {
    const std::vector<uint8_t> bytes = rp::pack_skin_colours(book_, of_);
    std::string error;   // without the file it is read again the next time
    core::write_atomic(host_.kept(), bytes.data(), bytes.size(), error);
}

void SkinFinder::poll() {
    if (std::string now = host_.archive(); now != of_) {   // another game folder was opened
        stop();
        of_ = std::move(now);
        whole_ = false;
        trouble_.clear();
        book_.clear();
        names_.clear();
        dirty_ = true;
    }
    if (reading_) take();
    if (!shown_) return;
    if (!reading_ && !whole_ && trouble_.empty()) {
        const Map now = host_.map();
        if (now != map_) dirty_ = true;
        map_ = now;
        if (now == Map::Ready) start();
    }
    if (!dirty_ || (reading_ && GetTickCount64() - listed_at_ < kListEveryMs)) return;
    list();
    if (on_change) on_change();
}

// ---- the list ------------------------------------------------------------------------------

void SkinFinder::want(const std::optional<colour::Rgb8>& rgb) {
    if (want_ == rgb) return;
    want_ = rgb;
    dirty_ = true;   // poll() makes the list: a color pulled over the screen changes at every step
    listed_at_ = 0;
}

void SkinFinder::search(const std::string& words) {
    words_ = lower_text(words);
    dirty_ = true;
    listed_at_ = 0;
}

void SkinFinder::set_kind(int kind) {
    kind_ = std::clamp(kind, 0, 3);
    dirty_ = true;
    listed_at_ = 0;
    poll();
}

void SkinFinder::list() {
    dirty_ = false;
    listed_at_ = GetTickCount64();
    found_.clear();
    in_all_ = 0;
    if (!want_) return;
    std::vector<std::string> words;
    for (size_t i = 0; i < words_.size();) {
        const size_t end = std::min(words_.find(' ', i), words_.size());
        if (end > i) words.push_back(words_.substr(i, end - i));
        i = end + 1;
    }
    std::set<std::pair<std::string, std::vector<uint32_t>>> seen;   // the same skin under many numbers
    for (const rp::SkinMatch& m : rp::skins_in_colour(book_, *want_)) {
        const rp::SkinColours& s = book_[m.at];
        if (kind_ && host_.kind(s.skin) != kind_) continue;
        auto [it, fresh] = names_.try_emplace(s.skin);
        if (fresh) it->second = host_.name(s.skin);
        const std::string& name = it->second;
        const std::string number = std::to_string(s.skin), key = lower_text(name);
        const bool by_number = words.size() == 1 && words.front() == number;
        // Without a name only by its number: nobody can wear most of these.
        if (!by_number && (name.empty() || std::any_of(words.begin(), words.end(), [&](const std::string& w) { return key.find(w) == std::string::npos; }))) continue;
        std::string what = host_.what(s.skin);
        std::vector<uint32_t> look;
        for (const rp::SkinColour& c : s.main) look.push_back(uint32_t{c.rgb[0]} << 16 | uint32_t{c.rgb[1]} << 8 | c.rgb[2]);
        if (!seen.emplace(name + '\n' + what, std::move(look)).second) continue;
        ++in_all_;
        if (found_.size() >= kMost) continue;
        const int percent = std::clamp(static_cast<int>(std::lround(m.share * 100)), 1, 100);
        found_.push_back({s.skin, s.file, name.empty() ? "Skin " + number : name, std::move(what), std::to_string(percent) + "%", s.main,
                          !s.dyed && host_.kind(s.skin) != 2});
    }
}

std::string SkinFinder::empty_text() const {
    if (!found_.empty()) return {};
    if (!trouble_.empty()) return "The skins could not be read: " + trouble_;
    if (!reading_ && !whole_)
        return map_ == Map::None ? "The skins need the index. Build it in " + menu_place("tools.setup") + "."
                                 : "Reading the game's item data. This runs once after a game update.";
    if (!want_) return "Pick a color above. Then you see the skins that have it.";
    if (reading_) return "Looking for skins with this color...";
    return words_.empty() ? "No skin has this color." : "No skin with that name has this color.";
}

void SkinFinder::open(size_t i) {
    if (i >= found_.size()) return;
    const Found f = found_[i];
    host_.open(f.file);
    say(f.name + " is open in the main window.");
}

void SkinFinder::wear(size_t i) {
    if (i >= found_.size() || !host_.wear) return;
    const Found f = found_[i];
    const std::string error = host_.wear(f.skin);
    say(error.empty() ? "Putting on " + f.name + "." : error);
}

} // namespace castlemist::ui::shell
