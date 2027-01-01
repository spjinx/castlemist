/// @file
/// @brief In-game books out of the content packs (castlemist/format/books.h).

#include "castlemist/format/books.h"

#include "content_pack_view.h"

#include <iterator>
#include <map>
#include <unordered_map>

namespace castlemist::book {
namespace {

namespace cs = castlemist::cschema;
using cs::Pack, cs::Ref, cs::kNoRef;

enum Type : uint32_t { kAchievement = 0, kItem = 35 };

struct Achievement {
    Ref progress = kNoRef;
    uint32_t id = 0, name_text = 0;
};
struct Part {
    std::vector<Book> books;
    std::vector<Ref> progress;   ///< by book
    std::vector<Achievement> achievements;
    std::vector<BookItem> items;
};

Part read_part(const Pack& p, uint32_t number) {
    Part out;
    for (uint32_t row = 0; row < p.rows().size(); ++row) {
        switch (p.rows()[row].type) {
        case kBookType: {
            Book b;
            b.place = {cs::CONTENT_ROOT_FILE_ID + number, p.rows()[row].offset};
            b.id = p.u32(row, 20);
            b.body_text = p.u32(row, 40), b.title_text = p.u32(row, 44);
            b.part_texts = p.words(row, 72, 80);
            std::erase(b.part_texts, 0u);
            out.books.push_back(std::move(b));
            out.progress.push_back(p.link(row, 48));
            break;
        }
        case kAchievement:
            if (const Ref r = p.link(row, 72); r != kNoRef) out.achievements.push_back({r, p.u32(row, 40), p.u32(row, 104)});
            break;
        case kItem:
            if (const uint32_t name = p.u32(row, 128)) out.items.push_back({p.u32(row, 40), name});
            break;
        default: break;
        }
    }
    return out;
}

/// To compare names: small letters, without quotation marks.
std::string name_key(std::string s) {
    std::erase(s, '"');
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

} // namespace

Books load_books(const cs::ReadContentPack& read_pack, const std::function<void(size_t)>& progress, const std::function<bool()>& stop) {
    Books out;
    auto got = cs::read_pack_parts<Part>(read_pack, read_part, progress, stop);
    out.error = std::move(got.error), out.stopped = got.stopped;
    if (got.parts.empty()) return out;

    std::unordered_map<Ref, Achievement> by_progress;   // the lowest id of a progress with several
    for (const Part& p : got.parts)
        for (const Achievement& a : p.achievements) {
            const auto [it, first] = by_progress.emplace(a.progress, a);
            if (!first && a.id < it->second.id) it->second = a;
        }
    for (Part& p : got.parts) {
        for (size_t i = 0; i < p.books.size(); ++i)
            if (const auto it = by_progress.find(p.progress[i]); p.progress[i] != kNoRef && it != by_progress.end())
                p.books[i].achievement = it->second.id, p.books[i].achievement_text = it->second.name_text;
        std::ranges::move(p.books, std::back_inserter(out.list));
        out.items.insert(out.items.end(), p.items.begin(), p.items.end());
    }
    std::ranges::sort(out.list, {}, &Book::id);
    std::ranges::sort(out.items, {}, [](const BookItem& i) { return std::pair{i.name_text, i.id}; });
    if (out.list.empty()) out.error = "This archive has no books.";
    return out;
}

std::vector<BookText> read_books(const std::vector<Book>& list, const cmap::TextSource& source, const std::function<bool()>& stop) {
    // By number, so each text file is read once.
    std::map<uint32_t, cmap::GameText> texts;
    for (const Book& b : list) {
        texts[b.title_text], texts[b.body_text], texts[b.achievement_text];
        for (const uint32_t t : b.part_texts) texts[t];
    }
    cmap::GameTexts reader(source);
    for (auto& [number, text] : texts) {
        if (stop && stop()) return {};
        text = reader.read_lines(number);
    }
    std::vector<BookText> out(list.size());
    for (size_t i = 0; i < list.size(); ++i) {
        const Book& b = list[i];
        BookText& t = out[i];
        t.title = cmap::clean_text_name(texts[b.title_text].text);
        if (texts[b.title_text].locked) t.title_locked = b.title_text;
        t.achievement = cmap::clean_text_name(texts[b.achievement_text].text);
        std::vector<uint32_t> parts{b.body_text};
        if (!b.body_text) parts = b.part_texts;
        for (const uint32_t part : parts) {
            const cmap::GameText& g = texts[part];
            if (g.locked && !t.text_locked) t.text_locked = part;
            if (g.text.empty()) continue;
            if (!t.text.empty()) t.text += "\n\n";
            t.text += g.text;
        }
        // Three of the game's books have the two the wrong way round: a page as title, the title as text.
        if (const std::string& page = texts[b.title_text].text; t.title.empty() && !page.empty() && t.text.size() < page.size())
            if (std::string title = cmap::clean_text_name(t.text); !title.empty() && t.text.find('\n') == std::string::npos) {
                t.title = std::move(title);
                t.text = page;
            }
    }
    return out;
}

void find_book_items(const Books& books, std::vector<BookText>& texts, const cmap::TextSource& source, const std::function<bool()>& stop) {
    const size_t n = std::min(books.list.size(), texts.size());
    std::unordered_map<std::string, std::vector<size_t>> wanted;
    for (size_t i = 0; i < n; ++i) {
        const uint32_t number = books.list[i].title_text;
        const auto it = std::ranges::lower_bound(books.items, number, {}, &BookItem::name_text);
        if (number && it != books.items.end() && it->name_text == number) texts[i].item = it->id;
        else if (!texts[i].title.empty()) wanted[name_key(texts[i].title)].push_back(i);
    }
    cmap::GameTexts reader(source);
    uint32_t number = 0;
    const std::vector<size_t>* same = nullptr;
    for (const BookItem& item : books.items) {
        if (item.name_text != number) {
            if (stop && stop()) return;
            number = item.name_text;
            const auto it = wanted.find(name_key(cmap::clean_text_name(reader.read_lines(number).text)));
            same = it == wanted.end() ? nullptr : &it->second;
        }
        if (!same) continue;
        for (const size_t i : *same)
            if (!texts[i].item || item.id < texts[i].item) texts[i].item = item.id;
    }
}

std::string shown_title(const BookText& t) {
    if (!t.title.empty()) return t.title;
    return t.title_locked ? "Locked (text " + std::to_string(t.title_locked) + ")" : "No title";
}

std::string no_text_reason(const BookText& t) {
    if (t.readable()) return {};
    return t.text_locked ? "Locked (text " + std::to_string(t.text_locked) + ")" : "This book has no text in the game files.";
}

} // namespace castlemist::book
