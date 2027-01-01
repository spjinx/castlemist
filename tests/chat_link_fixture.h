/// @file
/// @brief A small content database with one object of every kind that has a chat link.

#pragma once

#include "content_pack_fixture.h"

#include "castlemist/format/chat_link.h"
#include "castlemist/format/chat_link_list.h"

#include <algorithm>
#include <bit>

namespace castlemist::test {

/// Item 100 is what recipe 300 makes, and points at achievement 800 in the other pack; item 101
/// is an upgrade; item 102 is in a folder for tests. Skill 501, whose part does it too, points
/// at skin 200 and at item 101. Map point 400 is a waypoint of map 15.
struct LinkContent {
    std::vector<PackFolder> folders{{u"Gw2", std::nullopt}, {u"Gw2.Common", 0u}, {u"Gw2.Common.Test", 1u}};
    std::vector<uint8_t> root = pack(0).write(
        {
            {35, 1, u"", 1, 100, std::nullopt, {}, {{60, 1, 3}}, {{44, 24}, {96, 5}, {116, 80}}},
            {35, 1, u"", 2, 101, std::nullopt, {}, {}, {{44, 23}, {96, 2}}},
            {35, 2, u"", 3, 102, std::nullopt, {}, {}, {{44, 22}, {96, 0}}},
            {66, 1, u"", 4, 200},
            {12, 1, u"", 5, 300, std::nullopt, {}, {{64, 0, 0}}},
            {45, 1, u"", 6, 15},
            {52, 1, u"", 7, 400, std::nullopt, {}, {{56, 0, 5}}, {{68, 1}}},
            {64, 1, u"", 8, 500},
        },
        folders, 110);
    std::vector<uint8_t> second = pack(1).write(
        {
            {64, 1, u"", 11, 501, std::nullopt, {}, {{60, 0, 3}, {64, 0, 1}}},
            {77, 1, u"", 12, 600},
            {51, 1, u"", 13, 700},
            {0, 1, u"", 14, 800},
            {106, 1, u"", 15, 0, 0u, {}, {{60, 0, 3}, {64, 1, 0}}},
            {106, 1, u"", 77, 0, std::nullopt, {}, {{60, 0, 0}}},
        },
        folders);

    std::vector<uint8_t> read(uint32_t file_id) const {
        if (file_id == cschema::CONTENT_ROOT_FILE_ID) return root;
        if (file_id == cschema::CONTENT_ROOT_FILE_ID + 1) return second;
        return {};
    }
    chat::LinkListLoad load() const {
        return chat::load_link_list([this](uint32_t id) { return read(id); }, {}, {}, nullptr, "Gw2\nGw2.Common\nGw2.Common.Test\n");
    }

private:
    static PackWriter pack(uint32_t at) {
        PackWriter w;
        w.object_bytes = 128;
        w.pack = at;
        return w;
    }
};

/// Texts as the archive stores them, some of them locked. Texts and keys are made up.
/// The numbers start at @p first (a multiple of 8): a key that opened one stays for the whole
/// run of the program, so each test takes its own.
struct LinkTexts {
    uint32_t first;
    static constexpr uint64_t kNameKey = 0x0123456789ABCDEFull, kAboutKey = 0xFEDCBA9876543210ull, kSuffixKey = 0x1122334455667788ull,
                              kUpgradeKey = 0x99AABBCCDDEEFF01ull;
    enum : uint32_t { Zero, Name, About, Suffix, Plain, Upgrade, Marked, Secret };

