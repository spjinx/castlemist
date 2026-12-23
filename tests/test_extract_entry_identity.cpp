/// @file
/// @brief Tests for identify_payload() (castlemist/extract/entry_identity.h): one
///        minimal synthetic payload per type, and the type, category and extension the
///        command-line tools print for it. No archive needed.

#include "test_framework.h"

#include "castlemist/extract/entry_identity.h"
#include "castlemist/native/gw2_audio.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace {

using castlemist::extract::EntryContext;
using castlemist::extract::EntryIdentity;
using castlemist::extract::identify_payload;

std::vector<uint8_t> bytes(const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); }

void put16le(std::vector<uint8_t>& b, size_t at, uint32_t v) { b[at] = uint8_t(v); b[at + 1] = uint8_t(v >> 8); }
void put32le(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * i));
}
void put16be(std::vector<uint8_t>& b, size_t at, uint32_t v) { b[at] = uint8_t(v >> 8); b[at + 1] = uint8_t(v); }
void put32be(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (24 - 8 * i));
}

/// @p frames MPEG-1 Layer III frames, 128 kbit/s, 44.1 kHz.
std::vector<uint8_t> mpeg(int frames) {
    std::vector<uint8_t> d;
    for (int f = 0; f < frames; ++f) {
        const uint8_t h[4] = {0xFF, 0xFB, 0x90, 0x64};
        std::vector<uint8_t> frame(castlemist::audio::detail::mp3FrameLen(h, 4, 0), 0x55);
        std::copy(h, h + 4, frame.begin());
        d.insert(d.end(), frame.begin(), frame.end());
    }
    return d;
}

/// An ID3v2.3 tag of @p body bytes, then @p after.
std::vector<uint8_t> id3(size_t body, const std::vector<uint8_t>& after) {
    std::vector<uint8_t> d = {'I', 'D', '3', 3, 0, 0,
                              uint8_t((body >> 21) & 0x7F), uint8_t((body >> 14) & 0x7F),
                              uint8_t((body >> 7) & 0x7F), uint8_t(body & 0x7F)};
    d.resize(10 + body, 0);
    d.insert(d.end(), after.begin(), after.end());
    return d;
}

/// A Bink header and one 320x240 frame.
std::vector<uint8_t> bink(const char* magic) {
    std::vector<uint8_t> d(44 + 64, 0);
    std::copy(magic, magic + 4, d.begin());
    put32le(d, 4, uint32_t(d.size() - 8));
    put32le(d, 8, 1);
    put32le(d, 12, 64);
    put32le(d, 20, 320);
    put32le(d, 24, 240);
    put32le(d, 28, 30);
    put32le(d, 32, 1);
    return d;
}

std::vector<uint8_t> ogg_page() {
    std::vector<uint8_t> d(27, 0);
    std::copy_n("OggS", 4, d.begin());
    d[5] = 2;
    d[26] = 1;
    d.push_back(255);
    d.insert(d.end(), 255, 0x11);
    return d;
}

std::vector<uint8_t> pe(uint16_t characteristics) {
    std::vector<uint8_t> d(0x40 + 24, 0);
    d[0] = 'M'; d[1] = 'Z';
    put32le(d, 0x3C, 0x40);
    d[0x40] = 'P'; d[0x41] = 'E';
    put16le(d, 0x40 + 22, characteristics);
    return d;
}

std::vector<uint8_t> sfnt(const char* version) {
    std::vector<uint8_t> d(12 + 16 + 16, 0);
    std::copy(version, version + 4, d.begin());
    put16be(d, 4, 1);
    d[12] = 'h'; d[13] = 'e'; d[14] = 'a'; d[15] = 'd';
    put32be(d, 12 + 8, 28);
    put32be(d, 12 + 12, 16);
    return d;
}

std::vector<uint8_t> woff(const char* magic) {
    std::vector<uint8_t> d(48, 0);
    std::copy(magic, magic + 4, d.begin());
    put32be(d, 8, uint32_t(d.size()));
    return d;
}

