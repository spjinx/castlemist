/// @file
/// @brief Implementation of the index's type sniffer (sniff.h).
///
/// What each newer signature was checked against: the 3,362 entries the parser 2
/// sniffer filed as binary, riff, exe or asnd in the 2026-12-16 archive (see
/// tests/test_small_formats_dat.cpp, sniff_dat, for the census).

#include "castlemist/db/sniff.h"

#include "castlemist/native/gw2_audio.hpp"

#include <cstring>

namespace castlemist::db {
namespace {

struct Bytes {
    std::span<const uint8_t> d;
    size_t size() const { return d.size(); }
    bool has(size_t off, size_t n) const { return off <= d.size() && n <= d.size() - off; }
    bool eq(size_t off, const char* m, size_t n) const { return has(off, n) && std::memcmp(d.data() + off, m, n) == 0; }
    uint32_t u16le(size_t p) const { return has(p, 2) ? uint32_t(d[p] | (d[p + 1] << 8)) : 0; }
    uint32_t u32le(size_t p) const {
        return has(p, 4) ? uint32_t(d[p] | (d[p + 1] << 8) | (d[p + 2] << 16)) | (uint32_t(d[p + 3]) << 24) : 0;
    }
    uint32_t u16be(size_t p) const { return has(p, 2) ? uint32_t((d[p] << 8) | d[p + 1]) : 0; }
    uint32_t u32be(size_t p) const {
        return has(p, 4) ? (uint32_t(d[p]) << 24) | uint32_t((d[p + 1] << 16) | (d[p + 2] << 8) | d[p + 3]) : 0;
    }
};

std::string fourcc(const Bytes& b, size_t at) {
    std::string s;
    for (size_t i = at; i < at + 4 && i < b.size(); ++i) s.push_back((b.d[i] >= 32 && b.d[i] < 127) ? (char)b.d[i] : '.');
    return s;
}

/// "PE\0\0" at e_lfanew; DLL when its COFF Characteristics has IMAGE_FILE_DLL.
const char* pe_kind(const Bytes& b) {
    const uint32_t pe = b.u32le(0x3C);
    if (pe < 0x40 || !b.has(pe, 24) || !b.eq(pe, "PE\0\0", 4)) return "exe";  // MZ alone: as before
    return (b.u16le(pe + 22) & 0x2000) ? "dll" : "exe";
}

/// Bink 1 ("BIK" + a version letter) or Bink 2 ("KB2" + one), with the 44-byte header
/// the player's probe reads (media/video_player.cpp, probe): frames, a frame rate and
/// dimensions of 1 to 16384, and the file size it records (bytes 4-7, plus 8) no larger
/// than the payload.
bool is_bink(const Bytes& b) {
    if (!(b.eq(0, "BIK", 3) || b.eq(0, "KB2", 3)) || b.d[3] < 'a' || b.d[3] > 'z' || !b.has(0, 44)) return false;
    const uint32_t width = b.u32le(20), height = b.u32le(24);
    return uint64_t(b.u32le(4)) + 8 <= b.size() && b.u32le(8) != 0 && b.u32le(28) != 0 && width != 0 &&
           height != 0 && width <= 16384 && height <= 16384;
}

/// An Ogg page from byte 0: "OggS", stream structure version 0, header type flags 0-7,
/// and the 27-byte header, its segment table and the segments it sizes all inside the
/// payload.
bool is_ogg(const Bytes& b) {
    if (!b.eq(0, "OggS", 4) || !b.has(0, 27) || b.d[4] != 0 || b.d[5] > 7) return false;
    const size_t segments = b.d[26];
    if (!b.has(27, segments)) return false;
    size_t body = 0;
    for (size_t i = 0; i < segments; ++i) body += b.d[27 + i];
    return b.has(27 + segments, body);
}

/// MPEG-1, 2 or 2.5 Layer III audio from @p at: a frame header, and the frames it
/// chains to -- at least three, or at least two that end the payload exactly -- all of
/// the same version and sample rate. A lone header is only 11 set bits and a few legal
/// fields: a UTF-16LE byte-order mark and its first character, FF FE xx 00, pass as an
/// MPEG-1 Layer I one, and a frame length can match a payload's by chance. Layers I
/// and II are not called MP3.
bool is_layer3_audio(const Bytes& b, size_t at) {
    const uint8_t* p = b.d.data();
    const size_t n = b.size();
    int frames = 0;
    uint8_t first1 = 0, first2 = 0;
    while (frames < 3) {
        if (at == n && frames >= 2) return true;
        const size_t len = castlemist::audio::detail::mp3FrameLen(p, n, at);
        if (len < 4 || ((p[at + 1] >> 1) & 3) != 1) return false;  // layer bits 01: Layer III
        if (frames == 0) {
            first1 = p[at + 1] & 0x18;                               // version
            first2 = p[at + 2] & 0x0C;                               // sample rate
        } else if ((p[at + 1] & 0x18) != first1 || (p[at + 2] & 0x0C) != first2) {
            return false;
        }
        ++frames;
        at += len;
        if (at > n) return false;
    }
    return true;
}

/// An MP3 file: Layer III audio from byte 0, or after an ID3v2 tag (major version 2-4,
/// syncsafe size, a v2.4 footer counted) that ends inside the payload.
bool is_mp3(const Bytes& b) {
    if (!b.eq(0, "ID3", 3)) return is_layer3_audio(b, 0);
    const size_t tag = castlemist::audio::detail::id3Size(b.d.data(), b.size());
    if (!tag || tag == b.size()) return false;
    if (is_layer3_audio(b, tag)) return true;
    // An ID3 tag may precede a PF ASND instead of the frames themselves.
    // Require a complete embedded Layer III stream, never just the tag or magic.
    castlemist::audio::AsndInfo sound;
    return castlemist::audio::parseAsnd(b.d.data() + tag, b.size() - tag, sound) &&
           sound.whole() && sound.codec == castlemist::audio::CODEC_MP3;
}

/// WOFF / WOFF2: "wOFF" / "wOF2", and the header's total length is the payload's.
bool is_woff(const Bytes& b) {
    return (b.eq(0, "wOFF", 4) || b.eq(0, "wOF2", 4)) && b.has(0, 12) && b.u32be(8) == b.size();
}

/// An sfnt (TrueType or OpenType) font: a known version tag and a table directory
/// whose every record has a printable tag and lies inside the payload.
bool is_sfnt(const Bytes& b) {
    if (!(b.eq(0, "\0\1\0\0", 4) || b.eq(0, "OTTO", 4) || b.eq(0, "true", 4))) return false;
    const uint32_t tables = b.u16be(4);
    if (tables == 0 || tables > 128 || !b.has(12, 16 * size_t(tables))) return false;
    for (uint32_t i = 0; i < tables; ++i) {
        const size_t r = 12 + 16 * size_t(i);
        for (int k = 0; k < 4; ++k)
            if (b.d[r + k] < 0x20 || b.d[r + k] > 0x7E) return false;
        const uint64_t off = b.u32be(r + 8), len = b.u32be(r + 12);
        if (off + len > b.size()) return false;
    }
    return true;
}

/// An Embedded OpenType font: EOTSize is the payload size, a known version, and the
/// 0x504C magic at +34.
bool is_eot(const Bytes& b) {
    if (!b.has(0, 36) || b.u32le(0) != b.size() || b.u32le(4) > b.size()) return false;
    const uint32_t v = b.u32le(8);
    return (v == 0x00010000 || v == 0x00020001 || v == 0x00020002) && b.u16le(34) == 0x504C;
}

/// A Flash movie: "FWS" (stored; its length is the payload's) or "CWS" (zlib after
/// the 8-byte header, so a valid zlib header follows and the stored length is at
/// least the payload's).
bool is_swf(const Bytes& b) {
    if (!b.has(0, 10) || !(b.eq(0, "FWS", 3) || b.eq(0, "CWS", 3)) || b.d[3] == 0 || b.d[3] > 64) return false;
    const uint32_t len = b.u32le(4);
    if (b.d[0] == 'F') return len == b.size();
    const uint32_t cmf = b.d[8], flg = b.d[9];
    return len >= b.size() && (cmf & 0x0F) == 8 && ((cmf << 8) | flg) % 31 == 0;
}

/// A Chromium .pak, version 5: {u32 5, u32 encoding, u16 resources, u16 aliases},
/// then resources + 1 {u16 id, u32 offset} (ids ascending, offsets from the end of
/// the tables, never decreasing, the extra entry's being the payload size), then the
/// aliases' {u16 id, u16 index}.
bool is_pak5(const Bytes& b) {
    if (b.u32le(0) != 5 || !b.has(0, 12) || b.u32le(4) > 2) return false;
    const size_t count = b.u16le(8), aliases = b.u16le(10);
    const size_t tables = 12 + (count + 1) * 6 + aliases * 4;
    if (count == 0 || !b.has(0, tables)) return false;
    uint32_t prev_id = 0, prev_off = uint32_t(tables);
    for (size_t i = 0; i <= count; ++i) {
        const size_t e = 12 + i * 6;
        const uint32_t id = b.u16le(e), off = b.u32le(e + 2);
        if ((i > 0 && i < count && id <= prev_id) || off < prev_off || off > b.size()) return false;
        if (i == 0 && off != tables) return false;
        prev_id = id;
        prev_off = off;
    }
    return prev_off == b.size();
}

/// An ICU common data file: headerSize, the 0xDA 0x27 magic, and data format "CmnD".
bool is_icu_common(const Bytes& b) {
    return b.has(0, 16) && b.d[2] == 0xDA && b.d[3] == 0x27 && b.eq(12, "CmnD", 4) && b.u16le(0) <= b.size();
}

/// A V8 startup snapshot blob: {u32 contexts, u32 rehashability 0/1, u32 checksum}
/// then the V8 version as a NUL-padded "a.b.c.d" string of 64 bytes.
bool is_v8_snapshot(const Bytes& b) {
    if (!b.has(0, 12 + 64) || b.u32le(0) == 0 || b.u32le(0) > 64 || b.u32le(4) > 1) return false;
    size_t i = 12, dots = 0, digits = 0;
    for (; i < 12 + 64 && b.d[i] != 0; ++i) {
        if (b.d[i] == '.') {
            if (digits == 0) return false;
            ++dots;
            digits = 0;
        } else if (b.d[i] >= '0' && b.d[i] <= '9') {
            ++digits;
        } else {
            return false;
        }
    }
    if (dots != 3 || digits == 0) return false;
    for (; i < 12 + 64; ++i)
        if (b.d[i] != 0) return false;
    return true;
}

/// Text: the whole payload strict UTF-8 (no overlong form, no surrogate, nothing past
/// U+10FFFF; an optional byte-order mark) whose every code point is printable or
/// whitespace: no C0 control but tab, line feed, form feed and carriage return, no
/// DEL, no C1 control (U+0080-U+009F), and so no NUL.
bool is_utf8_text(const Bytes& b) {
    const uint8_t* p = b.d.data();
    const size_t n = b.size();
    size_t i = b.eq(0, "\xEF\xBB\xBF", 3) ? 3 : 0;
    while (i < n) {
        const uint8_t c = p[i];
        size_t len;
        uint32_t cp, min;
        if (c < 0x80) { len = 1; cp = c; min = 0; }
        else if ((c & 0xE0) == 0xC0) { len = 2; cp = c & 0x1F; min = 0x80; }
        else if ((c & 0xF0) == 0xE0) { len = 3; cp = c & 0x0F; min = 0x800; }
        else if ((c & 0xF8) == 0xF0) { len = 4; cp = c & 0x07; min = 0x10000; }
        else return false;
        if (len > n - i) return false;
        for (size_t k = 1; k < len; ++k) {
            if ((p[i + k] & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (p[i + k] & 0x3F);
        }
        if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        if (cp < 0x20 && cp != '\t' && cp != '\n' && cp != '\v' && cp != '\f' && cp != '\r') return false;
        if (cp >= 0x7F && cp <= 0x9F) return false;
        i += len;
    }
    return true;
}

} // namespace

Sniff sniff_payload(std::span<const uint8_t> d) {
    const Bytes b{d};
    if (b.size() < 4) return {"empty", ""};
    // The ten original checks, in their original order (sniff.h).
    if (d[0] == 'P' && d[1] == 'F') return {"packfile", b.size() >= 12 ? fourcc(b, 8) : std::string()};
    // The ArenaNet texture family. The C-prefixed variants are listed alongside the
    // A-prefixed ones because the archive really does carry them -- there is a CTEU
    // entry in a retail dat that would otherwise be filed as "binary".
    static const char* atex[] = {"ATEX", "ATTX", "ATEC", "ATEP", "ATEU", "ATET",
                                 "CTEX", "CTTX", "CTEC", "CTEP", "CTEU", "CTET"};
    for (const char* m : atex)
        if (b.eq(0, m, 4)) return {"texture", ""};
    if (b.eq(0, "DDS ", 4)) return {"dds", ""};
    if (b.eq(0, "strs", 4)) return {"strs", ""};
    if (b.eq(0, "RIFF", 4)) return {b.eq(8, "WEBP", 4) ? "webp" : "riff", ""};
    if (b.eq(0, "\x89PNG", 4)) return {"png", ""};
    if (d[0] == 0xFF && d[1] == 0xD8) return {"jpeg", ""};
    if (b.eq(0, "MZ", 2)) return {pe_kind(b), ""};
    if (b.eq(0, "asnd", 4)) {
        // The codec byte: 1 MP3 (all 15 raw asnd in the 2026-12-16 archive, each with an
        // MPEG frame right after its 36-byte header), 2 Ogg (none in that archive).
        const uint8_t codec = b.has(8, 1) ? d[8] : 0;
        return {"asnd", codec == 1 ? "mp3" : codec == 2 ? "ogg" : ""};
    }
    // Everything below was "binary" before parser version 3.
    if (is_bink(b)) return {"bink", ""};
    if (is_ogg(b)) return {"ogg", ""};
    if (is_mp3(b)) return {"mp3", ""};
    if (is_woff(b)) return {"woff", ""};
    if (is_sfnt(b)) return {"ttf", ""};
    if (is_eot(b)) return {"eot", ""};
    if (is_swf(b)) return {"swf", ""};
    if (is_pak5(b)) return {"pak", ""};
    if (is_icu_common(b)) return {"icu", ""};
    if (is_v8_snapshot(b)) return {"v8", ""};
    if (is_utf8_text(b)) return {"text", ""};
    return {"binary", ""};
}

std::string payload_magic(std::span<const uint8_t> d) {
    return d.size() >= 4 ? fourcc(Bytes{d}, 0) : std::string();
}

std::vector<PayloadChunk> payload_chunks(std::span<const uint8_t> d) {
    std::vector<PayloadChunk> out;
    if (d.size() < 12) return out;
    const Bytes b{d};
    size_t pos = b.u16le(6);  // headerSize
    int guard = 0;
    while (pos + 8 <= d.size() && guard++ < 4096) {
        const uint32_t chunk_size = b.u32le(pos + 4);
        // The chunk's data starts after the 8-byte header; its first field is the version.
        out.push_back({fourcc(b, pos), chunk_size, static_cast<int>(b.u16le(pos + 8))});
        const size_t next = pos + 8 + chunk_size;
        if (next <= pos) break;
        pos = next;
    }
    return out;
}

} // namespace castlemist::db
