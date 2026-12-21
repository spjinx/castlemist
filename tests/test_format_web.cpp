/// @file
/// @brief Tests for the web browser formats (castlemist/format/web_*.h): bounded
///        unpacking, Chromium resource packs, ICU common data and resource bundles,
///        V8 startup snapshots and Flash movies, on fixtures built here byte by byte.

#include "test_framework.h"

#include "castlemist/format/web_icu.h"
#include "castlemist/format/web_inflate.h"
#include "castlemist/format/web_pak.h"
#include "castlemist/format/web_swf.h"
#include "castlemist/format/web_v8.h"

#include <cstring>
#include <string>
#include <vector>

namespace web = castlemist::format::web;

namespace {

using Bytes = std::vector<uint8_t>;

void put16(Bytes& b, uint32_t v) {
    b.push_back(uint8_t(v));
    b.push_back(uint8_t(v >> 8));
}
void put32(Bytes& b, uint32_t v) {
    put16(b, v & 0xFFFF);
    put16(b, v >> 16);
}
void set32(Bytes& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * i));
}
void put(Bytes& b, const std::string& s) { b.insert(b.end(), s.begin(), s.end()); }
Bytes bytes(const std::string& s) { return Bytes(s.begin(), s.end()); }

/// A deflate stream of one stored block (RFC 1951 BTYPE 00): every inflater reads it.
Bytes deflate_stored(const Bytes& raw) {
    Bytes b;
    b.push_back(0x01);   // BFINAL, stored
    put16(b, uint32_t(raw.size()));
    put16(b, uint32_t(~raw.size()) & 0xFFFF);
    b.insert(b.end(), raw.begin(), raw.end());
    return b;
}
Bytes zlib_stored(const Bytes& raw) {
    Bytes b = {0x78, 0x01};
    const Bytes d = deflate_stored(raw);
    b.insert(b.end(), d.begin(), d.end());
    const uint32_t a = web::adler32(raw.data(), raw.size());
    for (int i = 3; i >= 0; --i) b.push_back(uint8_t(a >> (8 * i)));
    return b;
}
Bytes gzip_stored(const Bytes& raw, uint32_t isize_override = 0xFFFFFFFFu) {
    Bytes b = {0x1F, 0x8B, 0x08, 0x00, 0, 0, 0, 0, 0x00, 0x03};
    const Bytes d = deflate_stored(raw);
    b.insert(b.end(), d.begin(), d.end());
    put32(b, web::crc32(raw.data(), raw.size()));
    put32(b, isize_override == 0xFFFFFFFFu ? uint32_t(raw.size()) : isize_override);
    return b;
}

// "body { color: red; }\n", brotli quality 11 (made with the brotli tool).
const Bytes kBrotliCss = {0x21, 0x50, 0x00, 0x04, 0x62, 0x6f, 0x64, 0x79, 0x20, 0x7b, 0x20, 0x63, 0x6f, 0x6c,
                          0x6f, 0x72, 0x3a, 0x20, 0x72, 0x65, 0x64, 0x3b, 0x20, 0x7d, 0x0a, 0x03};

Bytes chromium_brotli(const Bytes& stream, uint64_t size) {
    Bytes b = {0x1E, 0x9B};
    for (int i = 0; i < 6; ++i) b.push_back(uint8_t(size >> (8 * i)));
    b.insert(b.end(), stream.begin(), stream.end());
    return b;
}

} // namespace

// ------------------------------------------------------------------ inflate --

CM_TEST(web_inflate, checksums_match_the_published_values) {
    const Bytes w = bytes("Wikipedia");
    CHECK_EQ(web::adler32(w.data(), w.size()), 0x11E60398u);
    const Bytes q = bytes("123456789");
    CHECK_EQ(web::crc32(q.data(), q.size()), 0xCBF43926u);
    // V8's form starts at 0: the low half is the plain byte sum.
    CHECK_EQ(web::adler32(q.data(), q.size(), 0) & 0xFFFF, uint32_t('1' + '2' + '3' + '4' + '5' + '6' + '7' + '8' + '9'));
}

CM_TEST(web_inflate, gzip_unpacks_to_exactly_its_declared_size) {
    const Bytes raw = bytes("p { margin: 0; }");
    const Bytes gz = gzip_stored(raw);
    CHECK(web::packing_of(gz.data(), gz.size()) == web::Packing::Gzip);
    CHECK_EQ(web::declared_size(gz.data(), gz.size()), uint64_t(raw.size()));
    const web::Unpacked u = web::unpack(gz.data(), gz.size());
    CHECK(u.ok);
    CHECK(u.bytes == raw);
}

CM_TEST(web_inflate, a_gzip_bomb_is_refused_before_allocating) {
    // ISIZE claims 4 GiB - 1: over the limit, refused without inflating.
    const Bytes gz = gzip_stored(bytes("tiny"), 0xFFFFFFF0u);
    const web::Unpacked u = web::unpack(gz.data(), gz.size(), size_t(1) << 20);
    CHECK_FALSE(u.ok);
    CHECK(u.why.find("limit") != std::string::npos);
    CHECK(u.bytes.empty());
}

CM_TEST(web_inflate, gzip_longer_or_shorter_than_declared_fails) {
    const Bytes raw = bytes("0123456789abcdef");
    // The stream holds 16 bytes; a trailer saying 5 must not overrun a 5-byte buffer.
    const Bytes longer = gzip_stored(raw, 5);
    CHECK_FALSE(web::unpack(longer.data(), longer.size()).ok);
    const Bytes shorter = gzip_stored(raw, 40);
    CHECK_FALSE(web::unpack(shorter.data(), shorter.size()).ok);
    // A damaged CRC.
    Bytes bad = gzip_stored(raw);
    bad[bad.size() - 8] ^= 0xFF;
    const web::Unpacked u = web::unpack(bad.data(), bad.size());
    CHECK_FALSE(u.ok);
    CHECK(u.why.find("CRC") != std::string::npos);
}

