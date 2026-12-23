/// @file
/// @brief Tests for the index's type sniffer (castlemist/db/sniff.h): each newer
///        signature on a minimal synthetic payload, and the near misses its
///        structure checks exist to turn away.

#include "test_framework.h"

#include "castlemist/db/sniff.h"
#include "castlemist/native/gw2_audio.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

using castlemist::db::sniff_payload;

namespace {

std::vector<uint8_t> bytes(const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); }

std::string type_of(const std::vector<uint8_t>& d) { return sniff_payload(d).type; }
std::string type_of(const std::string& s) { return type_of(bytes(s)); }

void put16le(std::vector<uint8_t>& b, size_t at, uint32_t v) { b[at] = uint8_t(v); b[at + 1] = uint8_t(v >> 8); }
void put32le(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * i));
}
void put16be(std::vector<uint8_t>& b, size_t at, uint32_t v) { b[at] = uint8_t(v >> 8); b[at + 1] = uint8_t(v); }
void put32be(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (24 - 8 * i));
}

/// @brief @p frames MPEG audio frames whose header's bytes 1 and 2 are @p b1 and @p b2,
///        each as long as that header says. The default is MPEG-1 Layer III,
///        128 kbit/s, 44.1 kHz: 417 bytes a frame.
std::vector<uint8_t> mpeg(int frames, uint8_t b1 = 0xFB, uint8_t b2 = 0x90) {
    std::vector<uint8_t> d;
    for (int f = 0; f < frames; ++f) {
        const uint8_t h[4] = {0xFF, b1, b2, 0x64};
        std::vector<uint8_t> frame(castlemist::audio::detail::mp3FrameLen(h, 4, 0), 0x55);
        std::copy(h, h + 4, frame.begin());
        d.insert(d.end(), frame.begin(), frame.end());
    }
    return d;
}

/// @brief An ID3v2.3 tag of @p body bytes (a syncsafe size), then @p after.
std::vector<uint8_t> id3(size_t body, const std::vector<uint8_t>& after) {
    std::vector<uint8_t> d = {'I', 'D', '3', 3, 0, 0,
                              uint8_t((body >> 21) & 0x7F), uint8_t((body >> 14) & 0x7F),
                              uint8_t((body >> 7) & 0x7F), uint8_t(body & 0x7F)};
    d.resize(10 + body, 0);
    d.insert(d.end(), after.begin(), after.end());
    return d;
}

/// @brief A Bink header (the 44 bytes the player's probe reads) and @p frame_bytes of
///        data: one 320x240 frame at 30 fps.
std::vector<uint8_t> bink(const char* magic, size_t frame_bytes = 64) {
    std::vector<uint8_t> d(44 + frame_bytes, 0);
    std::copy(magic, magic + 4, d.begin());
    put32le(d, 4, uint32_t(d.size() - 8));
    put32le(d, 8, 1);                                      // frames
    put32le(d, 12, uint32_t(frame_bytes));                 // largest frame
    put32le(d, 20, 320);
    put32le(d, 24, 240);
    put32le(d, 28, 30);                                    // fps
    put32le(d, 32, 1);
    return d;
}

/// @brief One Ogg page: the 27-byte header, a segment table of @p segments 255-byte
///        segments and their bytes.
std::vector<uint8_t> ogg_page(int segments) {
    std::vector<uint8_t> d(27, 0);
    std::copy_n("OggS", 4, d.begin());
    d[5] = 2;                                              // beginning of stream
    d[26] = uint8_t(segments);
    d.insert(d.end(), size_t(segments), 255);
    d.insert(d.end(), size_t(segments) * 255, 0x11);
    return d;
}

/// @brief @p text as UTF-16LE after a byte-order mark, padded with spaces to @p size bytes.
std::vector<uint8_t> utf16le(const std::string& text, size_t size) {
    std::vector<uint8_t> d = {0xFF, 0xFE};
    for (size_t i = 0; d.size() < size; ++i) {
        d.push_back(i < text.size() ? uint8_t(text[i]) : ' ');
        d.push_back(0);
    }
    d.resize(size);
    return d;
}