std::vector<uint8_t> pak() {
    const size_t tables = 12 + 2 * 6;
    std::vector<uint8_t> d(tables + 4, 'x');
    put32le(d, 0, 5);
    put32le(d, 4, 1);
    put16le(d, 8, 1);
    put16le(d, 10, 0);
    put16le(d, 12, 100);
    put32le(d, 14, uint32_t(tables));
    put16le(d, 18, 0);
    put32le(d, 20, uint32_t(tables + 4));
    return d;
}

/// A PNG signature and an IHDR of @p w x @p h.
std::vector<uint8_t> png(uint32_t w, uint32_t h) {
    std::vector<uint8_t> d = bytes(std::string("\x89PNG\r\n\x1a\n", 8));
    d.resize(8 + 8 + 13 + 4, 0);
    put32be(d, 8, 13);
    std::copy_n("IHDR", 4, d.begin() + 12);
    put32be(d, 16, w);
    put32be(d, 20, h);
    return d;
}

/// A packfile header for @p container and one chunk @p chunk of 8 zero bytes.
std::vector<uint8_t> packfile(const char* container, const char* chunk) {
    std::string pf("PF\x05\x00\x00\x00\x0c\x00", 8);
    pf += std::string(container, 4);
    pf += std::string(chunk, 4) + std::string("\x08\x00\x00\x00", 4) + std::string(8, '\0');
    return bytes(pf);
}

/// One case: what a payload must come out as.
void expect(const std::vector<uint8_t>& d, const char* type, const char* category, const char* extension,
            const char* file, int line) {
    const EntryIdentity id = identify_payload(d);
    if (id.input.type != type || id.category != category || id.extension != extension)
        ::castlemist::test::fail(file, line, std::string("got ") + id.input.type + " | " + id.category + " | " +
                                                 id.extension + ", expected " + type + " | " + category + " | " + extension);
}
#define EXPECT_ID(d, type, category, extension) expect(d, type, category, extension, __FILE__, __LINE__)

} // namespace

CM_TEST(entry_identity, video_and_sound) {
    EXPECT_ID(bink("KB2i"), "bink", "Bink Videos", ".bk2");
    EXPECT_ID(bink("BIKi"), "bink", "Bink Videos", ".bik");
    EXPECT_ID(mpeg(4), "mp3", "Sounds / MP3", ".mp3");
    EXPECT_ID(id3(64, mpeg(4)), "mp3", "Sounds / MP3", ".mp3");
    EXPECT_ID(ogg_page(), "ogg", "Sounds / Ogg", ".ogg");
    // A raw asnd keeps its own bytes and name; its codec is the container.
    const EntryIdentity raw = identify_payload(bytes(std::string("asnd\x24\0\0\0\x01\0\0\0", 12)));
    CHECK_EQ(raw.input.type, std::string("asnd"));
    CHECK_EQ(raw.input.container, std::string("mp3"));
    CHECK_EQ(raw.category, std::string("Sounds / asndMP3"));
    CHECK_EQ(raw.extension, std::string(".asnd"));
}

CM_TEST(entry_identity, text_by_what_it_holds) {
    EXPECT_ID(bytes("(function () {\n  var answer = 42;\n  function show(x) { return x + answer; }\n  show(1);\n})();\n"),
              "text", "Texts / Text / JavaScript", ".js");
    EXPECT_ID(bytes(".view { color: #fff; margin: 0 auto; }\n.view .title { font-size: 12px; padding: 4px; }\n"),
              "text", "Texts / Text / CSS", ".css");
    EXPECT_ID(bytes("<!doctype html>\n<html><head><title>Trading Post</title></head><body><p>Hello</p></body></html>\n"),
              "text", "Texts / Text / HTML", ".html");
    EXPECT_ID(bytes("{\"name\": \"castlemist\", \"values\": [1, 2, 3], \"nested\": {\"ok\": true}}\n"),
              "text", "Texts / Text / JSON", ".json");
    EXPECT_ID(bytes("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<layout><item id=\"1\"/></layout>\n"),
              "text", "Texts / Text / XML", ".xml");
    EXPECT_ID(bytes("<?php\necho \"hello\";\n?>\n"), "text", "Texts / Text / PHP", ".php");
    EXPECT_ID(bytes("just a few words on one line\n"), "text", "Texts / Text / Plain text", ".txt");
    // The fact is the index's own name for it.
    CHECK_EQ(identify_payload(bytes("{\"a\": [1, 2, 3]}\n")).input.fact, std::string("json"));
    CHECK(identify_payload(bytes("{\"a\": [1, 2, 3]}\n")).facts_read);
}