CM_TEST(web_inflate, zlib_needs_the_exact_size) {
    const Bytes raw = bytes("hello swf body");
    const Bytes z = zlib_stored(raw);
    Bytes out;
    std::string why;
    CHECK(web::zlib_inflate(z.data(), z.size(), raw.size(), 1 << 20, out, why));
    CHECK(out == raw);
    CHECK_FALSE(web::zlib_inflate(z.data(), z.size(), raw.size() - 1, 1 << 20, out, why));
    CHECK_FALSE(web::zlib_inflate(z.data(), z.size(), 1u << 30, 1 << 20, out, why));
    CHECK(why.find("limit") != std::string::npos);
    // Padding after the Adler-32 (as the game's CWS movie has) is ignored; the
    // checksum is still read right after the stream.
    Bytes padded = z;
    padded.insert(padded.end(), {0xAB, 0xA0, 0xF9, 0xDD});
    CHECK(web::zlib_inflate(padded.data(), padded.size(), raw.size(), 1 << 20, out, why));
    CHECK(out == raw);
    padded[z.size() - 1] ^= 1;
    CHECK_FALSE(web::zlib_inflate(padded.data(), padded.size(), raw.size(), 1 << 20, out, why));
    // A gzip member stays exact: nothing may follow its trailer.
    Bytes gz = gzip_stored(raw);
    gz.push_back(0);
    CHECK_FALSE(web::unpack(gz.data(), gz.size()).ok);
}

CM_TEST(web_inflate, chromium_brotli_unpacks_when_the_decoder_is_there) {
    const Bytes css = bytes("body { color: red; }\n");
    const Bytes packed = chromium_brotli(kBrotliCss, css.size());
    CHECK(web::packing_of(packed.data(), packed.size()) == web::Packing::Brotli);
    CHECK_EQ(web::declared_size(packed.data(), packed.size()), uint64_t(css.size()));
    const web::Unpacked u = web::unpack(packed.data(), packed.size());
    if (web::brotli_available()) {
        CHECK(u.ok);
        CHECK(u.bytes == css);
        // A size smaller than the stream: refused, nothing written past it.
        const Bytes lying = chromium_brotli(kBrotliCss, 4);
        CHECK_FALSE(web::unpack(lying.data(), lying.size()).ok);
    } else {
        CHECK_FALSE(u.ok);
        CHECK(u.why.find("not available") != std::string::npos);
    }
    // A declared size over the limit is refused whether or not the decoder is there.
    const Bytes bomb = chromium_brotli(kBrotliCss, uint64_t(1) << 40);
    const web::Unpacked b = web::unpack(bomb.data(), bomb.size());
    CHECK_FALSE(b.ok);
    CHECK(b.why.find("limit") != std::string::npos);
    std::printf("    %s\n", web::brotli_status().c_str());
}

// --------------------------------------------------------------------- pak --

namespace {

/// A v5 pack of @p res (ids ascending) and @p aliases {id, index}.
Bytes pak5(const std::vector<std::pair<uint16_t, Bytes>>& res, const std::vector<std::pair<uint16_t, uint16_t>>& aliases = {}) {
    Bytes b;
    put32(b, 5);
    b.push_back(1);   // UTF-8
    b.push_back(0);
    b.push_back(0);
    b.push_back(0);
    put16(b, uint32_t(res.size()));
    put16(b, uint32_t(aliases.size()));
    uint32_t off = uint32_t(12 + (res.size() + 1) * 6 + aliases.size() * 4);
    for (const auto& [id, data] : res) {
        put16(b, id);
        put32(b, off);
        off += uint32_t(data.size());
    }
    put16(b, 0);
    put32(b, off);
    for (const auto& [id, index] : aliases) {
        put16(b, id);
        put16(b, index);
    }
    for (const auto& r : res) b.insert(b.end(), r.second.begin(), r.second.end());
    return b;
}

} // namespace

CM_TEST(web_pak, a_version_5_pack_lists_resources_and_aliases) {
    const Bytes png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 0};
    const Bytes css = bytes(":root { --x: 1px; }\nbody { margin: 0; padding: 0; color: red; }\n");
    const Bytes js = bytes("// Copyright\nexport function f() { const a = 1; return a; }\n");
    const Bytes pak = pak5({{101, png}, {200, gzip_stored(css)}, {300, js}}, {{7, 0}});
    web::PakFile p = web::read_pak(pak.data(), pak.size());
    CHECK(p.ok);
    CHECK_EQ(p.version, 5u);
    CHECK_EQ(p.encoding, 1u);
    CHECK_EQ(p.resources, size_t(3));
    CHECK_EQ(p.aliases, size_t(1));
    if (!p.ok) return;
    CHECK_EQ(p.entries.size(), size_t(4));
    CHECK_EQ(p.entries[1].id, 200);
    CHECK_EQ(p.entries[3].id, 7);
    CHECK_EQ(p.entries[3].alias_of, 0);
    web::classify_pak(p, pak.data(), pak.size());
    CHECK(p.entries[0].kind == web::PakKind::Png);
    CHECK(p.entries[1].kind == web::PakKind::Css);
    CHECK(p.entries[1].packing == web::Packing::Gzip);
    CHECK_EQ(p.entries[1].size, uint64_t(css.size()));
    CHECK(p.entries[2].kind == web::PakKind::JavaScript);
    CHECK(p.entries[3].kind == web::PakKind::Png);   // the alias takes its target's kind
    const web::Unpacked u = web::pak_resource(p, pak.data(), pak.size(), 1);
    CHECK(u.ok);
    CHECK(u.bytes == css);
    const web::Unpacked a = web::pak_resource(p, pak.data(), pak.size(), 3);
    CHECK(a.ok);
    CHECK(a.bytes == png);
}

