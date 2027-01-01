/// @file
/// @brief Tools > Dialogs behind the shell's window (castlemist/ui/shell_talks.h).

#include "castlemist/ui/shell_talks.h"

#include "detail/app_state.h"
#include "detail/tool_worker.h"

#include "castlemist/format/strs_keys.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <map>
#include <numeric>

namespace castlemist::ui::shell {

using talk::Facts;
using talk::Talk;

namespace {

constexpr UINT_PTR kWatchTimer = 1, kProgressTimer = 2;
constexpr UINT kWatchMs = 1000, kProgressMs = 100;
constexpr const char* kDot = " \xC2\xB7 ";

double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string count_of(size_t n, const char* one, const char* many) { return format_count(n) + " " + (n == 1 ? one : many); }

/// "Taimi, Rox and your character"; the first few of them. "" when nobody is known.
std::string who_speaks(const TalkBook& book, const Talk& t) {
    std::vector<std::string> names;
    bool player = false;
    for (const talk::Turn& turn : t.turns)
        for (const talk::Line& l : turn) {
            const talk::Speaker& s = book.talks.speakers[l.speaker];
            player = player || s.player;
            if (s.player || !talk::speaker_known(s, book.words)) continue;
            if (std::string name = talk::speaker_words(s, book.words); std::ranges::find(names, name) == names.end()) names.push_back(std::move(name));
        }
    if (player) names.push_back(names.empty() ? "Your character" : "your character");
    constexpr size_t kMost = 4;
    if (names.size() > kMost) {
        const size_t more = names.size() - kMost + 1;
        names.resize(kMost - 1);
        names.push_back(std::to_string(more) + " more");
    }
    std::string out;
    for (size_t i = 0; i < names.size(); ++i) out += (i == 0 ? "" : i + 1 == names.size() ? " and " : ", ") + names[i];
    return out;
}

bool says_text(const Talk& t, const std::vector<uint32_t>& texts) {
    return std::ranges::any_of(t.turns, [&](const talk::Turn& turn) {
        return std::ranges::any_of(turn, [&](const talk::Line& l) { return l.text && std::ranges::find(texts, l.text) != texts.end(); });
    });
}

} // namespace

// ---------------------------------------------------------------- pure --

std::shared_ptr<const TalkBook> make_talk_book(talk::Talks talks, talk::Words words, const std::function<bool()>& stop) {
    auto out = std::make_shared<TalkBook>();
    out->talks = std::move(talks), out->words = std::move(words);
    const std::vector<Talk>& list = out->talks.list;
    std::map<std::string, size_t> places;
    std::vector<std::string> place(list.size());
    for (size_t i = 0; i < list.size(); ++i) {
        if (i % 256 == 0 && stop && stop()) return nullptr;
        const Talk& t = list[i];
        const Facts& f = out->facts.emplace_back(talk::facts_of(out->talks, t, out->words));
        out->readable += f.open != 0, out->lines += f.lines, out->open_lines += f.open;
        ++places[place[i] = talk::place_of(t.folder)];
        std::string key = talk::shown_folder(t.folder);
        for (const talk::Turn& turn : t.turns)
            for (const talk::Line& l : turn) {
                const talk::Speaker& s = out->talks.speakers[l.speaker];
                if (!s.player && talk::speaker_known(s, out->words)) key += "\n" + talk::speaker_words(s, out->words);
                key += "\n" + out->words.of(l.text).words;
            }
        out->keys.push_back(lower_text(key));
    }
    for (const auto& [name, n] : places) out->places.push_back(name);
    std::ranges::stable_sort(out->places, [&](const std::string& a, const std::string& b) {
        return std::pair(a.empty(), places[b]) < std::pair(b.empty(), places[a]);
    });
    for (const std::string& p : place) out->place.push_back(static_cast<uint32_t>(std::ranges::find(out->places, p) - out->places.begin()));
    out->order.resize(list.size());
    std::iota(out->order.begin(), out->order.end(), 0u);
    std::ranges::stable_partition(out->order, [&](uint32_t i) { return out->facts[i].open != 0; });
    return out;
}

namespace {

bool shown(const TalkBook& book, const TalkQuery& q, uint32_t i, bool any_kind = false, bool any_place = false) {
    return (!q.readable || book.facts[i].open) && (any_kind || q.kind < 0 || static_cast<int>(book.talks.list[i].kind) == q.kind) &&
           (any_place || q.place < 0 || static_cast<int>(book.place[i]) == q.place);
}

} // namespace

std::vector<uint32_t> view_talks(const TalkBook& book, const TalkQuery& q) {
    using By = LinkSearch::By;
    std::vector<uint32_t> number, says, found, linked;
    if (q.search.by == By::Link) return {};   // of an item, a map...: none names a dialog
    for (const chat::TextPiece& t : q.search.link.texts)
        if (t.text) linked.push_back(t.text);
    for (const uint32_t i : book.order) {
        if (!shown(book, q, i)) continue;
        const Talk& t = book.talks.list[i];
        if (q.search.by == By::OtherLink) {
            if (says_text(t, linked)) found.push_back(i);
        } else if (q.search.by == By::Id && t.id == q.search.id) {
            number.push_back(i);
        } else if (q.search.by == By::Id && says_text(t, {q.search.id})) {
            says.push_back(i);
        } else if (std::ranges::all_of(q.search.words, [&](const std::string& w) { return book.keys[i].find(w) != std::string::npos; })) {
            found.push_back(i);
        }
    }
    number.insert(number.end(), says.begin(), says.end());
    number.insert(number.end(), found.begin(), found.end());
    return number;
}

std::vector<TalkGroup> talk_groups(const TalkBook& book, const TalkQuery& q) {
    std::vector<size_t> kinds(talk::kKinds), places(book.places.size());
    size_t all_kinds = 0, all_places = 0;
    for (uint32_t i = 0; i < book.facts.size(); ++i) {
        if (shown(book, q, i, true)) ++all_kinds, ++kinds[static_cast<size_t>(book.talks.list[i].kind)];
        if (shown(book, q, i, false, true)) ++all_places, ++places[book.place[i]];
    }
    std::vector<TalkGroup> out;
    out.push_back({.label = "Kind", .head = true});
    out.push_back({.label = "All kinds", .count = all_kinds, .current = q.kind < 0});
    using enum talk::Kind;
    for (const talk::Kind kind : {Story, MetaEvent, Event, Battle, Greeting, Ambient, Other}) {   // as the game ranks them
        const int k = static_cast<int>(kind);
        const size_t n = kinds[static_cast<size_t>(kind)];
        if (n || q.kind == k) out.push_back({.label = talk::kind_name(kind), .count = n, .current = q.kind == k, .kind = k});
    }
    out.push_back({.label = "Place", .head = true, .by_place = true});
    out.push_back({.label = "All places", .count = all_places, .current = q.place < 0, .by_place = true});
    for (size_t i = 0; i < places.size(); ++i) {
        const int p = static_cast<int>(i);
        if (!places[i] && q.place != p) continue;
        out.push_back({.label = book.places[i].empty() ? "Name not known" : book.places[i], .count = places[i], .current = q.place == p, .place = p, .by_place = true});
    }
    return out;
}

// ---------------------------------------------------------------- tool --

struct TalkTool::Impl {
    std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>>(false);   ///< of the reading under way
    std::shared_ptr<std::atomic<size_t>> packs = std::make_shared<std::atomic<size_t>>(0);
    ToolWorker worker;
    ~Impl() { *stop = true; }
};

TalkTool::Host TalkTool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    // String keys loaded later open more lines: that is another archive to this window.
    h.archive = [] { return archive_generation() << 32 | skeys::key_count(); };
    h.source = [] { return content_tree_dat_source(); };
    return h;
}