CM_TEST(entry_identity, images_and_textures) {
    const EntryIdentity p = identify_payload(png(64, 32));
    CHECK_EQ(p.input.type, std::string("png"));
    CHECK_EQ(p.category, std::string("Textures / PNG"));
    CHECK_EQ(p.extension, std::string(".png"));
    CHECK_EQ(p.input.width, 64u);
    CHECK_EQ(p.input.height, 32u);
    EXPECT_ID(bytes(std::string("\xFF\xD8\xFF\xE0\0\x10JFIF", 10)), "jpeg", "Textures / JPEG", ".jpg");
    EXPECT_ID(bytes(std::string("RIFF\x10\0\0\0WEBPVP8 ", 16)), "webp", "Textures / WebP", ".webp");
    EXPECT_ID(bytes(std::string("DDS |\0\0\0", 8)), "dds", "Textures / DDS", ".dds");
    EXPECT_ID(bytes("ATEXDXT5\x40\x00\x40\x00"), "texture", "Textures / Generic Textures", ".atex");
    EXPECT_ID(bytes("ATEUDXT5\x40\x00\x40\x00"), "texture", "Textures / UI Textures", ".ateu");
    EXPECT_ID(bytes("CTEXDXT5\x40\x00\x40\x00"), "texture", "Textures / CTEX", ".ctex");
    CHECK_EQ(identify_payload(bytes("ATEUDXT5\x40\x00\x40\x00")).label, std::string("Texture (ATEU)"));
}

CM_TEST(entry_identity, packfiles_by_container) {
    EXPECT_ID(packfile("AMAT", "GRMT"), "packfile", "Materials", ".amat");
    EXPECT_ID(packfile("ABNK", "BKCK"), "packfile", "Sounds / Soundbanks", ".abnk");
    EXPECT_ID(packfile("mapc", "parm"), "packfile", "Maps / Maps (mapc)", ".mapc");
    EXPECT_ID(packfile("CINP", "CSCN"), "packfile", "Cinematics", ".cinp");
    // A model with a GEOM chunk and no template: the parent category, as in an index
    // without the model facts; the report says the facts were not read.
    const EntryIdentity model = identify_payload(packfile("MODL", "GEOM"));
    CHECK_EQ(model.category, std::string("Models / Meshes"));
    CHECK_EQ(model.extension, std::string(".modl"));
    CHECK(model.input.geom);
    CHECK(model.facts_wanted && !model.facts_read);
    // Without a GEOM chunk it is one animation's data.
    EXPECT_ID(packfile("MODL", "ANIM"), "packfile", "Models / Animation / Animations", ".modl");
    // A packed sound whose struct does not read stays a packfile: never an .mp3 by guess.
    EXPECT_ID(packfile("ASND", "ASND"), "packfile", "Sounds / Packed sounds", ".asnd");
    EXPECT_ID(packfile("zzzz", "abcd"), "packfile", "Other / Unknown", ".zzzz");
}

CM_TEST(entry_identity, programs_fonts_and_web_files) {
    EXPECT_ID(pe(0x2102), "dll", "Binaries / DLL", ".dll");
    EXPECT_ID(pe(0x0102), "exe", "Binaries / EXE", ".exe");
    EXPECT_ID(sfnt(std::string("\0\1\0\0", 4).c_str()), "ttf", "Fonts / TrueType", ".ttf");
    EXPECT_ID(sfnt("OTTO"), "ttf", "Fonts / TrueType", ".otf");
    EXPECT_ID(woff("wOFF"), "woff", "Fonts / WOFF", ".woff");
    EXPECT_ID(woff("wOF2"), "woff", "Fonts / WOFF", ".woff2");
    EXPECT_ID(pak(), "pak", "Web browser / Resource packs", ".pak");
    EXPECT_ID(bytes("strs\x01\x00\x00\x00...."), "strs", "Texts / Strings", ".strs");
}