CM_TEST(web_pak, a_version_4_pack_reads) {
    Bytes b;
    put32(b, 4);
    put32(b, 2);
    b.push_back(1);
    const uint32_t base = 9 + 3 * 6;
    put16(b, 1);
    put32(b, base);
    put16(b, 2);
    put32(b, base + 5);
    put16(b, 0);
    put32(b, base + 9);
    put(b, "hello");
    put(b, "{\"a\"");
    const web::PakFile p = web::read_pak(b.data(), b.size());
    CHECK(p.ok);
    CHECK_EQ(p.version, 4u);
    CHECK_EQ(p.entries.size(), size_t(2));
    if (p.entries.size() == 2) CHECK_EQ(p.entries[1].stored, 4u);
}

CM_TEST(web_pak, damaged_tables_are_refused) {
    Bytes pak = pak5({{1, bytes("aa")}, {2, bytes("bb")}});
    // Offsets out of order.
    Bytes bad = pak;
    set32(bad, 12 + 6 + 2, 3);
    CHECK_FALSE(web::read_pak(bad.data(), bad.size()).ok);
    // A count the file cannot hold (v4's is 32 bits: nothing is reserved for it).
    Bytes v4;
    put32(v4, 4);
    put32(v4, 0xFFFFFFF0u);
    v4.push_back(1);
    CHECK_FALSE(web::read_pak(v4.data(), v4.size()).ok);
    // An alias past the resources.
    const Bytes alias = pak5({{1, bytes("aa")}}, {{9, 4}});
    CHECK_FALSE(web::read_pak(alias.data(), alias.size()).ok);
    // Ids not ascending.
    const Bytes order = pak5({{5, bytes("aa")}, {3, bytes("bb")}});
    CHECK_FALSE(web::read_pak(order.data(), order.size()).ok);
    // Short, and another version.
    CHECK_FALSE(web::read_pak(pak.data(), 6).ok);
    Bytes v9 = pak;
    set32(v9, 0, 9);
    CHECK_FALSE(web::read_pak(v9.data(), v9.size()).ok);
}

CM_TEST(web_pak, chromium_text_keeps_its_pack_kind) {
    using K = web::PakKind;
    auto kind = [](const std::string& s) {
        return web::sniff_resource(reinterpret_cast<const uint8_t*>(s.data()), s.size());
    };
    CHECK(kind(R"(import*as e from"./bindings.js";const css=":root {color:red;display:flex;padding:4px;}";)") == K::JavaScript);
    CHECK(kind("Open in new tab") == K::Plain);
    CHECK(kind("create, start, open, make, new") == K::Plain);
    CHECK(kind("/* Chromium */\n.cr-dialog-container { display: var(--layout); color: var(--text); }") == K::Css);
    CHECK(kind("{\n // extension manifest\n \"name\": \"x\"\n}") == K::Json);
    // A long BSD notice can dwarf the stylesheet that follows it.
    const std::string notice = "/* Redistribution and use in source and binary forms " + std::string(1024, ' ') + "*/\n";
    CHECK(kind(notice + ":root { color: red; }") == K::Css);
    CHECK(kind("# Audit usage of navigator.userAgent\n") == K::Documentation);
    CHECK(kind("See <a href=\"$1\">details</a>") == K::Html);
    CHECK(kind("Share files. <a>Learn more</a>") == K::Html);
    CHECK(kind("Access to <span jscontent=\"hostName\"></span> was denied") == K::Plain);
}

CM_TEST(web_pak, resource_kinds_come_from_the_bytes) {
    auto kind = [](const std::string& s) {
        const Bytes b = bytes(s);
        return web::sniff_resource(b.data(), b.size());
    };
    CHECK(kind("{\n  \"name\": \"x\"\n}") == web::PakKind::Json);
    CHECK(kind("[1, 2]") == web::PakKind::Json);
    CHECK(kind("<?xml version=\"1.0\"?>\n<svg xmlns=\"http://www.w3.org/2000/svg\"></svg>") == web::PakKind::Xml);
    CHECK(kind("<svg viewBox=\"0 0 1 1\"/>") == web::PakKind::Xml);
    CHECK(kind("<!-- Copyright -->\n<!doctype html><html></html>") == web::PakKind::Html);
    CHECK(kind("<style>p { color: red }</style><div><svg></svg></div>") == web::PakKind::Html);
    CHECK(kind("/* Copyright */\n.a { display: flex; padding: 4px; }\n@media (x) { .b { margin: 0; } }") == web::PakKind::Css);
    CHECK(kind("// Copyright\n'use strict';\nconst x = () => { return this.y; };") == web::PakKind::JavaScript);
    CHECK(kind("Chromium") == web::PakKind::Plain);
    CHECK(kind("en-US,en") == web::PakKind::Plain);
    const Bytes bin = {0x08, 0x32, 0x15, 0x0A, 0x00, 0x01};
    CHECK(web::sniff_resource(bin.data(), bin.size()) == web::PakKind::Binary);
    const Bytes webp = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'E', 'B', 'P'};
    CHECK(web::sniff_resource(webp.data(), webp.size()) == web::PakKind::Webp);
    // An AVIF compatible brand is enough even when the primary brand is mif1.
    const Bytes avif = {0, 0, 0, 20, 'f', 't', 'y', 'p', 'm', 'i', 'f', '1',
                        0, 0, 0, 0, 'a', 'v', 'i', 'f'};
    CHECK(web::sniff_resource(avif.data(), avif.size()) == web::PakKind::Avif);
    CHECK(web::sniff_resource(avif.data(), avif.size() - 1) == web::PakKind::Binary);
    const Bytes woff2 = {'w', 'O', 'F', '2', 0, 1, 0, 0};
    CHECK(web::sniff_resource(woff2.data(), woff2.size()) == web::PakKind::Font);
    const Bytes ttf = {0, 1, 0, 0, 0, 0x0F, 0, 0, 0, 0, 0, 0};
    CHECK(web::sniff_resource(ttf.data(), ttf.size()) == web::PakKind::Font);
    std::string note;
    const Bytes flac = bytes("fLaC\x00\x00\x00\x22");
    CHECK(web::sniff_resource(flac.data(), flac.size(), &note) == web::PakKind::Binary);
    CHECK_EQ(note, std::string("FLAC audio"));
    // Overlong UTF-8 is not text.
    const Bytes overlong = {'a', 0xC0, 0xAF};
    CHECK(web::sniff_resource(overlong.data(), overlong.size()) == web::PakKind::Binary);
}

