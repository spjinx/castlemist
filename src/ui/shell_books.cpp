/// @file
/// @brief Tools > Books behind the shell's window (castlemist/ui/shell_books.h).

#include "castlemist/ui/shell_books.h"

#include "detail/app_state.h"
#include "detail/entry_picture.h"
#include "detail/texture_gallery.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <fstream>
#include <numeric>
#include <random>

#include "castlemist/format/chat_link.h"
#include "castlemist/ui/shell_web.h"

namespace castlemist::ui::shell {

using book::Book;
using book::BookText;

namespace {

constexpr UINT_PTR kWatchTimer = 1, kProgressTimer = 2;
constexpr int kSoundJob = 1;
constexpr UINT kWatchMs = 1000, kProgressMs = 100;
constexpr const char* kDot = " \xC2\xB7 ";

double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool has_all(const std::string& in, const std::vector<std::string>& words) {
    return std::ranges::all_of(words, [&](const std::string& w) { return in.find(w) != std::string::npos; });
}

std::string count_of(size_t n, const char* one, const char* many) { return format_count(n) + " " + (n == 1 ? one : many); }

} // namespace

// ---------------------------------------------------------------- pure --

std::shared_ptr<const BookShelf> make_shelf(book::Books books, std::vector<BookText> texts, const BookPress& press, const std::function<bool()>& stop) {
    auto out = std::make_shared<BookShelf>();
    const size_t n = books.list.size();
    out->books = std::move(books), out->texts = std::move(texts);
    out->texts.resize(n);
    out->pages.resize(n), out->titles.resize(n), out->words.resize(n);
    for (size_t i = 0; i < n; ++i) {
        if (stop && stop()) return nullptr;
        const BookText& t = out->texts[i];
        out->titles[i] = lower_text(t.title);
        if (!t.readable()) continue;
        const std::vector<book::Block> blocks = book::read_book_text(t.text);
        out->words[i] = lower_text(book::plain_book_text(blocks));
        out->pages[i] = static_cast<uint32_t>(press.lay(blocks)->count());
        ++out->readable;
    }
    out->by_title.resize(n);
    std::iota(out->by_title.begin(), out->by_title.end(), 0u);
    // A title in quotes or with a "(" goes by its first letter.
    std::vector<std::string_view> by(n);
    for (size_t i = 0; i < n; ++i) {
        by[i] = out->titles[i];
        by[i].remove_prefix(std::min(by[i].find_first_not_of(" \"'([-*"), by[i].size()));
    }
    std::ranges::stable_sort(out->by_title, {}, [&](uint32_t i) { return std::pair(by[i].empty(), by[i]); });
    return out;
}

std::vector<uint32_t> view_books(const BookShelf& shelf, const BookQuery& q, const std::vector<uint32_t>& items) {
    using By = LinkSearch::By;
    std::vector<uint32_t> number, title, text;
    if (q.search.by == By::OtherLink) return {};
    for (const uint32_t i : shelf.by_title) {
        if (q.readable && !shelf.texts[i].readable()) continue;
        if (q.search.by == By::Link) {
            if (q.search.kind == chat::kItemLinks && i < items.size() && items[i] && items[i] == q.search.id) title.push_back(i);
        } else if (q.search.by == By::Id && shelf.books.list[i].id == q.search.id) {
            number.push_back(i);
        } else if (has_all(shelf.titles[i], q.search.words)) {
            title.push_back(i);
        } else if (has_all(shelf.titles[i] + "\n" + shelf.words[i], q.search.words)) {
            text.push_back(i);
        }
    }
    number.insert(number.end(), title.begin(), title.end());
    number.insert(number.end(), text.begin(), text.end());
    return number;
}

// ---------------------------------------------------------------- tool --

struct BookTool::Impl {
    std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>>(false);   ///< of the reading under way
    std::shared_ptr<std::atomic<size_t>> packs = std::make_shared<std::atomic<size_t>>(0);
    std::minstd_rand chance{std::random_device{}()};
    ToolWorker worker;
    ~Impl() { *stop = true; }
};

BookTool::Host BookTool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.archive = [] { return archive_generation(); };
    h.source = [] { return content_tree_dat_source(); };
    h.file = [](Gw2Dat* dat, uint32_t file) {
        uint32_t base = 0, row = 0;
        if (!dat || !mft_row_of_file_id(*dat, file, base, row)) return std::vector<uint8_t>();
        std::ifstream in(dat->file_info.file_path, std::ios::binary);
        return gallery::read_whole(in, dat->mft_data_list[row]);
    };
    h.sound = [](Gw2Dat* dat, uint32_t file) {
        uint32_t base = 0, row = 0;
        if (!dat || !mft_row_of_file_id(*dat, file, base, row)) return snd::Pcm();
        return look_at_entry(*dat, row, true).sound;
    };
    h.play = [](snd::Pcm&& sound) { snd::play_voice(std::move(sound)); };
    h.page_sound = [] { return read_ui_pref_dword(L"BookPageSound").value_or(1) != 0; };
    h.keep_page_sound = [](bool on) { write_ui_pref_dword(L"BookPageSound", on ? 1 : 0); };
    return h;
}