/// @brief A minimal PE image: MZ, e_lfanew 0x40, "PE\0\0", COFF Characteristics.
std::vector<uint8_t> pe(uint16_t characteristics) {
    std::vector<uint8_t> d(0x40 + 24, 0);
    d[0] = 'M'; d[1] = 'Z';
    put32le(d, 0x3C, 0x40);
    d[0x40] = 'P'; d[0x41] = 'E';
    put16le(d, 0x40 + 22, characteristics);
    return d;
}

/// @brief A Chromium pak v5 with @p n resources of 4 bytes each.
std::vector<uint8_t> pak(int n) {
    const size_t tables = 12 + (n + 1) * 6;
    std::vector<uint8_t> d(tables + 4 * n, 'x');
    put32le(d, 0, 5);
    put32le(d, 4, 1);
    put16le(d, 8, n);
    put16le(d, 10, 0);
    for (int i = 0; i <= n; ++i) {
        put16le(d, 12 + i * 6, i == n ? 0 : 100 + i);
        put32le(d, 12 + i * 6 + 2, uint32_t(tables + 4 * i));
    }
    return d;
}

/// @brief An sfnt with one table ("head") of 16 bytes after the directory.
std::vector<uint8_t> sfnt() {
    std::vector<uint8_t> d(12 + 16 + 16, 0);
    d[1] = 1;  // version 0x00010000
    put16be(d, 4, 1);
    d[12] = 'h'; d[13] = 'e'; d[14] = 'a'; d[15] = 'd';
    put32be(d, 12 + 8, 28);
    put32be(d, 12 + 12, 16);
    return d;
}

} // namespace

// The original checks keep their answers (an older index's rows of these types are
// reused when it is rebuilt: archive_identity.h, kSniffOnlyParserVersion).
CM_TEST(sniff_payload, the_original_types_are_unchanged) {
    CHECK_EQ(type_of(""), std::string("empty"));
    CHECK_EQ(type_of("abc"), std::string("empty"));
    const auto pf = sniff_payload(bytes(std::string("PF\x05\x00\x00\x00\x0c\x00MODL", 12)));
    CHECK_EQ(pf.type, std::string("packfile"));
    CHECK_EQ(pf.container, std::string("MODL"));
    CHECK_EQ(type_of("ATEXDXT5"), std::string("texture"));
    CHECK_EQ(type_of("CTEUDXT5"), std::string("texture"));
    CHECK_EQ(type_of("DDS |"), std::string("dds"));
    CHECK_EQ(type_of("strs...."), std::string("strs"));
    CHECK_EQ(type_of(std::string("RIFF\0\0\0\0WAVE", 12)), std::string("riff"));
    CHECK_EQ(type_of("\x89PNG...."), std::string("png"));
    CHECK_EQ(type_of("\xFF\xD8\xFF\xE0"), std::string("jpeg"));
    CHECK_EQ(type_of(std::string("MZ\x90\x00", 4)), std::string("exe"));   // no PE header: as before
    CHECK_EQ(type_of(std::string("\x01\x02\x03\x04\x00", 5)), std::string("binary"));
}

CM_TEST(sniff_payload, vertical_tab_is_utf8_whitespace) {
    CHECK_EQ(type_of("var x = \"a\vb\";"), std::string("text"));
    CHECK_EQ(type_of("var x = \"a\x1b" "b\";"), std::string("binary"));
    CHECK_EQ(type_of("\r\n"), std::string("empty"));
}

CM_TEST(sniff_payload, webp_inside_riff) {
    CHECK_EQ(type_of(std::string("RIFF\x10\0\0\0WEBPVP8 ", 16)), std::string("webp"));
}