    /// A record of packed letters under a key, the way the game packs one.
    static std::vector<uint8_t> locked(const std::wstring& text, uint64_t key) {
        static const std::wstring table = L"0123456strnum()[]<>%#/:-'\" ,.!\n";
        uint32_t base = 0xffff, high = 0;
        for (wchar_t c : text)
            if (table.find(c) == std::wstring::npos) base = std::min<uint32_t>(base, c);
        std::vector<uint32_t> symbols;
        for (wchar_t c : text) {
            const size_t at = table.find(c);
            symbols.push_back(at == std::wstring::npos ? c - base + 0x20 : static_cast<uint32_t>(at) + 1);
            high = std::max(high, symbols.back());
        }
        const auto bits = static_cast<uint8_t>(std::bit_width(high));
        std::vector<uint8_t> payload((symbols.size() * bits + 7) / 8, 0);
        for (size_t i = 0; i < symbols.size() * bits; ++i)
            if (symbols[i / bits] >> (i % bits) & 1) payload[i / 8] |= static_cast<uint8_t>(1u << (i % 8));
        scramble(payload, key);
        std::vector<uint8_t> out(6 + payload.size());
        out[0] = static_cast<uint8_t>(out.size());
        out[2] = static_cast<uint8_t>(base), out[3] = static_cast<uint8_t>(base >> 8), out[4] = bits;
        std::copy(payload.begin(), payload.end(), out.begin() + 6);
        return out;
    }
    static std::vector<uint8_t> open(const std::wstring& text) {
        std::vector<uint8_t> out{static_cast<uint8_t>(6 + 2 * text.size()), 0, 0, 0, 16, 0};
        for (wchar_t c : text) out.push_back(static_cast<uint8_t>(c)), out.push_back(static_cast<uint8_t>(c >> 8));
        return out;
    }
    static std::vector<uint8_t> file() {
        std::vector<uint8_t> out{'s', 't', 'r', 's'};
        for (const auto& r : {open(L"zero"), locked(L"Old Lamp", kNameKey), locked(L"It glows a little.<br>Keep it dry.", kAboutKey),
                              locked(L"of the Lantern", kSuffixKey), open(L"Iron Plate"), locked(L"Quiet Gem", kUpgradeKey),
                              open(L"Hello, friend[s]"), locked(L"Nobody knows", 0x55AA55AA55AA55AAull)})
            out.insert(out.end(), r.begin(), r.end());
        return out;
    }
    cmap::TextSource source() const {
        cmap::TextSource s;
        s.manifest.per_file = 8;
        s.manifest.languages = {std::vector<uint32_t>(first / 8 + 1, 0)};
        s.manifest.languages[0].back() = 70;
        s.read = [](uint32_t id) { return id == 70 ? file() : std::vector<uint8_t>(); };
        return s;
    }
    uint32_t at(uint32_t which) const { return first + which; }

private:
    // The game's own cipher. It is its own opposite.
    static void scramble(std::vector<uint8_t>& bytes, uint64_t key) {
        uint32_t w[5];
        for (int i = 0; i < 5; ++i) w[i] = static_cast<uint32_t>(i % 2 ? key >> 32 : key);
        const auto [a, b, c, d, e] = w;
        const uint32_t t = a - 1615554381u, v15 = std::rotl(t, 5) + b + 1722862861u, v16 = std::rotl(t, 30);
        const uint32_t v17 = ((~(t & 0x22222222u)) & 0x7BF36AE2u) - 214083945u + c + std::rotl(v15, 5);
        const uint32_t v18 = (v15 & (v16 ^ 0x59D148C0u)) ^ 0x59D148C0u, v19 = std::rotl(v15, 30);
        const uint32_t v20 = v18 - 696916869u + d + std::rotl(v17, 5);
        const uint32_t words[5] = {a + std::rotl(v20, 5) + e + (v16 ^ (v17 & (v19 ^ v16))) - 1269579175u, b + v20, c + std::rotl(v17, 30), d + v19, e + v16};
        uint8_t k[20], s[256];
        std::memcpy(k, words, sizeof k);
        for (int i = 0; i < 256; ++i) s[i] = static_cast<uint8_t>(i);
        for (int i = 0, j = 0; i < 256; ++i) {
            j = (j + s[i] + k[i % 20]) & 0xFF;
            std::swap(s[i], s[j]);
        }
        int x = 0, y = 0;
        for (uint8_t& v : bytes) {
            x = (x + 1) & 0xFF;
            y = (y + s[x]) & 0xFF;
            std::swap(s[x], s[y]);
            v ^= s[(s[x] + s[y]) & 0xFF];
        }
    }
};

/// What the links of builds, objectives and items with locked names point at.
/// Skills 900 and 901, traits 950 and 951; palette number 77 is a ranger's utility skill 900, 78 a
/// revenant's heal: 900 with legend 1, 901 with legend 2. Specialization 8, pet 5, objective 6 of
/// map 38. Item 100 has the locked name and description of @p texts, upgrade 101 the suffix.
struct LinkFactsContent {
    LinkTexts texts;

