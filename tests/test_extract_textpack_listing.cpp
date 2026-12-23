/// @file
/// @brief The txtV variant reader (castlemist/format/text_variants.h) checks every
///        pointer and count against its chunk; the TextPack listing
///        (castlemist/extract/textpack_listing.h) stops at its character budget and
///        says how many records it left out.

#include "test_framework.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/textpack_listing.h"
#include "castlemist/format/text_variants.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace tvar = castlemist::txtvari;

namespace {

/// A txtV packfile with 64-bit pointers: vari root {array_ptr records} -> records
/// {u32 textId; array_ptr variants} -> each record's variant dwords.
struct TxtV {
    std::vector<uint8_t> b;
    size_t chunk = 0;
    size_t root = 0;
    std::vector<size_t> records;   // offset of each record

    explicit TxtV(const std::vector<std::pair<uint32_t, std::vector<uint32_t>>>& rows) {
        b = {'P', 'F', 5, 0, 0, 0, 12, 0, 't', 'x', 't', 'V'};
        chunk = b.size();
        for (char c : std::string("vari")) b.push_back(uint8_t(c));
        u32(0);
        u16(0);
        u16(16);
        u32(0);
        root = b.size();
        u32(uint32_t(rows.size()));
        zeros(8);
        point(root, b.size());
        for (const auto& r : rows) {
            records.push_back(b.size());
            u32(r.first);
            u32(uint32_t(r.second.size()));
            zeros(8);
        }
        for (size_t i = 0; i < rows.size(); ++i) {
            point(records[i] + 4, b.size());
            for (uint32_t v : rows[i].second) u32(v);
        }
        finish();
    }
    void u16(uint16_t v) {
        b.push_back(uint8_t(v));
        b.push_back(uint8_t(v >> 8));
    }
    void u32(uint32_t v) {
        for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k)));
    }
    void zeros(size_t n) { b.insert(b.end(), n, 0); }
    void put_u32(size_t at, uint32_t v) {
        for (int k = 0; k < 4; ++k) b[at + size_t(k)] = uint8_t(v >> (8 * k));
    }
    /// The array_ptr at @p field points at @p target (relative to its pointer half).
    void point(size_t field, size_t target) { set_rel(field, int64_t(target) - int64_t(field + 4)); }
    void set_rel(size_t field, int64_t rel) {
        for (int k = 0; k < 8; ++k) b[field + 4 + size_t(k)] = uint8_t(uint64_t(rel) >> (8 * k));
    }
    void finish() { put_u32(chunk + 4, uint32_t(b.size() - chunk - 8)); }
};

std::vector<std::pair<uint32_t, std::vector<uint32_t>>> sample() {
    return {{100, {101, 102}}, {200, {}}, {300, {301}}};
}

} // namespace

CM_TEST(text_variants, reads_every_record_and_its_variants) {
    TxtV p(sample());
    std::vector<tvar::VariantRecord> rows;
    CHECK(tvar::read(p.b, rows));
    CHECK_EQ(rows.size(), size_t(3));
    CHECK_EQ(rows[0].text_id, uint32_t(100));
    CHECK_EQ(rows[0].count, uint32_t(2));
    CHECK_EQ(tvar::variant_id(p.b, rows[0], 1), uint32_t(102));
    CHECK_EQ(rows[1].count, uint32_t(0));
    CHECK_EQ(tvar::variant_id(p.b, rows[2], 0), uint32_t(301));
    CHECK_EQ(tvar::variant_id(p.b, rows[2], 1), uint32_t(0));   // past the count
}

CM_TEST(text_variants, a_record_count_past_the_chunk_is_refused) {
    TxtV p(sample());
    p.put_u32(p.root, 1000000);
    std::vector<tvar::VariantRecord> rows;
    CHECK(!tvar::read(p.b, rows));
    CHECK(rows.empty());
}

CM_TEST(text_variants, a_root_pointer_outside_the_chunk_is_refused) {
    TxtV p(sample());
    p.set_rel(p.root, int64_t(1) << 40);
    std::vector<tvar::VariantRecord> rows;
    CHECK(!tvar::read(p.b, rows));
    p.set_rel(p.root, -int64_t(p.root));   // before the chunk's data
    CHECK(!tvar::read(p.b, rows));
    p.set_rel(p.root, INT64_MIN);
    CHECK(!tvar::read(p.b, rows));
}

CM_TEST(text_variants, a_variant_list_outside_the_chunk_is_refused) {
    {
        TxtV p(sample());
        p.put_u32(p.records[0] + 4, 4000000);   // count past the chunk
        std::vector<tvar::VariantRecord> rows;
        CHECK(!tvar::read(p.b, rows));
    }
    {
        TxtV p(sample());
        p.point(p.records[2] + 4, p.b.size() - 2);   // the last dword runs off the end
        std::vector<tvar::VariantRecord> rows;
        CHECK(!tvar::read(p.b, rows));
    }
    {
        // The chunk says it is longer than the file.
        TxtV p(sample());
        p.put_u32(p.chunk + 4, uint32_t(p.b.size()));
        std::vector<tvar::VariantRecord> rows;
        CHECK(!tvar::read(p.b, rows));
    }
}

