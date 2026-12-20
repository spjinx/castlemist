/// @file
/// @brief TextPack voices and variants as a listing (castlemist/extract/textpack_listing.h).

#include "castlemist/extract/textpack_listing.h"

#include "internal.h"

#include <memory>
#include <unordered_map>

#include "castlemist/core/packfile.h"
#include "castlemist/format/strs_keys.h"
#include "castlemist/format/text_variants.h"
#include "castlemist/format/text_voices.h"

namespace castlemist::extract {
namespace {

// Resolves textIds through the loaded string tables, opening the dat on first use.
class Resolver {
public:
    explicit Resolver(const std::string& dat_path)
        : dat_path_(dat_path), tables_(castlemist::skeys::snapshot()) {}

    std::wstring line(uint32_t text_id) {
        if (dat_path_.empty() || failed_ || !castlemist::skeys::textbase_ready(tables_)) return {};
        if (!open_) {
            try {
                load_dat_file(dat_, dat_path_);
                open_ = true;
            } catch (const std::exception&) {
                failed_ = true;
                return {};
            }
        }
        std::wstring s = resolve_textid_string(tables_, dat_, text_id, cache_);
        for (wchar_t& c : s)
            if (c == L'\r' || c == L'\n') c = L' ';
        return s;
    }

private:
    std::string dat_path_;
    castlemist::skeys::Snapshot tables_;
    Gw2Dat dat_;
    bool open_ = false, failed_ = false;
    std::unordered_map<uint32_t, std::vector<uint8_t>> cache_;
};

void heading(std::wstring& s, const std::wstring& title) {
    s += kListingHeading;
    s += title;
    s += L'\n';
}

// Records not listed: past max_records, or once the next one did not fit max_chars.
std::wstring more(size_t shown, size_t total, bool by_size, size_t max_chars) {
    if (total <= shown) return {};
    std::wstring s;
    s += L'\n';
    heading(s, L"Not listed");
    s += L"The first " + std::to_wstring(shown) + L" of " + std::to_wstring(total) + L" records are listed";
    if (by_size) s += L": the listing stops at " + std::to_wstring(max_chars) + L" characters";
    s += L". " + std::to_wstring(total - shown) + L" records are left out.\n";
    return s;
}

// The listing cut to @p max_chars, the last resort for a budget too small for its
// title, its diagnostic or its note (no record is ever cut: Lister adds them whole).
std::wstring clip(std::wstring s, size_t max_chars) {
    if (s.size() <= max_chars) return s;
    size_t n = max_chars;
    if (n > 0 && s[n - 1] >= 0xD800 && s[n - 1] <= 0xDBFF) --n;   // not half a surrogate pair
    s.resize(n);
    return s;
}

// Fills the listing one record at a time. A record is built apart and added whole;
// its textIds are resolved only while what it holds so far still fits, and the first
// record that does not fit ends the listing. Room for the closing note is kept only
// while records would still be left out after the one in hand.
class Lister {
public:
    Lister(std::wstring& s, const TextIdResolver& resolve, size_t total, size_t max_records, size_t max_chars)
        : s_(s), resolve_(resolve), total_(total), max_records_(max_records), max_chars_(max_chars) {
        set_limit();
    }

    bool room() const { return s_.size() + rec_.size() < limit_; }
    std::wstring& record() { return rec_; }
    /// The line @p text_id stands for, or "" once the record no longer fits.
    std::wstring line(uint32_t text_id) {
        if (!room()) {
            cut_ = true;   // the record would be partial: it is not added
            return {};
        }
        if (!resolve_) return {};
        return resolve_(text_id);
    }
    bool cut() const { return cut_; }
    /// The record in hand: added when it fits; false (and listing over) when not.
    bool add() {
        const bool fits = !cut_ && s_.size() + rec_.size() <= limit_;
        if (fits) {
            s_ += rec_;
            ++listed_;
        } else {
            stopped_ = true;
        }
        rec_.clear();
        cut_ = false;
        set_limit();
        return fits;
    }
    bool more_allowed() const { return !stopped_ && listed_ < max_records_ && listed_ < total_; }
    void finish() { s_ += more(listed_, total_, stopped_, max_chars_); }

private:
    // What the listing may reach with the record in hand: the budget, less the note
    // that would follow it (its by-size form, the longer) if records remain after it.
    void set_limit() {
        const size_t shown = listed_ + 1;
        const size_t note = shown < total_ ? more(shown, total_, true, max_chars_).size() : 0;
        limit_ = max_chars_ > note ? max_chars_ - note : 0;
    }