    std::vector<uint8_t> read(uint32_t file_id) const {
        if (file_id != cschema::CONTENT_ROOT_FILE_ID) return {};
        PackWriter w;
        w.object_bytes = 512;
        std::vector<PackPointer> spec{{88, 0, 6, 104}};
        for (uint32_t i = 0; i < 9; ++i) spec.push_back({104 + 8 * i, 0, 2 + i % 2});
        std::vector<PackObject> objects{
                {64, 0, u"", 1, 900},
                {64, 0, u"", 2, 901},
                {77, 0, u"", 3, 950},
                {77, 0, u"", 4, 951},
                // One block with two entries; the second has a condition and does not count.
                {65, 0, u"", 5, 77, std::nullopt, {}, {{48, 0, 4, 100}, {108, 0, 4, 200}, {200, 0, 0}, {312, 0, 1}, {320, 0, 0}},
                 {{56, 1}, {100, 4}, {104, 17}, {116, 2}}},
                {65, 0, u"", 6, 78, std::nullopt, {}, {{48, 0, 5, 100}, {108, 0, 5, 200}, {200, 0, 0}, {312, 0, 1}},
                 {{56, 1}, {100, 9}, {104, 2}, {116, 2}, {200 + 36, 15}, {312 + 36, 16}}},
                {386, 0, u"", 7, 8, std::nullopt, {}, spec, {{96, 9}}},
                {10, 0, u"", 8, 5, std::nullopt, {}, {{72, 0, 8}}},
                {67, 0, u"", 9, 0, std::nullopt, {}, {}, {{404, texts.at(LinkTexts::Plain)}}},
                {82, 0, u"", 10, 6, std::nullopt, {}, {{96, 0, 10}, {104, 0, 11}}, {{64, texts.at(LinkTexts::Plain)}}},
                {45, 0, u"", 11, 38},
                {63, 0, u"", 12, 0, std::nullopt, {}, {}, {{48, texts.at(LinkTexts::Marked)}}},
                {35, 0, u"", 13, 100, std::nullopt, {}, {},
                 {{44, 24}, {96, 5}, {128, texts.at(LinkTexts::Name)}, {132, texts.at(LinkTexts::About)}}},
                {35, 0, u"", 14, 101, std::nullopt, {}, {{48, 0, 13, 160}},
                 {{44, 23}, {128, texts.at(LinkTexts::Upgrade)}, {168, texts.at(LinkTexts::Suffix)}}},
        };
        // Items by which the game's name field is known to be where it was.
        for (const cmap::TextNameAnchor& a : cmap::text_name_anchors())
            if (a.type == 35)
                objects.push_back({35, 0, u"", static_cast<uint32_t>(objects.size() + 1), a.id, std::nullopt, {}, {},
                                   {{0, static_cast<uint32_t>(a.guid)}, {4, static_cast<uint32_t>(a.guid >> 32)}, {16, 35}, {44, 24}, {128, a.text}}});
        return w.write(objects, {{u"Gw2", std::nullopt}}, 387);
    }
    chat::LinkListLoad load() const {
        return chat::load_link_list([this](uint32_t id) { return read(id); });
    }
    /// A link to item 100 with upgrade 101, as the game makes it: with a key for each locked text.
    static std::string item_link(uint64_t name = LinkTexts::kNameKey) {
        std::vector<uint8_t> p{0x02, 1, 100, 0, 0, 0x40 | 0x10 | 0x08 | 0x04 | 0x02, 101, 0, 0, 0};
        for (uint64_t key : {name, LinkTexts::kAboutKey, LinkTexts::kSuffixKey, LinkTexts::kUpgradeKey})
            for (int i = 0; i < 8; ++i) p.push_back(static_cast<uint8_t>(key >> (8 * i)));
        return chat::wrap_link(p);
    }
};

} // namespace castlemist::test