CM_TEST(text_variants, a_truncated_file_never_reads_past_its_end) {
    TxtV p(sample());
    for (size_t cut = 0; cut < p.b.size(); ++cut) {
        std::vector<uint8_t> part(p.b.begin(), p.b.begin() + static_cast<long>(cut));
        std::vector<tvar::VariantRecord> rows;
        CHECK(!tvar::read(part, rows));
    }
}

CM_TEST(textpack_listing, lists_every_record_under_a_heading) {
    TxtV p(sample());
    const std::wstring s = castlemist::extract::textpack_listing(p.b, "");
    size_t headings = 0;
    for (wchar_t c : s) headings += c == castlemist::extract::kListingHeading;
    CHECK_EQ(headings, size_t(4));   // the title and three records
    CHECK(s.find(L"textId 300") != std::wstring::npos);
    CHECK(s.find(L"variant 1  102") != std::wstring::npos);
    CHECK(s.find(L"Not listed") == std::wstring::npos);
}

CM_TEST(text_variants, records_sharing_one_array_cost_one_array) {
    // 50,000 records all pointing at one in-bounds array of 1,000 variants: checked
    // once per record, never copied (that was 50 million ids, 200 MB).
    std::vector<std::pair<uint32_t, std::vector<uint32_t>>> rows(50000);
    for (uint32_t i = 0; i < rows.size(); ++i) rows[i].first = 1000 + i;
    std::vector<uint32_t> big(1000);
    for (uint32_t k = 0; k < big.size(); ++k) big[k] = 7000000 + k;
    rows.push_back({999, big});
    TxtV p(rows);
    const size_t shared = p.records.back() + 4;   // the last record's array_ptr
    size_t target = 0;
    {
        // Where the shared array lies: follow the last record's pointer.
        int64_t rel = 0;
        for (int k = 0; k < 8; ++k) rel |= int64_t(p.b[shared + 4 + size_t(k)]) << (8 * k);
        target = size_t(int64_t(shared + 4) + rel);
    }
    for (size_t i = 0; i + 1 < p.records.size(); ++i) {
        p.put_u32(p.records[i] + 4, uint32_t(big.size()));
        p.point(p.records[i] + 4, target);
    }
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<tvar::VariantRecord> out;
    CHECK(tvar::read(p.b, out));
    CHECK_EQ(out.size(), rows.size());
    uint64_t total = 0;
    for (const tvar::VariantRecord& r : out) total += r.count;
    CHECK_EQ(total, uint64_t(rows.size()) * big.size());
    CHECK_EQ(tvar::variant_id(p.b, out[12345], 999), uint32_t(7000999));
    // The listing shows 64 variants a record at most, within its budget.
    const std::wstring s = castlemist::extract::textpack_listing(p.b, "", 20000, 400000);
    CHECK(s.size() <= 400000);
    CHECK(s.find(L"(936 more variants)") != std::wstring::npos);
    CHECK(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < 5.0);
}

namespace {
/// A resolver whose every line is @p len characters long, counting its lookups.
struct LongLines {
    size_t len;
    std::shared_ptr<size_t> calls = std::make_shared<size_t>(0);
    std::wstring operator()(uint32_t id) const {
        ++*calls;
        return std::wstring(len, wchar_t(L'a' + id % 26));
    }
};

/// The records listed, each complete: every "textId" heading is followed by all its
/// variant lines.
size_t complete_records(const std::wstring& s, uint32_t variants) {
    size_t n = 0;
    for (size_t at = s.find(L"\x1EtextId "); at != std::wstring::npos; at = s.find(L"\x1EtextId ", at + 1)) {
        const size_t next = s.find(L"\x1E", at + 1);
        const std::wstring rec = s.substr(at, next == std::wstring::npos ? std::wstring::npos : next - at);
        if (rec.find(L"variant " + std::to_wstring(variants - 1) + L"  ") == std::wstring::npos) return size_t(-1);
        ++n;
    }
    return n;
}
} // namespace