// ---------------------------------------------------------------------- v8 --

namespace {

Bytes v8_blob(uint32_t contexts, bool good_magic = true) {
    Bytes b;
    put32(b, contexts);
    put32(b, 1);
    put32(b, 0);   // checksum, set below
    std::string v = "10.3.174.18";
    v.resize(64, '\0');
    put(b, v);
    const uint32_t header = 76 + 4 * (2 + contexts);
    // Sections of 20 bytes each: startup, read-only, shared heap, contexts.
    for (uint32_t i = 0; i < 2 + contexts; ++i) put32(b, header + 20 * (i + 1));
    for (uint32_t i = 0; i < 3 + contexts; ++i) {
        put32(b, good_magic || i == 0 ? 0xC0DE0560u : 0x12345678u);
        for (int k = 0; k < 16; ++k) b.push_back(uint8_t(i * 16 + k));
    }
    set32(b, 8, web::adler32(b.data() + 12, b.size() - 12, 0));
    return b;
}

} // namespace

CM_TEST(web_v8, the_header_checksum_and_sections_read) {
    const Bytes b = v8_blob(3);
    CHECK(web::is_v8_snapshot(b.data(), b.size()));
    const web::V8Snapshot s = web::read_v8_snapshot(b.data(), b.size());
    CHECK(s.ok);
    CHECK_EQ(s.contexts, 3u);
    CHECK(s.rehashable);
    CHECK(s.checksum_ok);
    CHECK_EQ(s.version, std::string("10.3.174.18"));
    CHECK_EQ(s.chromium, 103);
    CHECK_EQ(s.external_refs, 0x560u);
    CHECK_EQ(s.sections.size(), size_t(6));
    if (s.sections.size() == 6) {
        CHECK_EQ(s.sections[0].name, std::string("Startup"));
        CHECK_EQ(s.sections[5].name, std::string("Context 2"));
        CHECK_EQ(s.sections[5].size, 20u);
    }
}

CM_TEST(web_v8, a_bad_checksum_or_section_is_reported_not_trusted) {
    Bytes b = v8_blob(1);
    b[b.size() - 1] ^= 1;
    web::V8Snapshot s = web::read_v8_snapshot(b.data(), b.size());
    CHECK(s.ok);
    CHECK_FALSE(s.checksum_ok);
    const Bytes m = v8_blob(1, false);
    s = web::read_v8_snapshot(m.data(), m.size());
    CHECK(s.ok);
    CHECK(s.sections.empty());
    // Not a snapshot: a version string that is not "a.b.c.d".
    Bytes bad = v8_blob(1);
    bad[13] = 'x';
    CHECK_FALSE(web::read_v8_snapshot(bad.data(), bad.size()).ok);
}

CM_TEST(web_v8, chromium_milestones_follow_the_v8_version) {
    CHECK_EQ(web::chromium_of_v8("10.3.174.18"), 103);
    CHECK_EQ(web::chromium_of_v8("9.1.269.36"), 91);
    CHECK_EQ(web::chromium_of_v8("11.0.226.13"), 110);
    CHECK_EQ(web::chromium_of_v8("5.9.211.31"), 0);   // before the scheme
    CHECK_EQ(web::chromium_of_v8("x"), 0);
}

// --------------------------------------------------------------------- swf --

namespace {

struct BitWriter {
    Bytes b;
    int used = 8;
    void bits(uint32_t v, int count) {
        for (int i = count - 1; i >= 0; --i) {
            if (used == 8) {
                b.push_back(0);
                used = 0;
            }
            if ((v >> i) & 1) b.back() |= uint8_t(0x80 >> used);
            ++used;
        }
    }
};

void tag(Bytes& b, uint16_t code, const Bytes& data) {
    if (data.size() < 63) {
        put16(b, uint32_t(code) << 6 | uint32_t(data.size()));
    } else {
        put16(b, uint32_t(code) << 6 | 0x3F);
        put32(b, uint32_t(data.size()));
    }
    b.insert(b.end(), data.begin(), data.end());
}

/// A movie body (after the 8-byte header): stage 500 x 375, 24 fps, 1 frame.
Bytes swf_body(bool with_shape) {
    BitWriter r;
    r.bits(15, 5);
    r.bits(0, 15);
    r.bits(10000, 15);
    r.bits(0, 15);
    r.bits(7500, 15);
    Bytes b = r.b;
    b.push_back(0);    // 24.0 fps, 8.8
    b.push_back(24);
    put16(b, 1);
    tag(b, 69, {0x08, 0, 0, 0});
    tag(b, 9, {0x33, 0x66, 0x99});
    Bytes meta;
    put(meta, "<rdf:RDF><rdf:Description><dc:title><rdf:Alt><rdf:li>A test</rdf:li></rdf:Alt></dc:title></rdf:Description></rdf:RDF>");
    tag(b, 77, meta);
    Bytes abc;
    put32(abc, 1);
    put(abc, "frame1");
    abc.push_back(0);
    put16(abc, 16);
    put16(abc, 46);
    abc.push_back(0);   // ints
    abc.push_back(0);   // uints
    abc.push_back(0);   // doubles
    abc.push_back(3);   // strings: "", then 2
    abc.push_back(13);
    put(abc, "flash.display");
    abc.push_back(6);
    put(abc, "Simple");
    abc.push_back(2);   // namespaces: 1
    abc.push_back(0x16);
    abc.push_back(1);
    tag(b, 82, abc);
    if (with_shape) {
        tag(b, 2, {1, 0, 0, 0, 0, 0});
        tag(b, 26, {0x06, 1, 0, 1, 0});
    }
    Bytes sym;
    put16(sym, 1);
    put16(sym, 0);
    put(sym, "Simple");
    sym.push_back(0);
    tag(b, 76, sym);
    tag(b, 1, {});
    tag(b, 0, {});
    return b;
}

Bytes swf(char kind, const Bytes& body) {
    Bytes b = {uint8_t(kind), 'W', 'S', 14};
    put32(b, uint32_t(8 + body.size()));
    if (kind == 'F') {
        b.insert(b.end(), body.begin(), body.end());
    } else {
        const Bytes z = zlib_stored(body);
        b.insert(b.end(), z.begin(), z.end());
    }
    return b;
}

} // namespace