CM_TEST(entry_identity, binary_and_empty) {
    EXPECT_ID(bytes(std::string("\x01\x02\x03\x04\x00\x05", 6)), "binary", "Other / Binary", ".bin");
    EXPECT_ID(bytes("ab"), "empty", "Other / Empty", ".bin");
    EXPECT_ID({}, "empty", "Other / Empty", ".bin");
    CHECK(identify_payload(bytes(std::string("\x01\x02\x03\x04\x00\x05", 6))).preview_audio.empty());
}

// What only other entries know is given as context, and changes the category alone.
CM_TEST(entry_identity, context_from_other_entries) {
    EntryContext lang;
    lang.language = 0;
    const EntryIdentity en = identify_payload(bytes("strs\x01\x00\x00\x00...."), nullptr, lang);
    CHECK_EQ(en.category, std::string("Texts / Strings / English"));
    CHECK_EQ(en.extension, std::string(".strs"));
    EntryContext glyphs;
    glyphs.glyphs = true;
    const EntryIdentity page = identify_payload(bytes(std::string("\x01\x02\x03\x04\x00\x05", 6)), nullptr, glyphs);
    CHECK_EQ(page.input.type, std::string("binary"));
    CHECK_EQ(page.category, std::string("Fonts / Bitmap / Glyph pages"));
    CHECK_EQ(page.label, std::string("Bitmap font glyphs"));
}

// An ID3 tag, then a packfile with a whole MP3 (base id 122156 of the 2026-12 archive):
// an mp3 to the index, and the sound inside is named so `extract --convert` takes it out.
CM_TEST(entry_identity, a_tagged_asnd_names_the_sound_inside) {
    // PF ASND v2, 64-bit pointers: root at 28, audioData at root + 52.
    std::vector<uint8_t> pf = bytes(std::string("PF\x05\0\0\0\x0c\0ASNDASND", 16));
    pf.resize(104);
    put16le(pf, 20, 2);
    put16le(pf, 22, 16);
    const std::vector<uint8_t> frames = mpeg(4);
    put32le(pf, 80, uint32_t(frames.size()));
    put32le(pf, 84, 20);
    pf.insert(pf.end(), frames.begin(), frames.end());
    put32le(pf, 16, uint32_t(pf.size() - 20));
    const EntryIdentity id = identify_payload(id3(4086, pf));
    CHECK_EQ(id.input.type, std::string("mp3"));
    CHECK_EQ(id.category, std::string("Sounds / MP3"));
    CHECK_EQ(id.preview_audio, std::string("mp3"));
    // A plain tagged MP3 is the sound itself: nothing inside to name.
    const EntryIdentity plain = identify_payload(id3(64, frames));
    CHECK_EQ(plain.input.type, std::string("mp3"));
    CHECK(plain.preview_audio.empty());
}

// An ID3 tag, then bytes that are neither MPEG audio nor a packed sound, then the frames. The index calls it binary, and so does this;
// the sound the browser's preview finds in it is reported beside that.
CM_TEST(entry_identity, a_binary_payload_the_preview_plays) {
    std::vector<uint8_t> junk(96, 0);
    const std::vector<uint8_t> frames = mpeg(6);
    junk.insert(junk.end(), frames.begin(), frames.end());
    const EntryIdentity id = identify_payload(id3(64, junk));
    CHECK_EQ(id.input.type, std::string("binary"));
    CHECK_EQ(id.category, std::string("Other / Binary"));
    CHECK_EQ(id.extension, std::string(".bin"));
    CHECK_EQ(id.preview_audio, std::string("mp3"));
}