CM_TEST(sniff_payload, dll_versus_exe) {
    CHECK_EQ(type_of(pe(0x2102)), std::string("dll"));   // IMAGE_FILE_DLL set
    CHECK_EQ(type_of(pe(0x0102)), std::string("exe"));
    auto far = pe(0x2102);
    put32le(far, 0x3C, 0x4000);                           // e_lfanew past the end
    CHECK_EQ(type_of(far), std::string("exe"));
}

// The raw asnd's codec byte (+8) is kept as its container.
CM_TEST(sniff_payload, raw_asnd_codec) {
    std::string a("asnd\x24\0\0\0\x01\0\0\0", 12);
    auto s = sniff_payload(bytes(a));
    CHECK_EQ(s.type, std::string("asnd"));
    CHECK_EQ(s.container, std::string("mp3"));
    a[8] = 2;
    CHECK_EQ(sniff_payload(bytes(a)).container, std::string("ogg"));
    a[8] = 7;
    CHECK_EQ(sniff_payload(bytes(a)).container, std::string(""));
}

CM_TEST(sniff_payload, id3_can_tag_an_asnd_with_a_whole_mp3) {
    // PF ASND v2, 64-bit pointers: root at 28, audioData at root + 52.
    auto pf = bytes(std::string("PF\x05\0\0\0\x0c\0ASNDASND", 16));
    pf.resize(104);
    put16le(pf, 20, 2);
    put16le(pf, 22, 16);
    const auto frames = mpeg(4);
    put32le(pf, 80, uint32_t(frames.size()));
    put32le(pf, 84, 20);
    pf.insert(pf.end(), frames.begin(), frames.end());
    put32le(pf, 16, uint32_t(pf.size() - 20));
    const auto tagged = id3(4086, pf);
    CHECK_EQ(type_of(tagged), std::string("mp3"));
    const auto clips = castlemist::audio::extract(tagged.data(), tagged.size());
    CHECK_EQ(clips.size(), size_t(1));
    if (!clips.empty()) {
        CHECK_EQ(clips.front().offset, size_t(4096 + 104));
        CHECK(clips.front().data == frames);
    }
    CHECK_EQ(type_of(id3(12, id3(12, pf))), std::string("binary"));
    pf.pop_back();
    CHECK_EQ(type_of(id3(12, pf)), std::string("binary"));
    put32le(pf, 16, uint32_t(pf.size() - 20));
    put32le(pf, 80, uint32_t(frames.size() - 1));
    CHECK_EQ(type_of(id3(12, pf)), std::string("binary"));
}

// The tagged sound is untrusted bytes: cut anywhere, or with a count or pointer that
// reaches past the end, it is never audio and nothing reads outside the payload (the
// copies are exactly as long as the cut, so a sanitizer run sees an overread).
CM_TEST(sniff_payload, a_cut_or_lying_tagged_asnd_is_never_audio) {
    auto pf = bytes(std::string("PF\x05\0\0\0\x0c\0ASNDASND", 16));
    pf.resize(104);
    put16le(pf, 20, 2);
    put16le(pf, 22, 16);
    const auto frames = mpeg(4);
    put32le(pf, 80, uint32_t(frames.size()));
    put32le(pf, 84, 20);
    pf.insert(pf.end(), frames.begin(), frames.end());
    put32le(pf, 16, uint32_t(pf.size() - 20));
    const auto whole = id3(30, pf);
    CHECK_EQ(type_of(whole), std::string("mp3"));
    for (size_t n = 0; n < whole.size(); ++n) {
        const std::vector<uint8_t> cut(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(n));
        CHECK(type_of(cut) != std::string("mp3"));
        for (const auto& c : castlemist::audio::extract(cut.data(), cut.size()))
            CHECK(c.offset <= cut.size() && c.data.size() <= cut.size() - c.offset);
    }
    // The count, the pointer and the chunk size, each far too large.
    for (const size_t at : {size_t(80), size_t(84), size_t(16)}) {
        auto lie = pf;
        put32le(lie, at, 0x7FFFFFF0u);
        const auto t = id3(30, lie);
        CHECK_EQ(type_of(t), std::string("binary"));
        for (const auto& c : castlemist::audio::extract(t.data(), t.size()))
            CHECK(c.offset <= t.size() && c.data.size() <= t.size() - c.offset);
    }
    // A tag whose size runs past the payload, and one that ends exactly at its end.
    auto longTag = whole;
    longTag[6] = 0x7F;
    CHECK_EQ(type_of(longTag), std::string("binary"));
    CHECK(castlemist::audio::detail::id3Size(longTag.data(), longTag.size()) == 0);
    const auto bare = id3(30, {});
    CHECK_EQ(castlemist::audio::detail::id3Size(bare.data(), bare.size()), bare.size());
    CHECK_EQ(type_of(bare), std::string("binary"));
    CHECK(castlemist::audio::extract(bare.data(), bare.size()).empty());
}