CM_TEST(web_swf, a_zlib_movie_reads_its_stage_tags_and_code) {
    const Bytes movie = swf('C', swf_body(false));
    CHECK(web::is_swf(movie.data(), movie.size()));
    const web::SwfMovie m = web::read_swf(movie.data(), movie.size());
    CHECK(m.ok);
    CHECK_EQ(m.compression, 'C');
    CHECK_EQ(int(m.version), 14);
    CHECK_EQ(m.xmax, 10000);
    CHECK_EQ(m.ymax, 7500);
    CHECK_NEAR(m.frame_rate, 24.0, 1e-9);
    CHECK_EQ(int(m.frames), 1);
    CHECK(m.tags_complete);
    CHECK(m.as3);
    CHECK(m.has_background);
    CHECK_EQ(m.background, 0x336699u);
    CHECK_EQ(m.title, std::string("A test"));
    CHECK_EQ(m.symbol_classes.size(), size_t(1));
    CHECK_EQ(m.abc_blocks, size_t(1));
    CHECK_EQ(m.abc_strings.size(), size_t(2));
    CHECK_EQ(m.abc_packages.size(), size_t(1));
    if (!m.abc_packages.empty()) CHECK_EQ(m.abc_packages[0], std::string("flash.display"));
    CHECK_EQ(m.shapes, size_t(0));
    CHECK_EQ(m.first_frame_placements, size_t(0));
}

CM_TEST(web_swf, an_uncompressed_movie_counts_what_frame_one_places) {
    const Bytes movie = swf('F', swf_body(true));
    const web::SwfMovie m = web::read_swf(movie.data(), movie.size());
    CHECK(m.ok);
    CHECK_EQ(m.shapes, size_t(1));
    CHECK_EQ(m.first_frame_placements, size_t(1));
    CHECK_EQ(web::swf_tag_name(26), std::string("PlaceObject2"));
    CHECK_EQ(web::swf_tag_name(500), std::string("Tag 500"));
}

CM_TEST(web_swf, damaged_movies_fail_or_stop_cleanly) {
    // A declared length past the limit: refused before inflating.
    Bytes huge = swf('C', swf_body(false));
    set32(huge, 4, 0xFFFFFFF0u);
    web::SwfMovie m = web::read_swf(huge.data(), huge.size());
    CHECK_FALSE(m.ok);
    // A declared length shorter than the stream: the inflater must not overrun.
    Bytes shorter = swf('C', swf_body(false));
    set32(shorter, 4, 40);
    CHECK_FALSE(web::read_swf(shorter.data(), shorter.size()).ok);
    // LZMA: recognised, not unpacked.
    Bytes lzma = swf('F', swf_body(false));
    lzma[0] = 'Z';
    m = web::read_swf(lzma.data(), lzma.size());
    CHECK_FALSE(m.ok);
    CHECK(m.error.find("LZMA") != std::string::npos);
    // A tag that claims more than the body: the tags before it stay.
    Bytes cut = swf('F', swf_body(false));
    cut.resize(cut.size() - 6);
    m = web::read_swf(cut.data(), cut.size());
    CHECK(m.ok);
    CHECK_FALSE(m.tags_complete);
    CHECK(!m.tags.empty());
}

// --------------------------------------------------------------------- icu --

