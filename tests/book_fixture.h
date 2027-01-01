/// @file
/// @brief A small content database with a few in-game books, and the text files they name.

#pragma once

#include "content_pack_fixture.h"

#include "castlemist/format/books.h"

#include <string>
#include <utility>
#include <vector>

namespace castlemist::test {

/// Pack 0: book 7 "Snow" (counts for achievement 90), book 3 with its text in three parts, the
/// second of them locked, book 5 whose title and text are locked, the achievements 90 and 95 of one
/// progress. Pack 1: book 9 without any text, book 4 "Ash Diary" with a picture; items 60 (shares
/// the title's text with book 7), 62 and 61 (both called as book 4), 63 (called otherwise).
struct BookContent {
    static PackObject book(uint32_t id, uint32_t title, uint32_t body) {
        PackObject o;
        o.type = 131, o.uid = id, o.data_id = body;
        o.words = {{44, title}};
        return o;
    }
    static PackObject achievement(uint32_t id, uint32_t name, uint32_t progress_row) {
        PackObject o;
        o.type = 0, o.data_id = id;
        o.pointers = {{72, 0, progress_row}};
        o.words = {{104, name}};
        return o;
    }
    static PackObject item(uint32_t id, uint32_t name) {
        PackObject o;
        o.type = 35, o.data_id = id;
        o.words = {{128, name}};
        return o;
    }
    static std::vector<PackObject> first() {
        PackObject snow = book(7, 1, 2);
        snow.pointers = {{48, 0, 3}};
        PackObject parts = book(3, 3, 0);
        parts.pointers = {{72, 0, 1, 200}};   // the list lies behind the book's own fields
        parts.words = {{44, 3}, {80, 4}, {200, 4}, {204, 0}, {208, 9}, {212, 5}};
        PackObject progress;
        progress.type = 53;
        return {snow, parts, book(5, 9, 9), progress, achievement(95, 6, 3), achievement(90, 7, 3)};
    }
    std::vector<uint8_t> root = pack(0).write(first(), {{u"Gw2", std::nullopt}}, 200);
    std::vector<uint8_t> second = pack(1).write({book(9, 0, 0), book(4, 8, 10), item(60, 1), item(62, 11), item(61, 11), item(63, 6)}, {});

    std::vector<uint8_t> read(uint32_t file_id) const {
        if (file_id == cschema::CONTENT_ROOT_FILE_ID) return root;
        if (file_id == cschema::CONTENT_ROOT_FILE_ID + 1) return second;
        return {};
    }
    book::Books load() const {
        return book::load_books([this](uint32_t id) { return read(id); });
    }

    /// All in one file of 16 texts; number 9 is packed, so only the running game has its key.
    static cmap::TextSource texts() {
        cmap::TextSource s;
        s.manifest.per_file = 16;
        s.manifest.languages = {{70}};
        s.read = [](uint32_t) {
            const std::vector<std::wstring> all = {
                L"zero", L"Snow", L"The first <c=@flavor>snow</c> fell.<br>We *ran*.\n\n**Then** it stopped.", L"A History, in Parts",
                L"Part one.", L"Part three.", L"Other", L"Reader", L"\"Ash Diary\"", L"locked",
                L"Look:\n\n![lbracket]alt[rbracket](https://example.com/a.png)\n\nGone.", L"Ash Diary"};
            std::vector<uint8_t> b{'s', 't', 'r', 's'};
            for (size_t i = 0; i < all.size(); ++i) {
                const size_t len = 6 + all[i].size() * 2;
                for (const uint8_t v : {uint8_t(len), uint8_t(len >> 8), uint8_t(0), uint8_t(0), uint8_t(i == 9 ? 5 : 16), uint8_t(0)}) b.push_back(v);
                for (const wchar_t c : all[i]) b.push_back(uint8_t(c)), b.push_back(uint8_t(c >> 8));
            }
            return b;
        };
        return s;
    }

private:
    static PackWriter pack(uint32_t at) {
        PackWriter w;
        w.object_bytes = 512;
        w.pack = at;
        return w;
    }
};

} // namespace castlemist::test
