/// @file
/// @brief cntc PackContent datastore: summary, objects and referenced assets.

#include "internal.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <unordered_map>

#include "castlemist/core/bytes.h"
#include "castlemist/extract/content_names.h"
#include "castlemist/format/content_objects.h"

#include <set>
#include "castlemist/core/packfile.h"

namespace castlemist::extract {

// ---- cntc (content datastore) ---------------------------------------------
// A "cntc" packfile (PF v5, 64-bit ptrs, single chunk "Main" = PackContent) is GW2's
// content database: content type/namespace definitions, an index, fixup tables, a
// string table of content codenames, and a big content-data blob. It's not a viewable
// asset, so we parse the header into a readable summary + a sample of the codenames.
std::wstring parse_cntc_summary(const std::vector<uint8_t>& d) {
    if (d.size() < 12 || d[0] != 'P' || d[1] != 'F' || std::memcmp(d.data() + 8, "cntc", 4) != 0) return {};
    auto rd16 = [&](size_t p) -> uint32_t { return (d.size() >= 2 && p <= d.size() - 2) ? (uint32_t)(d[p] | (d[p + 1] << 8)) : 0; };
    auto rd32 = [&](size_t p) -> uint32_t {
        return (d.size() >= 4 && p <= d.size() - 4) ? (d[p] | (d[p + 1] << 8) | (d[p + 2] << 16) | ((uint32_t)d[p + 3] << 24)) : 0;
    };
    auto rd64 = [&](size_t p) -> int64_t { if (d.size() < 8 || p > d.size() - 8) return 0; int64_t v = 0; std::memcpy(&v, d.data() + p, 8); return v; };
    // Locate the Main chunk.
    size_t pos = rd16(6);
    while (pos + 16 <= d.size() && std::memcmp(d.data() + pos, "Main", 4) != 0) {
        uint32_t csz = rd32(pos + 4); size_t next = pos + 8 + csz; if (next <= pos) return {}; pos = next;
    }
    if (pos + 16 > d.size() || std::memcmp(d.data() + pos, "Main", 4) != 0) return {};
    size_t base = pos + 16;                       // PackContent fields (flags @base, arrays follow)
    // Each array_ptr = {u32 count, i64 self-relative ptr} (12 bytes); ptr from its own position.
    auto arr = [&](int idx, size_t& dataOff) -> uint32_t {
        size_t p = base + 4 + (size_t)idx * 12;   // skip flags(4)
        uint32_t c = rd32(p);
        int64_t rel = rd64(p + 4);
        dataOff = (size_t)((p + 4) + rel);
        return c;
    };
    static const wchar_t* kNames[11] = {
        L"content types", L"namespaces", L"file references", L"index entries", L"local fixups",
        L"external fixups", L"file-index fixups", L"string-index fixups", L"tracked references",
        L"strings (codenames)", L"content data bytes" };
    size_t off[11]; uint32_t cnt[11];
    for (int i = 0; i < 11; ++i) cnt[i] = arr(i, off[i]);

    std::wstring s = L"GW2 content datastore (cntc / PackContent)\r\n";
    s += L"An internal content database -- not a viewable/playable asset.\r\n\r\n";
    wchar_t line[128];
    for (int i = 0; i < 11; ++i) { swprintf(line, 128, L"  %-22ls %u\r\n", kNames[i], cnt[i]); s += line; }

    if (cnt[0] > 0 || cnt[1] > 0) {
        const auto metadata = cschema::parse_content_metadata(d);
        if (cnt[0] > 0) {
            if (metadata && metadata->type_infos) {
                for (const auto& warning : cschema::content_type_warnings(*metadata->type_infos)) {
                    s += L"\r\nWarning: " + std::wstring(warning.begin(), warning.end()) + L"\r\n";
                }
            } else {
                s += L"\r\nWarning: invalid cntc type table\r\n";
            }
        }
        if (cnt[1] > 0) {
            if (metadata && metadata->namespaces) {
                const auto& namespaces = *metadata->namespaces;
                s += L"\r\nNamespaces:\r\n";
                const size_t count = std::min<size_t>(namespaces.size(), 60);
                for (size_t i = 0; i < count; ++i) {
                    const auto& ns = namespaces[i];
                    s += L"  [" + std::to_wstring(i) + L"] ";
                    if (ns.name_code.empty()) {
                        s += ns.parent_index ? L"(empty)" : L"(root)";
                    } else {
                        s.append(ns.name_code.begin(), ns.name_code.end());
                        if (!ns.parent_index) s += L" (root)";
                    }
                    s += L"\r\n";
                }

                NamespaceCandidates words(2048);
                const auto strings = cschema::parse_content_strings(d, 4096, 129);
                const auto types = metadata->type_infos
                    ? std::span<const cschema::ContentTypeInfo>(*metadata->type_infos)
                    : std::span<const cschema::ContentTypeInfo>{};
                const auto add_words = [&] {
                    add_namespace_schema_words(words, types);
                    add_namespace_guess_words(words);
                    words.add_devtool_words();
                    if (strings) add_namespace_string_words(words, *strings);
                };
                add_words();
                if (!words.limited()) {
                    words.begin_variants();
                    add_words();
                }
                const auto verified =
                    cschema::verify_namespace_names(namespaces, u"Gw2", words.words(), 262'144);
                size_t shown = 0;
                for (size_t i = 0; i < namespaces.size() && shown < 60; ++i) {
                    const auto& name = verified.names[i];
                    if (name.empty()) continue;
                    if (shown++ == 0) s += L"\r\nHash-verified namespace names:\r\n";
                    const auto& code = namespaces[i].name_code;
                    s += L"  [" + std::to_wstring(i) + L"] " + std::wstring(name.begin(), name.end()) +
                         L" (" + std::wstring(code.begin(), code.end()) + L")\r\n";
                }
            } else {
                s += L"\r\nWarning: invalid cntc namespace table\r\n";
            }
        }
    }

    // Sample of the content codename string table.
    if (cnt[9] > 0) {
        s += L"\r\nContent codenames (first 60 of "; s += std::to_wstring(cnt[9]); s += L"):\r\n";
        uint32_t ns = cnt[9] < 60 ? cnt[9] : 60;
        for (uint32_t i = 0; i < ns; ++i) {
            size_t ep = off[9] + (size_t)i * 8;
            int64_t rel = rd64(ep);
            if (rel == 0) continue;
            size_t sp = (size_t)(ep + rel);
            std::wstring name;
            for (size_t q = sp; q < d.size() && q + 2 <= d.size() && name.size() < 120; q += 2) {
                wchar_t ch = (wchar_t)(d[q] | (d[q + 1] << 8)); if (!ch) break; name += ch;
            }
            s += L"  " + name + L"\r\n";
        }
    }
    return s;
}

// Every file slot of a content object holds an INDEX into the one fileRefs table, which
// only the root pack carries (format/content_map.cpp measured it: read as file ids the
// slots are a random mix, through the table every skin's first slot is a model). The
// table of @p pack itself when it has one, else the archive's root pack's, read once per
// archive file and kept. Empty when neither is there.
std::shared_ptr<const std::vector<uint32_t>> cntc_shared_file_refs(const std::vector<uint8_t>& pack,
                                                                   const std::string& dat_path) {
    using Refs = std::vector<uint32_t>;
    static const auto none = std::make_shared<const Refs>();
    if (auto own = cschema::parse_content_file_refs(pack); own && !own->empty())
        return std::make_shared<const Refs>(std::move(*own));
    if (dat_path.empty()) return none;
    static std::mutex mutex;
    static std::string cached_for;
    static std::shared_ptr<const Refs> cached;
    // The archive may be patched in place under the same path.
    std::error_code ec;
    const std::filesystem::path file(dat_path);
    const auto bytes = std::filesystem::file_size(file, ec);
    const auto written = std::filesystem::last_write_time(file, ec).time_since_epoch().count();
    const std::string key = dat_path + "|" + std::to_string(bytes) + "|" + std::to_string(written);
    std::lock_guard<std::mutex> lock(mutex);
    if (cached && key == cached_for) return cached;
    // A failure is kept too: trying again reads the whole archive table for nothing.
    cached = none;
    cached_for = key;
    try {
        Gw2Dat dat;
        load_dat_file(dat, dat_path);
        auto refs = cschema::parse_content_file_refs(load_modl_bytes_by_fileid(dat, cschema::CONTENT_ROOT_FILE_ID));
        if (refs) cached = std::make_shared<const Refs>(std::move(*refs));
    } catch (const std::exception&) {
    }
    return cached;
}

// The unique files a cntc content blob references, at most `cap`: each `fileIndices`
// fixup {u32 relocOffset} marks a slot, resolved through @p file_refs (above).
std::vector<uint32_t> cntc_referenced_asset_ids(const std::vector<uint8_t>& d, size_t cap,
                                                const std::vector<uint32_t>& file_refs) {
    std::vector<uint32_t> out;
    if (d.size() < 12 || std::memcmp(d.data() + 8, "cntc", 4) != 0) return out;
    auto rd16 = [&](size_t p) -> uint32_t { return (d.size() >= 2 && p <= d.size() - 2) ? (uint32_t)(d[p] | (d[p + 1] << 8)) : 0; };
    auto rd32 = [&](size_t p) -> uint32_t {
        return (d.size() >= 4 && p <= d.size() - 4) ? (d[p] | (d[p + 1] << 8) | (d[p + 2] << 16) | ((uint32_t)d[p + 3] << 24)) : 0;
    };
    auto rd64 = [&](size_t p) -> int64_t { if (d.size() < 8 || p > d.size() - 8) return 0; int64_t v = 0; std::memcpy(&v, d.data() + p, 8); return v; };
    size_t pos = rd16(6);
    while (pos + 16 <= d.size() && std::memcmp(d.data() + pos, "Main", 4) != 0) {
        uint32_t csz = rd32(pos + 4); size_t next = pos + 8 + csz; if (next <= pos) return out; pos = next;
    }
    if (pos + 16 > d.size()) return out;
    size_t base = pos + 16;
    auto arr = [&](int i, size_t& off) { size_t p = base + 4 + (size_t)i * 12; off = (size_t)((p + 4) + rd64(p + 4)); return rd32(p); };
    size_t fidxOff, contentOff;
    const uint32_t fidxCount = static_cast<uint32_t>(std::min<size_t>(arr(6, fidxOff), d.size() / 4));  // fileIndices
    arr(10, contentOff);                   // content byte-array start
    std::set<uint32_t> seen;
    for (uint32_t i = 0; i < fidxCount && out.size() < cap; ++i) {
        uint32_t reloc = rd32(fidxOff + (size_t)i * 4);
        if (contentOff > d.size() || contentOff + reloc + 4 > d.size()) continue;
        const uint32_t index = rd32(contentOff + reloc);
        const uint32_t fid = index < file_refs.size() ? file_refs[index] : 0;
        if (fid && seen.insert(fid).second) out.push_back(fid);
    }
    return out;
}


// Parse a cntc content blob into its content OBJECTS (item/skin/outfit/...) with
// the asset fileIds each references, for the master->child content browser. Same
// layout as cntc_referenced_asset_ids: indexEntries (offset@+4) -> objects, each
// with contentType@+16, id@+20, and fileIndices relocs inside [o,next) as assets,
// resolved through @p file_refs.
// The code name is NOT found that way: it comes from the object's name field, through
// the one reader in format/content_objects.cpp, because the name's slot can lie after
// another object. Only one pack is at hand here, so the reader's untyped rule is used.
// Only objects with >=1 asset are returned, sorted by (type, id) so the master
// list groups by kind. Capped at `cap` objects.
std::vector<ContentObject> parse_cntc_objects(const std::vector<uint8_t>& d, size_t cap,
                                              const std::vector<uint32_t>& file_refs) {
    std::vector<ContentObject> out;
    const size_t n = d.size();
    if (n < 16 || std::memcmp(d.data() + 8, "cntc", 4) != 0) return out;
    auto rd16 = [&](size_t p) -> uint32_t { return (n >= 2 && p <= n - 2) ? (uint32_t)(d[p] | (d[p + 1] << 8)) : 0; };
    auto rd32 = [&](size_t p) -> uint32_t {
        return (n >= 4 && p <= n - 4) ? (d[p] | (d[p + 1] << 8) | (d[p + 2] << 16) | ((uint32_t)d[p + 3] << 24)) : 0;
    };
    auto rd64 = [&](size_t p) -> int64_t { if (n < 8 || p > n - 8) return 0; int64_t v; std::memcpy(&v, d.data() + p, 8); return v; };
    size_t pos = rd16(6);
    while (pos + 8 <= n && std::memcmp(d.data() + pos, "Main", 4) != 0) {
        size_t next = pos + 8 + rd32(pos + 4);
        if (next <= pos) return out;
        pos = next;
    }
    if (pos + 16 > n) return out;
    size_t base = pos + 16;
    auto arr = [&](int i, size_t& off) -> uint32_t {
        size_t p = base + 4 + (size_t)i * 12;
        off = (size_t)((p + 4) + rd64(p + 4));
        return rd32(p);
    };
    size_t ieOff, fiOff, siOff, stOff, cOff;
    uint32_t ieCnt = arr(3, ieOff), fiCnt = arr(6, fiOff), siCnt = arr(7, siOff),
             stCnt = arr(9, stOff), cCnt = arr(10, cOff);
    if (!ieCnt || !cCnt || cOff >= n) return out;
    // A damaged count must not size the arrays below: no more entries than bytes for them.
    auto fits = [&](uint32_t count, size_t off, size_t each) {
        return off >= n ? 0u : static_cast<uint32_t>(std::min<size_t>(count, (n - off) / each));
    };
    ieCnt = fits(ieCnt, ieOff, 16);
    fiCnt = fits(fiCnt, fiOff, 4);
    siCnt = fits(siCnt, siOff, 4);

    // PackContentIndexEntry (16 bytes), field order confirmed against the client's
    // own reflection table + value distribution over all 32549 entries of a live
    // cntc: {u32 contentType, u32 relocOffset, u32, u32}. The contentType is here,
    // NOT at content+16 (that offset only coincidentally agrees for some objects --
    // 6573 distinct values there vs 103 clean type values here, with 35=Item and
    // 64=Skill dominating exactly as expected).
    struct IE { uint32_t off, type, row; };
    std::vector<IE> ies;
    ies.reserve(ieCnt);
    for (uint32_t i = 0; i < ieCnt; ++i) {
        size_t e = ieOff + (size_t)i * 16;
        ies.push_back({rd32(e + 4), rd32(e), i});
    }
    std::stable_sort(ies.begin(), ies.end(), [](const IE& a, const IE& b) { return a.off < b.off; });
    const auto rows = cschema::read_content_objects_untyped(d);

    // fileIndices / stringIndices fixups: each is a u32 offset into the content
    // blob marking a field to relocate. Those falling inside an object's byte range
    // belong to that object (assets / its readable labels).
    std::vector<uint32_t> fi, si;
    fi.reserve(fiCnt);
    for (uint32_t i = 0; i < fiCnt; ++i) fi.push_back(rd32(fiOff + (size_t)i * 4));
    std::sort(fi.begin(), fi.end());
    si.reserve(siCnt);
    for (uint32_t i = 0; i < siCnt; ++i) si.push_back(rd32(siOff + (size_t)i * 4));
    std::sort(si.begin(), si.end());

    // strings[k] = an 8-byte self-relative pointer to a UTF-16 codename.
    auto codename = [&](uint32_t idx) -> std::string {
        if (idx >= stCnt) return {};
        size_t ep = stOff + (size_t)idx * 8;
        int64_t rel = rd64(ep);
        if (rel == 0) return {};
        size_t sp = (size_t)(ep + rel);
        std::string s;
        for (size_t q = sp; q < n && q + 2 <= n && s.size() < 96; q += 2) {
            uint32_t ch = d[q] | (d[q + 1] << 8);
            if (!ch) break;
            s += (ch < 0x80) ? (char)ch : '?';   // codenames are ASCII in practice
        }
        return s;
    };

    for (size_t k = 0; k < ies.size(); ++k) {
        uint32_t o = ies[k].off;
        uint32_t nextOff = (k + 1 < ies.size()) ? ies[k + 1].off : cCnt;
        if (cOff + o + 24 > n) continue;
        ContentObject obj;
        obj.type = ies[k].type;
        obj.id = rd32(cOff + o + cschema::CONTENT_UID_OFFSET);
        if (cOff + o + cschema::CONTENT_DATA_ID_OFFSET + 4 <= n) {
            obj.data_id = rd32(cOff + o + cschema::CONTENT_DATA_ID_OFFSET);
        }
        for (auto f = std::lower_bound(fi.begin(), fi.end(), o);
             f != fi.end() && *f < nextOff && obj.assets.size() < 16; ++f) {
            const uint32_t index = rd32(cOff + *f);
            const uint32_t fid = index < file_refs.size() ? file_refs[index] : 0;
            if (fid) obj.assets.push_back(fid);
        }
        if (rows && ies[k].row < rows->size()) {
            auto name = cschema::content_code_name(*rows, ies[k].row);
            (name.from_root ? obj.owner_name : obj.name) = std::move(name.text);
        }
        // The strings in range are the readable, shared parameter/condition labels.
        // A code name in range is some object's name (this one's, or the name of the
        // object this one is a part of), so it is not a label.
        for (auto s = std::lower_bound(si.begin(), si.end(), o);
             s != si.end() && *s < nextOff; ++s) {
            std::string str = codename(rd32(cOff + *s));
            if (str.empty() || is_content_slug(str)) continue;
            if (obj.labels.size() < 12) obj.labels.push_back(std::move(str));
        }
        // Keep anything identifiable: an object with an id or a readable label is
        // worth listing even with no previewable asset (it says what the data IS).
        if (!obj.assets.empty() || !obj.name.empty() || !obj.owner_name.empty() || !obj.labels.empty())
            out.push_back(std::move(obj));
        if (out.size() >= cap) break;
    }
    std::sort(out.begin(), out.end(), [](const ContentObject& a, const ContentObject& b) {
        return a.type != b.type ? a.type < b.type : a.id < b.id;
    });
    return out;
}

// Lightweight type peek for an entry addressed by fileId: decompress its header and
// classify by magic/container. Used to characterize cntc asset references.
std::string classify_fileid(Gw2Dat& dat, uint32_t fileId) {
    std::vector<uint8_t> b = load_modl_bytes_by_fileid(dat, fileId); // generic decompress
    if (b.size() < 12) return "";
    if (b[0] == 'P' && b[1] == 'F') {
        char c[5] = {0}; std::memcpy(c, b.data() + 8, 4);
        std::string cs(c);
        if (castlemist::core::has_chunk(b, "GEOM")) return "model";
        if (cs == "ASND" || cs == "ABNK" || cs == "AMSP") return "audio";
        if (cs == "PIMG") return "image atlas";
        return "packfile " + cs;
    }
    static const char* atex[] = {"ATEX", "ATTX", "ATEC", "ATEP", "ATEU", "ATET", "CTEX"};
    for (const char* m : atex) if (std::memcmp(b.data(), m, 4) == 0) return "texture";
    if (b[0] == 'D' && b[1] == 'D' && b[2] == 'S') return "texture";
    if (std::memcmp(b.data(), "strs", 4) == 0) return "strings";
    return "other";
}

} // namespace castlemist::extract

// ---- public API (declared in castlemist/extract/entry_extractor.h) ----

using namespace castlemist::extract;

// True for an ArenaNet content IDENTIFIER slug: two short base64-ish groups joined
// by a dot, e.g. "vl8Av.4gynM" / "sEhjD.9j1Ju". Measured over a live cntc's string
// table, 20316 of 21997 entries have this shape and the remaining 1681 are readable
// English labels ("Damage Multiplier", "Within Range"), so shape cleanly separates
// "which string is this object's id" from "which strings describe it".
bool is_content_slug(const std::string& s) {
    size_t dot = s.find('.');
    if (dot == std::string::npos || dot < 3 || dot > 8) return false;
    if (s.size() - dot - 1 < 3 || s.size() - dot - 1 > 8) return false;
    if (s.find(' ') != std::string::npos) return false;
    for (size_t i = 0; i < s.size(); ++i) {
        if (i == dot) continue;
        unsigned char c = (unsigned char)s[i];
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                  c == '+' || c == '/' || c == '-' || c == '_';
        if (!ok) return false;
    }
    return true;
}

// Human label for a GW2 content type number; the table is the format layer's, which the
// command line reads too. Unknown types fall back to "Type N" (cschema::content_type_label).
const char* content_type_name(uint32_t type) { return castlemist::cschema::known_content_type_name(type); }