namespace {

/// An ICU data item header of @p size bytes: format @p fmt, version @p fv.0.0.0.
Bytes icu_header(const char* fmt, uint8_t fv, uint16_t size, const std::string& copyright = {}) {
    Bytes b;
    put16(b, size);
    b.push_back(0xDA);
    b.push_back(0x27);
    put16(b, 20);
    put16(b, 0);
    b.push_back(0);   // little-endian
    b.push_back(0);   // ASCII
    b.push_back(2);   // sizeof(UChar)
    b.push_back(0);
    put(b, fmt);
    b.push_back(fv);
    b.push_back(0);
    b.push_back(0);
    b.push_back(0);
    b.push_back(3);
    b.push_back(0);
    b.push_back(0);
    b.push_back(0);
    put(b, copyright);
    b.resize(size, 0);
    return b;
}

/// A format 2 bundle: { Version: 41, greet: "Hello", list [ "Hello" ] }.
Bytes res_bundle() {
    Bytes b = icu_header("ResB", 2, 32);
    std::vector<uint32_t> w(23, 0);
    // words 8..11: the keys "Version\0greet\0list\0" (19 bytes, 5 words)
    // words 13..15: 16-bit units "Hello\0"
    // words 16..20: a 32-bit-unit table; words 21..22: an array
    const uint32_t keys_top = 13, top16 = 16, table = 16;
    w[0] = (2u << 28) | table;
    w[1] = 7;                // index length, no pool
    w[2] = keys_top;
    w[3] = 23;
    w[4] = 23;
    w[5] = 3;
    w[6] = 0;
    w[7] = top16;
    Bytes body(23 * 4, 0);
    for (size_t i = 0; i < w.size(); ++i) set32(body, i * 4, w[i]);
    const char keys[] = "Version\0greet\0list";
    std::memcpy(body.data() + 32, keys, sizeof keys);
    const char16_t hello[] = u"Hello";
    for (int i = 0; i < 6; ++i) {
        body[keys_top * 4 + i * 2] = uint8_t(hello[i]);
        body[keys_top * 4 + i * 2 + 1] = uint8_t(hello[i] >> 8);
    }
    // The table: count 3, key offsets 32 ("Version"), 40 ("greet"), 46 ("list"), pad, items.
    const size_t t = table * 4;
    body[t] = 3;
    body[t + 2] = 32;
    body[t + 4] = 40;
    body[t + 6] = 46;
    set32(body, t + 8, (7u << 28) | 41u);           // INT 41
    set32(body, t + 12, (6u << 28) | 0u);           // STRING_V2 at unit 0
    set32(body, t + 16, (8u << 28) | 21u);          // ARRAY at word 21
    set32(body, 21 * 4, 1);                         // one item
    set32(body, 22 * 4, (6u << 28) | 0u);
    b.insert(b.end(), body.begin(), body.end());
    return b;
}

Bytes icu_common(const std::vector<std::pair<std::string, Bytes>>& items) {
    const std::string copyright = " Copyright test ";
    const uint16_t hs = uint16_t((24 + copyright.size() + 1 + 15) & ~15u);
    Bytes b = icu_header("CmnD", 1, hs, copyright);
    const size_t toc = b.size();
    const size_t names_at = 4 + items.size() * 8;
    std::string names;
    std::vector<size_t> name_off;
    for (const auto& it : items) {
        name_off.push_back(names_at + names.size());
        names += "pkg/" + it.first;
        names.push_back('\0');
    }
    size_t data_at = (names_at + names.size() + 15) & ~size_t(15);
    put32(b, uint32_t(items.size()));
    std::vector<size_t> data_off;
    for (size_t i = 0; i < items.size(); ++i) {
        put32(b, uint32_t(name_off[i]));
        put32(b, uint32_t(data_at));
        data_off.push_back(data_at);
        data_at = (data_at + items[i].second.size() + 15) & ~size_t(15);
    }
    put(b, names);
    for (size_t i = 0; i < items.size(); ++i) {
        b.resize(toc + data_off[i], 0);
        b.insert(b.end(), items[i].second.begin(), items[i].second.end());
    }
    return b;
}

} // namespace

CM_TEST(web_icu, the_common_file_lists_its_items_by_tree) {
    const Bytes brk = icu_header("Brk ", 6, 32);
    const Bytes icu = icu_common({{"a.res", res_bundle()}, {"brkitr/x.brk", brk}});
    CHECK(web::is_icu_common(icu.data(), icu.size()));
    const web::IcuData d = web::read_icu_common(icu.data(), icu.size());
    CHECK(d.ok);
    CHECK_EQ(d.package, std::string("pkg"));
    CHECK_EQ(d.header.copyright, std::string("Copyright test"));
    CHECK_EQ(web::icu_version_label(d.header.format_version), std::string("1.0.0.0"));
    CHECK_EQ(d.entries.size(), size_t(2));
    if (d.entries.size() != 2) return;
    CHECK_EQ(d.entries[0].name, std::string("a.res"));
    CHECK_EQ(d.entries[0].tree, std::string());
    CHECK_EQ(d.entries[1].tree, std::string("brkitr"));
    CHECK(d.entries[0].size >= res_bundle().size());
    const web::IcuHeader h = web::read_icu_header(icu.data() + d.entries[1].offset, d.entries[1].size);
    CHECK(h.ok);
    CHECK_EQ(h.data_format, std::string("Brk "));
    CHECK_EQ(web::icu_item_kind("brkitr/x.brk"), std::string("break iterator rules"));
}

CM_TEST(web_icu, a_resource_bundle_reads_as_text) {
    const Bytes icu = icu_common({{"a.res", res_bundle()}});
    const web::IcuData d = web::read_icu_common(icu.data(), icu.size());
    CHECK(d.ok);
    const web::IcuText t = web::icu_bundle_text(d, icu.data(), icu.size(), 0);
    CHECK(t.ok);
    CHECK(t.text.find("Version: 41") != std::string::npos);
    CHECK(t.text.find("greet: \"Hello\"") != std::string::npos);
    CHECK(t.text.find("list [") != std::string::npos);
    CHECK(t.text.find("[0]: \"Hello\"") != std::string::npos);
    CHECK_FALSE(t.truncated);
}