TalkTool::TalkTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR id) { timer(id); };
}

TalkTool::~TalkTool() = default;

void TalkTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

void TalkTool::start() {
    read();
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
}

void TalkTool::read() {
    *impl_->stop = true;   // one of an archive that was closed
    impl_->stop = std::make_shared<std::atomic<bool>>(false);
    impl_->packs = std::make_shared<std::atomic<size_t>>(0);
    ++generation_;
    archive_ = host_.archive();
    book_.reset();
    rows_.clear();
    groups_.clear();
    error_.clear();
    query_.kind = query_.place = -1;
    reading_ = false;
    open_row(-1);
    std::shared_ptr<ContentTreeSource> source = host_.source();
    if (!source) {
        error_ = "Open Gw2.dat first (File menu). The dialogs are read from it.";
        return emit(~0u);
    }
    reading_ = true;
    packs_total_ = source->packs();
    impl_->worker.set_timer(kProgressTimer, kProgressMs);
    emit(~0u);
    impl_->worker.run([this, source, generation = generation_, stop = impl_->stop, packs = impl_->packs]() -> ToolWorker::Done {
        const double t = now_ms();
        const auto stopped = [&] { return stop->load(); };
        std::shared_ptr<const TalkBook> book;
        std::string error;
        try {
            talk::Talks talks = talk::load_talks([&](uint32_t pack) { return source->read_pack(pack); }, [&](size_t done) { *packs = done; }, stopped);
            error = talks.error;
            if (!talks.list.empty()) {
                talk::Words words = talk::read_words(talks, source->texts, stopped);
                book = make_talk_book(std::move(talks), std::move(words), stopped);
            }
        } catch (const std::exception& e) {
            book.reset();
            error = std::string("The dialogs did not read: ") + e.what();
        }
        return [this, book, error, generation, ms = now_ms() - t] {
            if (generation != generation_) return;
            reading_ = false;
            read_ms_ = ms;
            book_ = book, error_ = error;
            if (!book_) return emit(~0u);
            // Most are locked: the ones to read come first. Where none can be read, all are there.
            query_.readable = book_->readable != 0 && book_->readable * 4 < book_->facts.size() * 3;
            list();
        };
    });
}