CM_TEST(textpack_listing, never_passes_its_budget_and_lists_records_whole) {
    std::vector<std::pair<uint32_t, std::vector<uint32_t>>> rows;
    for (uint32_t i = 0; i < 5000; ++i) rows.push_back({1000 + i, {i, i + 1, i + 2}});
    TxtV p(rows);
    for (size_t budget : {size_t(1500), size_t(2000), size_t(2345), size_t(5000), size_t(12000)}) {
        LongLines res{300};
        const std::wstring s = castlemist::extract::textpack_listing(p.b, res, 20000, budget);
        CHECK(s.size() <= budget);
        const size_t listed = complete_records(s, 3);
        CHECK(listed != size_t(-1));   // no record cut short
        CHECK(s.find(L"of 5000 records are listed: the listing stops at " + std::to_wstring(budget) +
                     L" characters. " + std::to_wstring(5000 - listed) + L" records are left out.") !=
              std::wstring::npos);
        // Lookups stop with the listing: the listed records' four lines, and at most
        // the four of the one that did not fit.
        CHECK(*res.calls <= 4 * (listed + 1));
    }
    // By count, the note says so without the budget.
    const std::wstring c = castlemist::extract::textpack_listing(p.b, "", 10);
    CHECK(c.find(L"The first 10 of 5000 records are listed. 4990 records are left out.") != std::wstring::npos);
    // Everything fits: no note.
    const std::wstring all = castlemist::extract::textpack_listing(p.b, LongLines{5}, 20000, 4000000);
    CHECK(all.find(L"Not listed") == std::wstring::npos);
    CHECK_EQ(complete_records(all, 3), size_t(5000));
}

CM_TEST(textpack_listing, its_title_diagnostic_and_note_keep_to_the_budget_too) {
    namespace ex = castlemist::extract;
    TxtV p(sample());
    const std::wstring full = ex::textpack_listing(p.b, LongLines{20}, 20000, 4000000);
    for (size_t budget = 0; budget <= full.size() + 10; ++budget) {
        const std::wstring s = ex::textpack_listing(p.b, LongLines{20}, 20000, budget);
        CHECK(s.size() <= budget);
        // Every record shown is the whole record, as the full listing has it.
        for (size_t at = s.find(L"\x1EtextId "); at != std::wstring::npos; at = s.find(L"\x1EtextId ", at + 1)) {
            const size_t next = s.find(L'\x1E', at + 1);
            const std::wstring rec = s.substr(at, next == std::wstring::npos ? std::wstring::npos : next - at);
            const size_t in_full = full.find(rec);
            CHECK(in_full != std::wstring::npos);
            const size_t after = in_full + rec.size();
            CHECK(after == full.size() || full[after] == L'\x1E');
        }
    }
    TxtV bad(sample());
    bad.put_u32(bad.root, 1000000);
    for (size_t budget : {size_t(0), size_t(32), size_t(100)})
        CHECK(ex::textpack_listing(bad.b, "", 20000, budget).size() <= budget);
    CHECK(ex::textpack_listing(bad.b, "", 20000, 4000).find(L"does not read") != std::wstring::npos);
}

CM_TEST(textpack_listing, a_lone_record_that_just_fits_is_listed) {
    namespace ex = castlemist::extract;
    TxtV one({{7, {8, 9}}});
    const std::wstring whole = ex::textpack_listing(one.b, LongLines{40}, 20000, 4000000);
    CHECK_EQ(complete_records(whole, 2), size_t(1));
    CHECK(whole.find(L"Not listed") == std::wstring::npos);
    // Exactly its size: listed, no room kept for a note nothing needs.
    CHECK(ex::textpack_listing(one.b, LongLines{40}, 20000, whole.size()) == whole);
    // One character less: left out whole, never cut.
    const std::wstring less = ex::textpack_listing(one.b, LongLines{40}, 20000, whole.size() - 1);
    CHECK(less.size() <= whole.size() - 1);
    CHECK_EQ(complete_records(less, 2), size_t(0));
    CHECK(less.find(L"textId 7") == std::wstring::npos);
}

CM_TEST(textpack_listing, a_damaged_txtV_still_previews_as_text) {
    // Through extraction: the classic summary says the map does not read, so the file
    // is a text preview, not a generic binary one.
    TxtV p(sample());
    p.put_u32(p.root, 1000000);
    const ExtractedEntry e = extract_loose_file(p.b, "variants.txtV");
    CHECK(e.kind == PreviewKind::Text);
    CHECK(e.text_preview.find(L"txtV") != std::wstring::npos);
    CHECK(e.text_preview.find(L"does not read") != std::wstring::npos);
    // And an intact one lists its records.
    TxtV ok(sample());
    const ExtractedEntry g = extract_loose_file(ok.b, "variants.txtV");
    CHECK(g.kind == PreviewKind::Text);
    CHECK(g.text_preview.find(L"3 textId -> variant voiceId list(s).") != std::wstring::npos);
}

CM_TEST(textpack_listing, a_damaged_variant_map_says_so) {
    TxtV p(sample());
    p.put_u32(p.root, 1000000);
    const std::wstring s = castlemist::extract::textpack_listing(p.b, "");
    CHECK(s.find(L"does not read") != std::wstring::npos);
}