CM_TEST(web_icu, damaged_bundles_and_tables_do_not_overrun) {
    // A root resource pointing far past the bundle.
    Bytes bad = res_bundle();
    set32(bad, 32, (2u << 28) | 0x0FFFFFFu);
    Bytes icu = icu_common({{"a.res", bad}});
    web::IcuData d = web::read_icu_common(icu.data(), icu.size());
    CHECK(d.ok);
    web::IcuText t = web::icu_bundle_text(d, icu.data(), icu.size(), 0);
    CHECK(t.ok);
    CHECK(t.text.find("<bad table>") != std::string::npos);
    // A table whose array names itself: the depth bound stops it.
    Bytes loop = res_bundle();
    set32(loop, 32 + 22 * 4, (8u << 28) | 21u);
    icu = icu_common({{"a.res", loop}});
    d = web::read_icu_common(icu.data(), icu.size());
    t = web::icu_bundle_text(d, icu.data(), icu.size(), 0);
    CHECK(t.ok);
    CHECK(t.truncated);
    // A bundle that needs a pool bundle the file lacks.
    Bytes pooled = res_bundle();
    set32(pooled, 32 + 6 * 4, 4);   // attributes: uses a pool bundle
    icu = icu_common({{"a.res", pooled}});
    d = web::read_icu_common(icu.data(), icu.size());
    t = web::icu_bundle_text(d, icu.data(), icu.size(), 0);
    CHECK_FALSE(t.ok);
    CHECK(t.error.find("pool.res") != std::string::npos);
    // A table of contents bigger than the file.
    Bytes toc = icu_common({{"a.res", res_bundle()}});
    const uint16_t hs = uint16_t(toc[0] | toc[1] << 8);
    set32(toc, hs, 0x00FFFFFFu);
    CHECK_FALSE(web::read_icu_common(toc.data(), toc.size()).ok);
    // Not ICU at all.
    const Bytes junk = bytes("not icu data at all, really not");
    CHECK_FALSE(web::read_icu_common(junk.data(), junk.size()).ok);
}

namespace {

/// A format 2 bundle that uses the pool: a 16-bit-key table { <k0>: 1, <k1>: 2 },
/// with @p local_key as its own keys area ("" for none).
Bytes pooled_bundle(const char* local_key, uint16_t k0, uint16_t k1) {
    Bytes b = icu_header("ResB", 2, 32);
    const uint32_t keys_words = local_key[0] ? 1 : 0;
    const uint32_t keys_top = 8 + keys_words, table = keys_top, top = table + 4;
    Bytes body(top * 4, 0);
    set32(body, 0, (2u << 28) | table);
    set32(body, 4, 7);
    set32(body, 8, keys_top);
    set32(body, 12, top);
    set32(body, 16, top);
    set32(body, 20, 2);
    set32(body, 24, 4);          // attributes: uses the pool bundle
    set32(body, 28, keys_top);   // no 16-bit units
    if (keys_words) std::memcpy(body.data() + 32, local_key, std::strlen(local_key));
    const size_t t = table * 4;
    body[t] = 2;
    body[t + 2] = uint8_t(k0);
    body[t + 3] = uint8_t(k0 >> 8);
    body[t + 4] = uint8_t(k1);
    body[t + 5] = uint8_t(k1 >> 8);
    set32(body, t + 8, (7u << 28) | 1u);
    set32(body, t + 12, (7u << 28) | 2u);
    b.insert(b.end(), body.begin(), body.end());
    return b;
}

} // namespace

CM_TEST(web_icu, pooled_16_bit_keys_skip_the_local_key_limit) {
    // The pool's keys: "Version" at 0, "greet" at 8 (from its keys area).
    Bytes pool = res_bundle();
    set32(pool, 32 + 6 * 4, 2);   // attributes: is the pool bundle
    // With local keys ("ab" in one word, so the local key limit is 36), a key below
    // the limit is the bundle's own and one at or above it is limit + pool offset.
    Bytes mixed = pooled_bundle("ab", 32, 36 + 8);
    Bytes icu = icu_common({{"a.res", mixed}, {"pool.res", pool}});
    web::IcuData d = web::read_icu_common(icu.data(), icu.size());
    CHECK(d.ok);
    web::IcuText t = web::icu_bundle_text(d, icu.data(), icu.size(), 0);
    CHECK(t.ok);
    CHECK(t.has_local_keys);
    CHECK_EQ(t.odd_keys, size_t(0));
    CHECK(t.text.find("ab: 1") != std::string::npos);
    CHECK(t.text.find("greet: 2") != std::string::npos);
    // Without local keys the limit is zero: offsets are the pool's own.
    Bytes plain = pooled_bundle("", 0, 8);
    icu = icu_common({{"a.res", plain}, {"pool.res", pool}});
    d = web::read_icu_common(icu.data(), icu.size());
    t = web::icu_bundle_text(d, icu.data(), icu.size(), 0);
    CHECK(t.ok);
    CHECK_FALSE(t.has_local_keys);
    CHECK_EQ(t.odd_keys, size_t(0));
    CHECK(t.text.find("Version: 1") != std::string::npos);
    CHECK(t.text.find("greet: 2") != std::string::npos);
}

CM_TEST(web_icu, the_bundle_text_stops_at_its_byte_budget) {
    const Bytes icu = icu_common({{"a.res", res_bundle()}});
    const web::IcuData d = web::read_icu_common(icu.data(), icu.size());
    const web::IcuText t = web::icu_bundle_text(d, icu.data(), icu.size(), 0, 24);
    CHECK(t.ok);
    CHECK(t.truncated);
    CHECK(t.text.size() <= 24);
}