BookTool::BookTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR id) { timer(id); };
    if (host_.page_sound) page_sound_ = host_.page_sound();
}

BookTool::~BookTool() = default;

void BookTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

void BookTool::start() {
    read();
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
}

void BookTool::read() {
    *impl_->stop = true;   // one of an archive that was closed
    impl_->stop = std::make_shared<std::atomic<bool>>(false);
    impl_->packs = std::make_shared<std::atomic<size_t>>(0);
    ++generation_;
    archive_ = host_.archive();
    shelf_.reset();
    items_.clear();
    rows_.clear();
    error_.clear();
    paper_ = {};
    reading_ = finding_ = false;
    open_row(-1);
    source_ = host_.source();
    if (!source_) {
        error_ = "Open Gw2.dat first (File menu). The books are read from it.";
        return emit(~0u);
    }
    reading_ = true;
    packs_total_ = source_->packs();
    impl_->worker.set_timer(kProgressTimer, kProgressMs);
    emit(~0u);
    impl_->worker.post(0, host_.dat_path(), [this, source = source_, file = host_.file, generation = generation_, stop = impl_->stop,
                                             packs = impl_->packs](Gw2Dat* dat) -> ToolWorker::Done {
        struct Got {
            std::shared_ptr<const BookShelf> shelf;
            std::shared_ptr<const BookPress> press;
            ImagePixels paper;
            std::string error;
        };
        const double t = now_ms();
        const auto stopped = [&] { return stop->load(); };
        auto got = std::make_shared<Got>();
        try {
            std::string why;
            if (const auto bytes = file(dat, book::kPaperFile); !web_decode_image(bytes.data(), bytes.size(), got->paper, why)) got->paper = {};
            got->press = std::make_shared<BookPress>(file(dat, book::kFontFile));
            book::Books books = book::load_books([&](uint32_t pack) { return source->read_pack(pack); }, [&](size_t done) { *packs = done; }, stopped);
            got->error = books.error;
            if (!books.list.empty()) {
                std::vector<BookText> texts = book::read_books(books.list, source->texts, stopped);
                got->shelf = make_shelf(std::move(books), std::move(texts), *got->press, stopped);
            }
        } catch (const std::exception& e) {
            got->shelf.reset();
            got->error = std::string("The books did not read: ") + e.what();
        }
        return [this, got, generation, ms = now_ms() - t] {
            if (generation != generation_) return;
            reading_ = false;
            read_ms_ = ms;
            shelf_ = got->shelf, press_ = got->press, paper_ = got->paper, error_ = got->error;
            if (!shelf_) return emit(~0u);
            // Where many are locked, the ones to read come first.
            query_.readable = shelf_->readable * 4 < shelf_->texts.size() * 3;
            emit(Art);
            list();
            find_items();
        };
    });
}

void BookTool::find_items() {
    finding_ = true;
    emit(Status);
    impl_->worker.run([this, shelf = shelf_, source = source_, generation = generation_, stop = impl_->stop]() -> ToolWorker::Done {
        std::vector<uint32_t> items;
        try {
            std::vector<BookText> texts = shelf->texts;
            book::find_book_items(shelf->books, texts, source->texts, [&] { return stop->load(); });
            for (const BookText& t : texts) items.push_back(t.item);
        } catch (const std::exception&) {   // the books are there all the same
        }
        return [this, items = std::move(items), generation] {
            if (generation != generation_) return;
            finding_ = false;
            items_ = items;
            if (query_.search.by == LinkSearch::By::Link) return list();
            show_picked();
            emit(Status);
        };
    });
}