void TalkTool::list() {
    if (!book_) return emit(Rows | Status);
    if (show_waiting()) return;
    rows_ = view_talks(*book_, query_);
    groups_ = talk_groups(*book_, query_);
    const auto at = picked_at_ < 0 ? rows_.end() : std::ranges::find(rows_, static_cast<uint32_t>(picked_at_));
    picked_row_ = at == rows_.end() ? -1 : static_cast<int>(at - rows_.begin());
    emit(Rows | Status | Side);
    if (picked_row_ < 0) open_row(rows_.empty() ? -1 : 0);
}

void TalkTool::search(const std::string& typed) {
    wait_.clear();
    if (typed == typed_) return;
    typed_ = typed;
    query_.search = parse_link_search(typed);
    for (std::string& w : query_.search.words) w = lower_text(w);
    if (!typed.empty()) picked_at_ = -1;   // the first one found opens, not the one before
    list();
}

void TalkTool::only_readable(bool on) {
    if (on == query_.readable) return;
    query_.readable = on;
    list();
}

void TalkTool::pick_group(int at) {
    if (at < 0 || static_cast<size_t>(at) >= groups_.size() || groups_[static_cast<size_t>(at)].head) return;
    const TalkGroup& g = groups_[static_cast<size_t>(at)];
    (g.by_place ? query_.place : query_.kind) = g.by_place ? g.place : g.kind;
    list();
}

std::optional<character::FavoriteThing> TalkTool::picked_thing() const {
    if (!book_ || picked_at_ < 0) return std::nullopt;
    std::string name = picked_.title;
    if (picked_row_ >= 0) {
        const Row r = row(static_cast<size_t>(picked_row_));
        name = r.nameless ? std::string() : r.title;   // a favorite without a name shows its number
    }
    return favorite_thing(favorite::kDialog, favorite_id(picked_.id), name, 0);
}

void TalkTool::show_favorite(const std::string& kind, int64_t id) {
    wait_.ask(kind, id);
    if (book_) list();
}

bool TalkTool::show_waiting() {
    const auto want = wait_.take();
    if (!want) return false;
    const auto& all = book_->talks.list;
    const auto it = std::ranges::find(all, favorite_number(want->second), [](const auto& x) { return x.id; });
    if (it == all.end()) return wait_.missing(*want), false;
    const auto at = static_cast<uint32_t>(it - all.begin());
    const auto view = [&] { rows_ = view_talks(*book_, query_); };
    view();
    if (!std::ranges::count(rows_, at)) {
        typed_.clear();
        query_ = {};
        view();
    }
    groups_ = talk_groups(*book_, query_);
    open_row(static_cast<int>(std::ranges::find(rows_, at) - rows_.begin()));
    emit(Rows | Status | Side | Top);
    return true;
}