CM_TEST(web_pak, a_utf16_pack_sniffs_its_texts_as_utf16) {
    auto utf16 = [](const std::string& s) {
        Bytes b;
        for (char c : s) {
            b.push_back(uint8_t(c));
            b.push_back(0);
        }
        return b;
    };
    const Bytes json = utf16("{\"a\": 1}");
    CHECK(web::sniff_resource(json.data(), json.size(), nullptr, 2) == web::PakKind::Json);
    CHECK(web::sniff_resource(json.data(), json.size(), nullptr, 1) == web::PakKind::Binary);
    const Bytes hello = utf16("Hello");
    CHECK(web::sniff_resource(hello.data(), hello.size(), nullptr, 2) == web::PakKind::Plain);
    const Bytes xml = utf16("<svg/>");
    CHECK(web::sniff_resource(xml.data(), xml.size(), nullptr, 2) == web::PakKind::Xml);
    // Preserve supplementary characters when converting for the classifier.
    Bytes doc = utf16("# Heading\n");
    put16(doc, 0xD83D);
    put16(doc, 0xDE00);
    CHECK(web::sniff_resource(doc.data(), doc.size(), nullptr, 2) == web::PakKind::Documentation);
    // An unpaired surrogate is not text.
    Bytes bad = utf16("ab");
    bad.push_back(0x00);
    bad.push_back(0xD8);
    CHECK(web::sniff_resource(bad.data(), bad.size(), nullptr, 2) == web::PakKind::Binary);

    Bytes pak = pak5({{1, json}});
    pak[4] = 2;   // UTF-16
    web::PakFile p = web::read_pak(pak.data(), pak.size());
    CHECK(p.ok);
    web::classify_pak(p, pak.data(), pak.size());
    if (!p.entries.empty()) CHECK(p.entries[0].kind == web::PakKind::Json);
}

CM_TEST(web_pak, failed_unpacks_spend_the_budget_and_cancel_stops_between_resources) {
    const Bytes text = bytes("hello there, a short text resource");
    Bytes damaged = gzip_stored(text);
    damaged[damaged.size() - 8] ^= 1;   // the CRC no longer matches
    const Bytes good = gzip_stored(text);
    const Bytes pak = pak5({{1, damaged}, {2, good}});
    web::PakFile p = web::read_pak(pak.data(), pak.size());
    CHECK(p.ok);
    // Room for one attempt only: the failed first one still pays for itself.
    const size_t one = damaged.size() + text.size();
    web::classify_pak(p, pak.data(), pak.size(), web::kMaxUnpacked, one);
    if (p.entries.size() == 2) {
        CHECK(p.entries[0].kind == web::PakKind::Binary);
        CHECK(p.entries[0].note.find("CRC") != std::string::npos);
        CHECK(p.entries[1].note.find("too large to unpack here") != std::string::npos);
    }
    // A cancelled classification stops before the next resource.
    p = web::read_pak(pak.data(), pak.size());
    int asked = 0;
    web::classify_pak(p, pak.data(), pak.size(), web::kMaxUnpacked, size_t(1) << 20,
                      [&] { return ++asked > 1; });
    if (p.entries.size() == 2) {
        CHECK(p.entries[0].classified);
        CHECK_FALSE(p.entries[1].classified);
    }
}

CM_TEST(web_swf, the_string_pool_and_the_body_stay_bounded) {
    // A DoABC block with 25,000 one-byte strings: 20,000 are kept.
    Bytes abc;
    put32(abc, 0);   // minor, major
    abc.push_back(0);
    abc.push_back(0);
    abc.push_back(0);
    const uint32_t count = 25001;
    abc.push_back(uint8_t(0x80 | (count & 0x7F)));
    abc.push_back(uint8_t(0x80 | ((count >> 7) & 0x7F)));
    abc.push_back(uint8_t(count >> 14));
    for (uint32_t i = 1; i < count; ++i) {
        abc.push_back(1);
        abc.push_back('a');
    }
    abc.push_back(0);   // no namespaces
    Bytes body = swf_body(false);
    body.resize(body.size() - 2);   // drop the End tag
    tag(body, 72, abc);
    tag(body, 0, {});
    Bytes movie = swf('F', body);
    web::SwfMovie m = web::read_swf(movie.data(), movie.size());
    CHECK(m.ok);
    CHECK_EQ(m.abc_strings.size(), size_t(20000));   // across blocks, swf_body's two included
    CHECK_FALSE(m.abc_complete);

    // A pool count the block cannot hold is refused before anything is reserved.
    Bytes huge = abc;
    huge[7] = 0xFF;
    huge[8] = 0xFF;
    huge[9] = 0x7F;
    body = swf_body(false);
    body.resize(body.size() - 2);
    tag(body, 72, huge);
    tag(body, 0, {});
    movie = swf('F', body);
    m = web::read_swf(movie.data(), movie.size());
    CHECK(m.ok);
    CHECK_FALSE(m.abc_complete);
    CHECK_EQ(m.abc_strings.size(), size_t(2));

    // An uncompressed movie is read only up to its declared length.
    movie = swf('F', swf_body(false));
    const uint32_t declared = uint32_t(movie.size()) - 4;   // the End tag and ShowFrame fall outside
    set32(movie, 4, declared);
    m = web::read_swf(movie.data(), movie.size());
    CHECK(m.ok);
    CHECK_FALSE(m.tags_complete);
}

CM_TEST(web_inflate, even_empty_streams_need_a_final_block_and_checksum) {
    Bytes gz = gzip_stored({});
    CHECK(web::unpack(gz.data(), gz.size()).ok);
    gz[gz.size() - 8] ^= 1;
    CHECK_FALSE(web::unpack(gz.data(), gz.size()).ok);
    gz = gzip_stored({});
    gz[10] &= ~1;  // No final block.
    CHECK_FALSE(web::unpack(gz.data(), gz.size()).ok);
    gz = gzip_stored({});
    gz.insert(gz.end() - 8, 0);
    CHECK_FALSE(web::unpack(gz.data(), gz.size()).ok);

    Bytes out;
    std::string why;
    Bytes z = zlib_stored({});
    CHECK(web::zlib_inflate(z.data(), z.size(), 0, 0, out, why));
    z.back() ^= 1;
    CHECK_FALSE(web::zlib_inflate(z.data(), z.size(), 0, 0, out, why));
    z = zlib_stored(bytes("a"));
    z.back() ^= 1;
    CHECK_FALSE(web::zlib_inflate(z.data(), z.size(), 1, 1, out, why));
    CHECK(out.empty());
}