void BookTool::list() {
    if (!shelf_) return emit(Rows | Status);
    if (show_waiting()) return;
    rows_ = view_books(*shelf_, query_, items_);
    const auto at = picked_at_ < 0 ? rows_.end() : std::ranges::find(rows_, static_cast<uint32_t>(picked_at_));
    picked_row_ = at == rows_.end() ? -1 : static_cast<int>(at - rows_.begin());
    emit(Rows | Status);
    if (picked_row_ < 0) open_row(rows_.empty() ? -1 : 0);
}

void BookTool::search(const std::string& typed) {
    wait_.clear();
    if (typed == typed_) return;
    typed_ = typed;
    query_.search = parse_link_search(typed);
    for (std::string& w : query_.search.words) w = lower_text(w);
    if (!typed.empty()) picked_at_ = -1;   // the first one found opens, not the one before
    list();
}

void BookTool::only_readable(bool on) {
    if (on == query_.readable) return;
    query_.readable = on;
    list();
}

std::optional<character::FavoriteThing> BookTool::picked_thing() const {
    if (!shelf_ || picked_at_ < 0) return std::nullopt;
    // No picture: the books have none of their own, so the window shows the book icon.
    return favorite_thing(favorite::kBook, favorite_id(shelf_->books.list[static_cast<size_t>(picked_at_)].id), picked_.title, 0);
}

void BookTool::show_favorite(const std::string& kind, int64_t id) {
    wait_.ask(kind, id);
    if (shelf_) list();
}

bool BookTool::show_waiting() {
    const auto want = wait_.take();
    if (!want) return false;
    const auto& all = shelf_->books.list;
    const auto it = std::ranges::find(all, favorite_number(want->second), [](const auto& x) { return x.id; });
    if (it == all.end()) return wait_.missing(*want), false;
    const auto at = static_cast<uint32_t>(it - all.begin());
    const auto view = [&] { rows_ = view_books(*shelf_, query_, items_); };
    view();
    if (!std::ranges::count(rows_, at)) {
        typed_.clear();
        const bool readable = query_.readable && shelf_->texts[at].readable();
        query_ = {};
        query_.readable = readable;
        view();
    }
    open_row(static_cast<int>(std::ranges::find(rows_, at) - rows_.begin()));
    emit(Rows | Status | Top);
    return true;
}

BookTool::Row BookTool::row(size_t at) const {
    Row out;
    if (at >= rows_.size()) return out;
    const uint32_t i = rows_[at];
    out.title = book::shown_title(shelf_->texts[i]);
    out.locked = shelf_->texts[i].title.empty();
    out.id = shelf_->books.list[i].id;
    if (shelf_->pages[i]) out.pages = std::to_string(shelf_->pages[i]);
    return out;
}

void BookTool::pick(int row) {
    wait_.clear();
    open_row(row);
}

void BookTool::open_row(int row) {
    const bool there = shelf_ && row >= 0 && static_cast<size_t>(row) < rows_.size();
    picked_row_ = there ? row : -1;
    picked_at_ = there ? static_cast<int64_t>(rows_[static_cast<size_t>(row)]) : -1;
    pages_.reset();
    picked_ = {};
    if (there && shelf_->texts[static_cast<size_t>(picked_at_)].readable()) {
        const auto i = static_cast<size_t>(picked_at_);
        pages_ = press_->lay(book::read_book_text(shelf_->texts[i].text));
        picked_.pages = pages_->count();
        if (const auto& words = query_.search.words; !words.empty() && !has_all(shelf_->titles[i], words))
            for (size_t p = picked_.pages; p-- > 0;)
                if (lower_text(pages_->words(p)).find(words.front()) != std::string::npos) picked_.page = p;
    }
    show_picked();
}

void BookTool::show_picked() {
    if (picked_at_ >= 0) {
        const auto i = static_cast<size_t>(picked_at_);
        const Book& b = shelf_->books.list[i];
        const BookText& t = shelf_->texts[i];
        picked_.any = true;
        picked_.title = book::shown_title(t);
        picked_.line = "Book " + std::to_string(b.id);
        if (picked_.pages) picked_.line += kDot + count_of(picked_.pages, "page", "pages");
        picked_.no_text = book::no_text_reason(t);
        if (b.achievement)
            picked_.achievement = "Reading it counts for the achievement " +
                                  (t.achievement.empty() ? std::to_string(b.achievement) : "\"" + t.achievement + "\" (" + std::to_string(b.achievement) + ")") + ".";
        if (i < items_.size() && items_[i]) {
            picked_.item = "Item " + std::to_string(items_[i]) + " has the same name.";
            picked_.link = chat::encode_id(0x02, items_[i]);
        }
        picked_.wiki = {WikiKind::Book, b.id, t.title, i < items_.size() ? items_[i] : 0};
    }
    emit(Detail | Page);
}