TalkTool::Row TalkTool::row(size_t at) const {
    Row out;
    if (at >= rows_.size()) return out;
    const Talk& t = book_->talks.list[rows_[at]];
    const Facts& f = book_->facts[rows_[at]];
    out.id = t.id;
    out.locked = f.open == 0;
    for (const talk::Turn& turn : t.turns)
        for (const talk::Line& l : turn)
            if (out.title.empty()) out.title = book_->words.of(l.text).words;
    const std::string who = who_speaks(*book_, t), where = talk::shown_folder(t.folder);
    out.nameless = out.title.empty() && who.empty();
    if (out.title.empty()) out.title = !who.empty() ? who : f.lines ? "Locked" : "No lines";
    else if (!who.empty()) out.about = who + kDot;
    if (!where.empty()) out.about += where + kDot;
    out.about += count_of(t.turns.size(), "line", "lines");   // as they are heard: one of each turn
    if (f.locked) out.about += out.locked ? ", locked" : ", some locked";
    return out;
}

void TalkTool::pick(int row) {
    wait_.clear();
    open_row(row);
}

void TalkTool::open_row(int row) {
    const bool there = book_ && row >= 0 && static_cast<size_t>(row) < rows_.size();
    picked_row_ = there ? row : -1;
    picked_at_ = there ? static_cast<int64_t>(rows_[static_cast<size_t>(row)]) : -1;
    picked_ = {};
    if (there) {
        const Talk& t = book_->talks.list[static_cast<size_t>(picked_at_)];
        const Facts& f = book_->facts[static_cast<size_t>(picked_at_)];
        picked_.any = true;
        picked_.id = t.id;
        picked_.title = who_speaks(*book_, t);
        if (picked_.title.empty()) picked_.title = f.lines ? "Speaker not known" : "No lines";
        picked_.line = "Dialog " + std::to_string(t.id) + kDot + talk::kind_name(t.kind);
        if (const std::string where = talk::shown_folder(t.folder); !where.empty()) picked_.line += kDot + where;
        if (t.again_max >= 0.5f) picked_.line += std::string(kDot) + "can play again " + talk::again_words(t);
        picked_.says = talk::script(book_->talks, t, book_->words);
        if (!f.lines) picked_.note = "This dialog has no lines in the game files.";
        else if (f.locked)
            picked_.note = std::string(f.open ? "Some lines are" : "This dialog is") + " locked: the text is in the game file, but only the running game gets the key.";
    }
    emit(Detail);
}

void TalkTool::open_object() const {
    if (picked_at_ >= 0) host_.open_object(book_->talks.list[static_cast<size_t>(picked_at_)].place);
}

void TalkTool::hear(int say) const {
    if (say >= 0 && static_cast<size_t>(say) < picked_.says.size() && picked_.says[static_cast<size_t>(say)].text)
        host_.open_spoken(picked_.says[static_cast<size_t>(say)].text);
}

// --------------------------------------------------------------- the rest --

void TalkTool::timer(uintptr_t id) {
    if (id == kProgressTimer) {
        if (!reading_) return;
        impl_->worker.set_timer(kProgressTimer, kProgressMs);
        return emit(Status);
    }
    if (id != kWatchTimer) return;
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
    if (host_.archive() != archive_) read();
}

float TalkTool::progress() const {
    return reading_ && packs_total_ ? std::min(1.0f, static_cast<float>(*impl_->packs) / static_cast<float>(packs_total_)) : -1.0f;
}

std::string TalkTool::status() const {
    if (reading_) return "Reading the dialogs...";
    if (!error_.empty()) return error_;
    if (!book_) return {};
    if (!wait_.gone().empty()) return wait_.gone();
    const size_t all = book_->facts.size();
    std::string out = rows_.size() == all ? count_of(all, "dialog", "dialogs") : format_count(rows_.size()) + " of " + count_of(all, "dialog", "dialogs");
    const std::string of = " of " + count_of(book_->lines, "line", "lines") + " can be read, ";
    return out + kDot + (book_->open_lines ? format_count(book_->open_lines) + of + "the rest are locked" : "none" + of + "they are locked");
}

std::string TalkTool::empty_text() const {
    if (reading_) return "Reading the dialogs...";
    if (!error_.empty()) return error_;
    using By = LinkSearch::By;
    const auto& s = query_.search;
    if (s.by == By::OtherLink && !s.link.ok) return "This is not a chat link that can be read.";
    if (s.by == By::Link || (s.by == By::OtherLink && s.link.texts.empty())) return "This link is not of a text.";
    if (query_.readable) return "Nothing to read here. Turn off \"Readable\" to see the locked ones too.";
    return "Nothing matches.";
}

} // namespace castlemist::ui::shell