CM_TEST(sniff_payload, bink_ogg_and_mp3) {
    CHECK_EQ(type_of(bink("KB2j")), std::string("bink"));
    CHECK_EQ(type_of(bink("BIKi")), std::string("bink"));
    CHECK_EQ(type_of(bink("KB2\x01")), std::string("binary"));
    CHECK_EQ(type_of(ogg_page(2)), std::string("ogg"));
    auto v1 = ogg_page(2);
    v1[4] = 1;                                             // version must be 0
    CHECK_EQ(type_of(v1), std::string("binary"));
    CHECK_EQ(type_of(id3(100, mpeg(3))), std::string("mp3"));
    CHECK_EQ(type_of(mpeg(3)), std::string("mp3"));
    CHECK_EQ(type_of(mpeg(2)), std::string("mp3"));       // two frames that end the payload
    CHECK_EQ(type_of(mpeg(3, 0xF3, 0x84)), std::string("mp3"));  // MPEG-2 Layer III, 24 kHz
}

// The Bink and Ogg checks need the whole header their readers use, so a short string
// that starts with the signature falls through to text or binary.
CM_TEST(sniff_payload, truncated_bink_and_ogg_headers_are_not_media) {
    CHECK_EQ(type_of("BIKing routes"), std::string("text"));
    CHECK_EQ(type_of("KB2a...."), std::string("text"));
    auto b = bink("BIKi");
    b.resize(43);                                          // one byte short of the header
    CHECK_EQ(type_of(b), std::string("binary"));
    b = bink("BIKi");
    put32le(b, 20, 0);                                     // no width
    CHECK_EQ(type_of(b), std::string("binary"));
    b = bink("BIKi");
    put32le(b, 4, uint32_t(b.size()));                     // claims 8 bytes more than there are
    CHECK_EQ(type_of(b), std::string("binary"));

    CHECK_EQ(type_of(std::string("OggS\0\x02", 6)), std::string("binary"));
    auto o = ogg_page(2);
    o.resize(27 + 1);                                      // the segment table cut short
    CHECK_EQ(type_of(o), std::string("binary"));
    o = ogg_page(2);
    o.pop_back();                                          // the page body cut short
    CHECK_EQ(type_of(o), std::string("binary"));
}

// One valid-looking MPEG header is weak evidence: it must chain into more frames.
CM_TEST(sniff_payload, a_lone_mpeg_header_is_not_audio) {
    auto d = mpeg(1);
    d.resize(600, 0x00);                                  // what follows the first frame is no frame
    CHECK_EQ(type_of(d), std::string("binary"));
    CHECK_EQ(type_of(mpeg(1)), std::string("binary"));    // one frame, even one that ends the payload
    // A UTF-16LE byte-order mark followed by text: FF FE 68 00 is a valid MPEG-1
    // Layer I header (a 288-byte frame), which runs past this payload...
    CHECK_EQ(type_of(std::string("\xFF\xFEh\0t\0m\0l\0", 10)), std::string("binary"));
    // ...and is exactly a 288-byte UTF-16 file starting with "h" (review R45 M2).
    CHECK_EQ(type_of(utf16le("hello, world", 288)), std::string("binary"));
}