void BookTool::turn(int by) {
    if (!pages_) return;
    const auto to = static_cast<size_t>(std::clamp<int64_t>(static_cast<int64_t>(picked_.page) + by, 0, static_cast<int64_t>(picked_.pages) - 1));
    if (to == picked_.page) return;
    picked_.page = to;
    emit(Page);
    play_page();
}

const std::vector<uint32_t>& BookTool::page_sounds() {
    static const std::vector<uint32_t> files = [] {
        std::vector<uint32_t> out;
        for (uint32_t f = 1893355; f <= 1893378; ++f) out.push_back(f);
        return out;
    }();
    return files;
}

void BookTool::set_page_sound(bool on) {
    if (on == page_sound_) return;
    page_sound_ = on;
    if (host_.keep_page_sound) host_.keep_page_sound(on);
    emit(Status);
}

/// Another of the sounds than the last time. Softer than the game has it: it comes again and again.
void BookTool::play_page() {
    if (!page_sound_ || !host_.sound || !host_.play) return;
    size_t at = impl_->chance() % (page_sounds().size() - (last_sound_ < page_sounds().size()));
    if (at >= last_sound_) ++at;
    last_sound_ = at;
    impl_->worker.post(kSoundJob, host_.dat_path(), [this, read = host_.sound, file = page_sounds()[at]](Gw2Dat* dat) -> ToolWorker::Done {
        auto sound = std::make_shared<snd::Pcm>();
        try {
            *sound = read(dat, file);
        } catch (const std::exception&) {   // the page turns without one
        }
        for (int16_t& s : sound->samples) s = static_cast<int16_t>(s / 2);
        return [this, sound] {
            if (page_sound_ && !sound->samples.empty()) host_.play(std::move(*sound));
        };
    });
}

ripper::ImageRgba BookTool::ink(float scale) const { return pages_ ? press_->draw(*pages_, picked_.page, scale) : ripper::ImageRgba{}; }
std::string BookTool::page_words() const { return pages_ ? pages_->words(picked_.page) : std::string(); }

const std::vector<BookPicture>& BookTool::page_pictures() const {
    static const std::vector<BookPicture> none;
    return pages_ ? pages_->pictures(picked_.page) : none;
}

std::string BookTool::text() const {
    if (!pages_) return {};
    const BookText& t = shelf_->texts[static_cast<size_t>(picked_at_)];
    return (t.title.empty() ? std::string() : t.title + "\n\n") + book::plain_book_text(book::read_book_text(t.text));
}

void BookTool::open_object() const {
    if (picked_at_ >= 0) host_.open_object(shelf_->books.list[static_cast<size_t>(picked_at_)].place);
}

// --------------------------------------------------------------- the rest --

void BookTool::timer(uintptr_t id) {
    if (id == kProgressTimer) {
        if (!reading_) return;
        impl_->worker.set_timer(kProgressTimer, kProgressMs);
        return emit(Status);
    }
    if (id != kWatchTimer) return;
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
    if (host_.archive() != archive_) read();
}

float BookTool::progress() const {
    return reading_ && packs_total_ ? std::min(1.0f, static_cast<float>(*impl_->packs) / static_cast<float>(packs_total_)) : -1.0f;
}

std::string BookTool::status() const {
    if (reading_) return "Reading the books...";
    if (!error_.empty()) return error_;
    if (!shelf_) return {};
    if (!wait_.gone().empty()) return wait_.gone();
    const size_t all = shelf_->texts.size();
    std::string out = rows_.size() == all ? count_of(all, "book", "books") : format_count(rows_.size()) + " of " + count_of(all, "book", "books");
    if (all != shelf_->readable) out += kDot + format_count(all - shelf_->readable) + " cannot be read";
    if (finding_) out += std::string(kDot) + "looking for their items...";
    return out;
}

std::string BookTool::empty_text() const {
    if (reading_) return "Reading the books...";
    if (!error_.empty()) return error_;
    using By = LinkSearch::By;
    if (query_.search.by == By::OtherLink) return query_.search.link.ok ? "This link is not of an item." : "This is not a chat link that can be read.";
    if (query_.search.by == By::Link) return finding_ ? "Looking for the books' items..." : "No book has the name of this item.";
    return "Nothing matches.";
}

} // namespace castlemist::ui::shell
