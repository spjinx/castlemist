/// @file
/// @brief Readable summaries for the small non-renderable packfiles (eula, ABIX, text packs).

#include "internal.h"

#include <algorithm>
#include <cstring>
#include <sstream>
#include <unordered_map>

#include "castlemist/core/packfile.h"
#include "castlemist/core/text.h"
#include "castlemist/format/composite.h"
#include "castlemist/format/strs_keys.h"
#include "castlemist/format/strs_view.h"
#include "castlemist/format/text_variants.h"
#include "castlemist/format/text_voices.h"
#include "castlemist/native/gw2_audio.hpp"

namespace castlemist::extract {

std::wstring parse_composite_summary(const std::vector<uint8_t>& d) {
    auto comp = composite::parse_composite(d);
    if (!comp) return {};

    std::wostringstream out;
    out << L"GW2 character composite (cmpc / PackCompositeV20)\r\n";
    for (const auto& race : comp->races) {
        out << L"\r\n" << core::from_ascii(race.name)
            << L"  |  Skeleton fileId " << race.skeleton_file << L"  |  "
            << race.beards.size() << L" beards\r\n"
            << L"  Eye palette: " << core::from_ascii(race.eye_color_palette) << L"\r\n"
            << L"  Hair palette: " << core::from_ascii(race.hair_color_palette) << L"\r\n"
            << L"  Skin palette: " << core::from_ascii(race.skin_color_palette) << L"\r\n"
            << L"  Pattern palette: " << core::from_ascii(race.skin_pattern_palette) << L"\r\n";
        if (!race.body_bone_scale_files.empty()) {
            out << L"  Body bone scale files\r\n";
            for (const auto& file : race.body_bone_scale_files) out << L"    " << core::from_ascii(file) << L"\r\n";
        }
        if (!race.anim_overrides.empty()) {
            out << L"  Animation overrides (role token -> fileId)\r\n";
            for (const auto& anim : race.anim_overrides)
                out << L"    0x" << std::hex << anim.anim_role << std::dec << L" -> " << anim.file_id << L"\r\n";
        }
    }
    return out.str();
}

// ---- eula / ABIX(BIDX) / CSCN / text-pack summaries -----------------------
// These PF packfiles aren't renderable assets, but their small structs decode
// into readable text. All use ArenaNet self-relative pointers whose WIDTH comes
// from the PF version: (pfVersion & 4) => 64-bit pointers (v5), else 32-bit (v1,
// e.g. ABIX). array_ptr = {u32 count, ptr rel}; structs are tightly packed (no
// alignment padding). filename ref -> fileId = 0xFF00*hi + lo - 0xFF00FF.
// Layouts verified against gw2_packfile.json + live parse (gw2mcp).

// eula (PackEulaV0): the user-agreement / privacy URLs, per language.
std::wstring parse_eula_summary(const std::vector<uint8_t>& d) {
    castlemist::core::PackfileReader r; size_t root;
    if (!castlemist::core::is_packfile(d, "eula") || !castlemist::core::open_chunk(d, "eula", r, root)) return {};
    size_t off; uint32_t cnt = r.array(root, off);
    uint32_t version = r.u16(root + r.array_ptr_size()) & 0xFF; // Version byte
    const size_t stride = 1 + r.pointer_size();                  // PackEulaLanguageV0
    std::wstring s = L"GW2 End-User License / Agreement (eula / PackEulaV0)\r\n";
    s += L"Version " + std::to_wstring(version) + L",  " + std::to_wstring(cnt) + L" language(s)\r\n\r\n";
    uint32_t nn = cnt < 32 ? cnt : 32;
    for (uint32_t i = 0; i < nn; ++i) {
        size_t e = off + (size_t)i * stride;
        if (e + stride > d.size()) break;
        uint32_t lang = r.u16(e) & 0xFF;
        std::wstring text = r.wstring(e + 1);
        s += L"[" + std::wstring(castlemist::core::language_name(lang)) + L"]\r\n" + text + L"\r\n\r\n";
    }
    return s;
}

// ABIX (BankIndexDataV0): audio-bank index -- per-language lists of bank ASND
// filenames (fileIds). Read level by level inside the BIDX chunk with the reader
// gw2dat_cli voice-export uses (castlemist::audio::openBankIndex, review R46c): a level
// that leaves the chunk is named, not followed.
std::wstring parse_abix_summary(const std::vector<uint8_t>& d) {
    namespace au = castlemist::audio;
    if (!castlemist::core::is_packfile(d, "ABIX")) return {};
    std::wstring s = L"GW2 audio bank index (ABIX / BankIndexDataV0)\r\n";
    auto wide = [](const std::string& a) { return std::wstring(a.begin(), a.end()); };
    au::BankIndex ix;
    std::string why;
    if (!au::openBankIndex(d.data(), d.size(), ix, why)) return s + L"(" + wide(why) + L")\r\n";
    s += std::to_wstring(ix.languages) + L" language slot(s)";
    s += (ix.v.ps == 4) ? L"  (PF v1, 32-bit ptrs)\r\n\r\n" : L"  (PF v5, 64-bit ptrs)\r\n\r\n";
    uint32_t total = 0;
    const uint32_t nn = ix.languages < 24 ? ix.languages : 24;
    for (uint32_t i = 0; i < nn; ++i) {
        uint32_t fnCnt = 0;
        size_t fnOff = 0;
        if (!au::bankIndexList(ix, i, fnCnt, fnOff, why)) {
            s += L"[" + std::wstring(castlemist::core::language_name(i)) + L"]  (" + wide(why) + L")\r\n";
            continue;
        }
        wchar_t hdr[64];
        swprintf(hdr, 64, L"[%ls]  %u bank file(s)\r\n", castlemist::core::language_name(i), fnCnt);
        s += hdr;
        const uint32_t fn = fnCnt < 64 ? fnCnt : 64;
        for (uint32_t j = 0; j < fn; ++j) {
            uint32_t fid = 0;
            if (!au::bankIndexFileId(ix, fnOff, j, fid)) {
                s += L"    (entry " + std::to_wstring(j) + L" points outside its BIDX chunk)\r\n";
                continue;
            }
            if (fid) { s += L"    fileId " + std::to_wstring(fid) + L"\r\n"; total++; }
        }
    }
    if (total == 0) s += L"(no bank files referenced in this build)\r\n";
    return s;
}

// Resolve a global textId to its (English) localized string, using the same
// txtm-derived textbase + RC4 keys the strs preview uses (gw2skeys). `dat` supplies
// the strs bytes; `cache` dedupes strs files across the many lookups in one summary.
// Returns empty when unresolvable (no textbase/keys loaded, out of range, or the
// record is RC4-packed and its key wasn't captured).
std::wstring resolve_textid_string(Gw2Dat& dat, uint32_t textId,
                                   std::unordered_map<uint32_t, std::vector<uint8_t>>& cache) {
    return resolve_textid_string(castlemist::skeys::snapshot(), dat, textId, cache);
}

std::wstring resolve_textid_string(const castlemist::skeys::Snapshot& tables, Gw2Dat& dat, uint32_t textId,
                                   std::unordered_map<uint32_t, std::vector<uint8_t>>& cache) {
    // The file and its base together, from the same tables as the decode below (R46b M6).
    const castlemist::skeys::TextLocation loc = castlemist::skeys::locate_textid(tables, textId);
    const uint32_t fid = loc.file_id;
    const long long base = loc.base;
    if (!fid || base < 0 || textId < base) return {};
    auto it = cache.find(fid);
    if (it == cache.end()) {
        std::vector<uint8_t> bytes;
        try { bytes = load_modl_bytes_by_fileid(dat, fid); } catch (const std::exception&) {}
        it = cache.emplace(fid, std::move(bytes)).first;
    }
    const std::vector<uint8_t>& b = it->second;
    if (b.size() < 4) return {};
    return castlemist::skeys::decode_record_text(tables, b.data(), b.size(), base, (uint32_t)(textId - base));
}

// One-line, quote-wrapped rendering of a resolved textId (or "" if unresolved),
// with newlines/CRs collapsed so it stays on a single summary line.
std::wstring textid_inline(const castlemist::skeys::Snapshot& tables, Gw2Dat& dat, uint32_t textId,
                           std::unordered_map<uint32_t, std::vector<uint8_t>>& cache) {
    std::wstring s = resolve_textid_string(tables, dat, textId, cache);
    if (s.empty()) return {};
    std::wstring one;
    for (wchar_t c : s) { if (c == L'\r' || c == L'\n') { one += L' '; } else one += c; }
    if (one.size() > 80) { one.resize(77); one += L"..."; }
    return L"  \"" + one + L"\"";
}

// txt* text-pack family: the localization layer that cntc content textIds resolve
// through. txtm = manifest (textId -> strs file+slot), txtv = voices (textId ->
// voice audio id), txtV/vari = variants (textId -> gendered/variant textIds).
// `dat_path` (when non-empty and string keys/textbase are loaded) lets txtv/txtV
// resolve each shown textId to its actual localized string.
std::wstring parse_textpack_summary(const std::vector<uint8_t>& d, const std::string& dat_path) {
    castlemist::core::PackfileReader r; size_t root;
    std::wstring s;
    // Optional live textId -> string resolution: needs the dat (for the strs bytes)
    // plus the loaded textbase + RC4 key tables. Opened lazily on first lookup.
    Gw2Dat resDat;
    bool resReady = false;
    std::unordered_map<uint32_t, std::vector<uint8_t>> strsCache;
    const castlemist::skeys::Snapshot tables = castlemist::skeys::snapshot();   // one for the whole summary (R46b M6)
    auto resolver = [&](uint32_t textId) -> std::wstring {
        if (dat_path.empty() || !castlemist::skeys::textbase_ready(tables)) return {};
        if (!resReady) {
            try { load_dat_file(resDat, dat_path); resReady = true; }
            catch (const std::exception&) { return {}; }
        }
        return textid_inline(tables, resDat, textId, strsCache);
    };
    if (castlemist::core::is_packfile(d, "txtm") && castlemist::core::open_chunk(d, "txtm", r, root)) {           // TextPackManifest
        uint32_t stringsPerFile = r.u32(root);
        size_t off; uint32_t langCnt = r.array(root + 4, off);
        uint32_t totalFiles = 0;
        const size_t langStride = r.array_ptr_size();                          // TextPackLanguage
        for (uint32_t i = 0; i < langCnt && i < 64; ++i) {
            size_t fnOff; uint32_t fnCnt = r.array(off + (size_t)i * langStride, fnOff);
            totalFiles += fnCnt;
        }
        s  = L"GW2 text manifest (txtm / TextPackManifest)\r\n";
        s += std::to_wstring(stringsPerFile) + L" strings per file, " + std::to_wstring(langCnt) +
             L" language(s), " + std::to_wstring(totalFiles) + L" strs file(s) referenced.\r\n\r\n"
             L"Maps a global textId to a localized string: strs file = textId / stringsPerFile,\r\n"
             L"string slot = textId % stringsPerFile. This is what cntc content names/descriptions\r\n"
             L"resolve through (see txtv for voices, txtV for gender variants).\r\n";
        return s;
    }
    if (castlemist::core::is_packfile(d, "txtv")) {                                                              // TextPackVoices
        // The same checked reader as the voice links and gw2dat_cli (review R46b M7).
        std::vector<castlemist::txtv::TextVoice> rows;
        s  = L"GW2 voice map (txtv / TextPackVoices)\r\n";
        if (!castlemist::txtv::read(d, rows))
            return s + L"The voice map does not read: its txtv chunk or its row array runs outside the file.\r\n";
        s += std::to_wstring(rows.size()) + L" textId -> voiceId mapping(s).\r\n\r\n"
             L"Resolves a spoken line's textId to its voice-audio id (ASND/ABNK).\r\n\r\n";
        const size_t nn = rows.size() < 40 ? rows.size() : 40;
        for (size_t i = 0; i < nn; ++i) {
            wchar_t line[64];
            swprintf(line, 64, L"  textId %-10u -> voiceId %-10u", rows[i].text_id, rows[i].voice_id);
            s += line;
            s += resolver(rows[i].text_id);   // the actual spoken line, when resolvable
            s += L"\r\n";
        }
        if (rows.size() > nn) s += L"  ...\r\n";
        return s;
    }
    if (castlemist::core::is_packfile(d, "txtV")) {           // TextPackVariants
        // Every pointer and count checked against the vari chunk (text_variants.h).
        std::vector<castlemist::txtvari::VariantRecord> rows;
        s  = L"GW2 text variants (txtV / TextPackVariants)\r\n";
        // Still a text preview when it does not read: the file is a txtV, and saying so
        // beats a generic binary view.
        if (!castlemist::txtvari::read(d, rows))
            return s + L"The variant map does not read: its vari chunk, its record array or a variant list "
                       L"runs outside the file.\r\n";
        const uint32_t cnt = static_cast<uint32_t>(rows.size());
        s += std::to_wstring(cnt) + L" textId -> variant textId list(s).\r\n\r\n"
             L"Resolves a base textId to gender/race/profession variant lines that cntc\r\n"
             L"content references (chosen per character at display time).\r\n\r\n";
        uint32_t nn = cnt < 40 ? cnt : 40;
        for (uint32_t i = 0; i < nn; ++i) {
            const uint32_t vc = rows[i].count;
            const uint32_t tid = rows[i].text_id;
            wchar_t line[64];
            swprintf(line, 64, L"  textId %-10u -> %-2u variant(s)", tid, vc);
            s += line;
            s += resolver(tid);   // the base line the variants are cast from
            s += L"\r\n";
            // The variant textIds themselves (each an alternate line), resolved too.
            for (uint32_t v = 0; v < vc && v < 4; ++v) {
                const uint32_t vtid = castlemist::txtvari::variant_id(d, rows[i], v);
                std::wstring vs = resolver(vtid);
                if (vs.empty()) continue;
                swprintf(line, 64, L"      variant %u: %u", v, vtid);
                s += line; s += vs; s += L"\r\n";
            }
        }
        if (cnt > nn) s += L"  ...\r\n";
        return s;
    }
    return {};
}


} // namespace castlemist::extract