// What the review found filed as MP3 (R45 M2): an ID3 tag that runs past the payload,
// one with no audio after it, and frames that are not Layer III or do not agree.
CM_TEST(sniff_payload, mp3_needs_layer_iii_audio_after_a_complete_tag) {
    CHECK_EQ(type_of(std::string("ID3\x03\0\0\0\0\x1f\x76", 10)), std::string("binary"));  // 4,086 bytes missing
    CHECK_EQ(type_of(id3(0, {})), std::string("binary"));                                   // an empty tag
    CHECK_EQ(type_of(id3(64, {})), std::string("binary"));                                  // a tag, no audio
    CHECK_EQ(type_of(id3(64, std::vector<uint8_t>(600, 0))), std::string("binary"));        // a tag, then zeros
    CHECK_EQ(type_of(std::string("ID3\x03\0\0\x80\0\0\0", 10) + std::string(1000, 'x')),
             std::string("binary"));                                                        // size not syncsafe
    // A v2.4 tag with a footer: the 10 footer bytes come before the audio.
    auto v4 = id3(20, std::vector<uint8_t>(10, 0));
    v4[3] = 4;
    v4[5] = 0x10;
    const auto frames = mpeg(3);
    v4.insert(v4.end(), frames.begin(), frames.end());
    CHECK_EQ(type_of(v4), std::string("mp3"));
    v4[5] = 0;                                            // no footer: the audio would start 10 bytes early
    CHECK_EQ(type_of(v4), std::string("binary"));

    CHECK_EQ(type_of(mpeg(3, 0xFD, 0x90)), std::string("binary"));  // MPEG-1 Layer II
    CHECK_EQ(type_of(mpeg(3, 0xFF, 0x90)), std::string("binary"));  // MPEG-1 Layer I
    CHECK_EQ(type_of(id3(64, mpeg(3, 0xFD, 0x90))), std::string("binary"));
    auto mixed = mpeg(1);
    const auto mpeg2 = mpeg(2, 0xF3, 0x84);               // MPEG-2 after MPEG-1
    mixed.insert(mixed.end(), mpeg2.begin(), mpeg2.end());
    CHECK_EQ(type_of(mixed), std::string("binary"));
    auto rates = mpeg(1);
    const auto at48 = mpeg(2, 0xFB, 0x94);                // 48 kHz after 44.1 kHz
    rates.insert(rates.end(), at48.begin(), at48.end());
    CHECK_EQ(type_of(rates), std::string("binary"));
}

CM_TEST(sniff_payload, fonts) {
    std::vector<uint8_t> woff(44, 0);
    woff[0] = 'w'; woff[1] = 'O'; woff[2] = 'F'; woff[3] = 'F';
    put32be(woff, 8, 44);
    CHECK_EQ(type_of(woff), std::string("woff"));
    put32be(woff, 8, 45);                                 // length is not the payload's
    CHECK_EQ(type_of(woff), std::string("binary"));

    CHECK_EQ(type_of(sfnt()), std::string("ttf"));
    auto bad = sfnt();
    put32be(bad, 12 + 12, 17);                            // the table runs past the end
    CHECK_EQ(type_of(bad), std::string("binary"));

    std::vector<uint8_t> eot(64, 0);
    put32le(eot, 0, 64);
    put32le(eot, 4, 10);
    put32le(eot, 8, 0x00020002);
    put16le(eot, 34, 0x504C);
    CHECK_EQ(type_of(eot), std::string("eot"));
    put16le(eot, 34, 0);
    CHECK_EQ(type_of(eot), std::string("binary"));
}