    std::wstring& s_;
    const TextIdResolver& resolve_;
    size_t total_, max_records_, max_chars_, limit_ = 0;
    std::wstring rec_;
    size_t listed_ = 0;
    bool stopped_ = false;
    bool cut_ = false;
};

} // namespace

std::wstring textpack_listing(const std::vector<uint8_t>& d, const std::string& dat_path, size_t max_records,
                              size_t max_chars) {
    if (dat_path.empty()) return textpack_listing(d, TextIdResolver(), max_records, max_chars);
    auto res = std::make_shared<Resolver>(dat_path);
    return textpack_listing(d, [res](uint32_t id) { return res->line(id); }, max_records, max_chars);
}

namespace {

std::wstring build_listing(const std::vector<uint8_t>& d, const TextIdResolver& resolve, size_t max_records,
                           size_t max_chars) {
    std::wstring s;
    if (castlemist::core::is_packfile(d, "txtv")) {   // TextPackVoices
        std::vector<castlemist::txtv::TextVoice> rows;
        heading(s, L"Voice map (txtv, TextPackVoices)");
        if (!castlemist::txtv::read(d, rows))
            return s + L"The voice map does not read: its txtv chunk or its row array runs outside the file.\n";
        s += std::to_wstring(rows.size()) + L" textId → voiceId mappings. Each resolves a spoken line's "
             L"textId to its voice audio (ASND / ABNK).\n";
        Lister list(s, resolve, rows.size(), max_records, max_chars);
        for (size_t i = 0; list.more_allowed(); ++i) {
            std::wstring& r = list.record();
            r += L'\n';
            heading(r, L"textId " + std::to_wstring(rows[i].text_id));
            r += L"voiceId  " + std::to_wstring(rows[i].voice_id) + L"\n";
            const std::wstring line = list.line(rows[i].text_id);
            if (!line.empty()) r += L"line     \"" + line + L"\"\n";
            list.add();
        }
        list.finish();
        return s;
    }
    if (castlemist::core::is_packfile(d, "txtV")) {   // TextPackVariants
        std::vector<castlemist::txtvari::VariantRecord> rows;
        heading(s, L"Text variants (txtV, TextPackVariants)");
        if (!castlemist::txtvari::read(d, rows))
            return s + L"The variant map does not read: its vari chunk, its record array or a variant list "
                       L"runs outside the file.\n";
        s += std::to_wstring(rows.size()) + L" textIds with variant lines: the gender, race or profession forms of "
             L"a line, chosen per character when it is shown.\n";
        Lister list(s, resolve, rows.size(), max_records, max_chars);
        for (size_t i = 0; list.more_allowed(); ++i) {
            const castlemist::txtvari::VariantRecord& row = rows[i];
            std::wstring& r = list.record();
            r += L'\n';
            heading(r, L"textId " + std::to_wstring(row.text_id) + L"  ·  " + std::to_wstring(row.count) +
                           (row.count == 1 ? L" variant" : L" variants"));
            const std::wstring base_line = list.line(row.text_id);
            if (!base_line.empty()) r += L"base       \"" + base_line + L"\"\n";
            for (uint32_t v = 0; v < row.count && v < 64 && !list.cut(); ++v) {
                const uint32_t vtid = castlemist::txtvari::variant_id(d, row, v);
                r += L"variant " + std::to_wstring(v) + L"  " + std::to_wstring(vtid);
                const std::wstring vs = list.line(vtid);
                if (!vs.empty()) r += L"  \"" + vs + L"\"";
                r += L'\n';
            }
            if (row.count > 64) r += L"(" + std::to_wstring(row.count - 64) + L" more variants)\n";
            list.add();
        }
        list.finish();
        return s;
    }
    return s;
}

} // namespace

std::wstring textpack_listing(const std::vector<uint8_t>& d, const TextIdResolver& resolve, size_t max_records,
                              size_t max_chars) {
    return clip(build_listing(d, resolve, max_records, max_chars), max_chars);
}

} // namespace castlemist::extract