CM_TEST(sniff_payload, flash) {
    std::vector<uint8_t> fws(20, 0);
    fws[0] = 'F'; fws[1] = 'W'; fws[2] = 'S'; fws[3] = 10;
    put32le(fws, 4, 20);
    CHECK_EQ(type_of(fws), std::string("swf"));
    std::vector<uint8_t> cws(20, 0);
    cws[0] = 'C'; cws[1] = 'W'; cws[2] = 'S'; cws[3] = 14;
    put32le(cws, 4, 3394);
    cws[8] = 0x78; cws[9] = 0xDA;                         // a zlib header
    CHECK_EQ(type_of(cws), std::string("swf"));
    cws[9] = 0xDB;
    CHECK_EQ(type_of(cws), std::string("binary"));
}

CM_TEST(sniff_payload, chromium_pak_v5) {
    CHECK_EQ(type_of(pak(3)), std::string("pak"));
    auto shuffled = pak(3);
    put16le(shuffled, 12 + 6, 50);                         // ids out of order
    CHECK_EQ(type_of(shuffled), std::string("binary"));
    auto short_end = pak(3);
    short_end.push_back('x');                              // the last offset is not the end
    CHECK_EQ(type_of(short_end), std::string("binary"));
}

CM_TEST(sniff_payload, icu_and_v8) {
    std::vector<uint8_t> icu(32, 0);
    put16le(icu, 0, 0x20);
    icu[2] = 0xDA; icu[3] = 0x27;
    icu[12] = 'C'; icu[13] = 'm'; icu[14] = 'n'; icu[15] = 'D';
    CHECK_EQ(type_of(icu), std::string("icu"));
    icu[15] = 'X';
    CHECK_EQ(type_of(icu), std::string("binary"));

    std::vector<uint8_t> v8(12 + 64 + 8, 0);
    put32le(v8, 0, 1);
    put32le(v8, 4, 1);
    const std::string ver = "10.3.174.18";
    std::copy(ver.begin(), ver.end(), v8.begin() + 12);
    CHECK_EQ(type_of(v8), std::string("v8"));
    v8[12 + 63] = 'x';                                     // padding must be NUL
    CHECK_EQ(type_of(v8), std::string("binary"));
}

// Text is the last check and the strictest: valid UTF-8 throughout, and no control
// character -- C0 but tab, line feed, form feed and carriage return, DEL, or C1 --
// whatever its encoding.
CM_TEST(sniff_payload, utf8_text) {
    CHECK_EQ(type_of("<!DOCTYPE html>\r\n<p>caf\xC3\xA9</p>\n"), std::string("text"));
    CHECK_EQ(type_of("\xEF\xBB\xBFvar x = 1;\t// \xE2\x9C\x93"), std::string("text"));
    CHECK_EQ(type_of("no-break\xC2\xA0space"), std::string("text"));                 // U+00A0
    CHECK_EQ(type_of(std::string("text\0more", 9)), std::string("binary"));          // NUL
    CHECK_EQ(type_of("text\x01more"), std::string("binary"));                         // control byte
    CHECK_EQ(type_of("caf\xC3"), std::string("binary"));                              // cut sequence
    CHECK_EQ(type_of("over\xC0\xAFlong"), std::string("binary"));                     // overlong '/'
    CHECK_EQ(type_of("surr\xED\xA0\x80ogate"), std::string("binary"));                // U+D800
    CHECK_EQ(type_of("latin1 caf\xE9!"), std::string("binary"));                      // not UTF-8
}

// Valid UTF-8 that encodes only controls is binary (review R45 L6): DEL and U+009F.
CM_TEST(sniff_payload, encoded_controls_are_not_text) {
    CHECK_EQ(type_of("\x7F\x7F\xC2\x9F"), std::string("binary"));
    CHECK_EQ(type_of("text\x7Fmore"), std::string("binary"));                         // DEL
    CHECK_EQ(type_of("text\xC2\x80more"), std::string("binary"));                     // U+0080
    CHECK_EQ(type_of("text\xC2\x9Fmore"), std::string("binary"));                     // U+009F
    CHECK_EQ(type_of("over\xC0\x81long"), std::string("binary"));                     // overlong U+0001
}
