/// @file
/// @brief Tests for the catalogue's byte readers (castlemist/db/catalog_facts.h): each
///        image header on a minimal synthetic payload, the string table's language
///        trailer, and one text of every kind with the near misses between them.

#include "test_framework.h"

#include "castlemist/db/catalog_facts.h"

#include <cstdint>
#include <string>
#include <vector>

using namespace castlemist::db;

/// CHECK with a message saying which case of a loop failed.
#define CHECK_MSG(expr, msg) \
    do { \
        if (!(expr)) ::castlemist::test::fail(__FILE__, __LINE__, std::string(msg)); \
    } while (0)

namespace {

std::vector<uint8_t> bytes(const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); }

void put16le(std::vector<uint8_t>& b, size_t at, uint32_t v) { b[at] = uint8_t(v); b[at + 1] = uint8_t(v >> 8); }
void put32le(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * i));
}
void put16be(std::vector<uint8_t>& b, size_t at, uint32_t v) { b[at] = uint8_t(v >> 8); b[at + 1] = uint8_t(v); }
void put32be(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (24 - 8 * i));
}

std::string size_of(const std::string& type, const std::vector<uint8_t>& d) {
    const ImageSize s = image_size(type, d);
    return std::to_string(s.width) + "x" + std::to_string(s.height);
}

std::vector<uint8_t> dds(uint32_t w, uint32_t h) {
    std::vector<uint8_t> d(128, 0);
    d[0] = 'D'; d[1] = 'D'; d[2] = 'S'; d[3] = ' ';
    put32le(d, 4, 124);
    put32le(d, 12, h);
    put32le(d, 16, w);
    return d;
}

std::vector<uint8_t> png(uint32_t w, uint32_t h) {
    std::vector<uint8_t> d = bytes("\x89PNG\r\n\x1a\n");
    d.resize(33, 0);
    put32be(d, 8, 13);
    d[12] = 'I'; d[13] = 'H'; d[14] = 'D'; d[15] = 'R';
    put32be(d, 16, w);
    put32be(d, 20, h);
    return d;
}

/// SOI, an APP0 segment of @p app0 payload bytes, then a frame header with marker @p sof
/// for three components (length 8 + 3 x 3 = 17), then the bytes of a scan header; a
/// @p sof_length other than 17 declares a shorter frame header with the same bytes.
std::vector<uint8_t> jpeg(uint32_t w, uint32_t h, uint8_t sof = 0xC0, size_t app0 = 14, uint32_t sof_length = 17) {
    std::vector<uint8_t> d = {0xFF, 0xD8, 0xFF, 0xE0, 0, 0};
    put16be(d, 4, static_cast<uint32_t>(app0 + 2));
    d.resize(d.size() + app0, 0x11);
    const size_t at = d.size();
    d.resize(at + 2 + 17, 0);
    d[at] = 0xFF;
    d[at + 1] = sof;
    put16be(d, at + 2, sof_length);
    d[at + 4] = 8;  // precision
    put16be(d, at + 5, h);
    put16be(d, at + 7, w);
    d[at + 9] = 3;  // components: id, sampling, table each
    for (uint8_t c = 0; c < 3; ++c) {
        d[at + 10 + 3 * c] = uint8_t(c + 1);
        d[at + 11 + 3 * c] = 0x11;
    }
    const std::vector<uint8_t> sos = {0xFF, 0xDA, 0, 8, 1, 1, 0, 0, 0x3F, 0};
    d.insert(d.end(), sos.begin(), sos.end());
    return d;
}

/// RIFF "WEBP" with one first chunk @p chunk of @p chunk_size payload bytes declared;
/// @p extra more zero bytes follow the declared payload. The RIFF size covers it all.
std::vector<uint8_t> webp(const char* chunk, uint32_t chunk_size, size_t extra = 0) {
    std::vector<uint8_t> d = bytes("RIFF....WEBP");
    const std::string c(chunk);
    d.insert(d.end(), c.begin(), c.end());
    d.resize(20 + chunk_size + (chunk_size & 1) + extra, 0);
    put32le(d, 4, static_cast<uint32_t>(d.size() - 8));
    put32le(d, 16, chunk_size);
    return d;
}

std::string kind_of(const std::string& text) { return text_kind(bytes(text)); }

} // namespace

CM_TEST(catalog_facts, image_sizes_come_from_each_header) {
    CHECK_EQ(size_of("dds", dds(512, 256)), std::string("512x256"));
    CHECK_EQ(size_of("png", png(1024, 768)), std::string("1024x768"));
    CHECK_EQ(size_of("jpeg", jpeg(76, 69)), std::string("76x69"));
    // A progressive frame (SOF2), behind a long segment.
    CHECK_EQ(size_of("jpeg", jpeg(640, 480, 0xC2, 300)), std::string("640x480"));

    // WebP, each of its three first chunks, each declaring the payload the format gives.
    std::vector<uint8_t> x = webp("VP8X", 10);
    x[24] = 0x1F; x[25] = 0x03;  // canvas width - 1 = 799
    x[27] = 0x57; x[28] = 0x02;  // canvas height - 1 = 599
    CHECK_EQ(size_of("webp", x), std::string("800x600"));
    std::vector<uint8_t> lossy = webp("VP8 ", 10);
    lossy[23] = 0x9D; lossy[24] = 0x01; lossy[25] = 0x2A;
    put16le(lossy, 26, 320 | 0x4000);  // the two scale bits are not part of the size
    put16le(lossy, 28, 200);
    CHECK_EQ(size_of("webp", lossy), std::string("320x200"));
    std::vector<uint8_t> lossless = webp("VP8L", 5);
    lossless[20] = 0x2F;
    put32le(lossless, 21, (64u - 1) | ((48u - 1) << 14));
    CHECK_EQ(size_of("webp", lossless), std::string("64x48"));
}

CM_TEST(catalog_facts, a_header_that_gives_no_size_gives_none) {
    std::vector<uint8_t> cut = dds(8, 8);
    cut.resize(16);  // dwHeight, but not dwWidth
    CHECK_EQ(size_of("dds", cut), std::string("0x0"));
    CHECK_EQ(size_of("dds", dds(0, 8)), std::string("0x0"));
    CHECK_EQ(size_of("png", dds(8, 8)), std::string("0x0"));  // the type decides which header is read
    std::vector<uint8_t> no_ihdr = png(8, 8);
    no_ihdr[12] = 'X';
    CHECK_EQ(size_of("png", no_ihdr), std::string("0x0"));
    // DHT (C4) is not a frame header; a scan before any frame header ends the search.
    CHECK_EQ(size_of("jpeg", jpeg(8, 8, 0xC4)), std::string("0x0"));
    CHECK_EQ(size_of("jpeg", jpeg(8, 8, 0xDA)), std::string("0x0"));
    CHECK_EQ(size_of("jpeg", std::vector<uint8_t>{0xFF, 0xD8}), std::string("0x0"));
    CHECK_EQ(size_of("webp", webp("ALPH", 10)), std::string("0x0"));
    CHECK_EQ(size_of("webp", webp("VP8 ", 10)), std::string("0x0"));  // no start code
    CHECK_EQ(size_of("texture", dds(8, 8)), std::string("0x0"));
    CHECK_EQ(size_of("png", {}), std::string("0x0"));
}

// The bytes a size would come from are there, but outside the header that declares
// them: no size.
CM_TEST(catalog_facts, a_size_outside_its_declared_header_is_not_read) {
    // A DDS header cut before its end, or whose dwSize is not 124.
    std::vector<uint8_t> d = dds(512, 256);
    d.resize(100);
    CHECK_EQ(size_of("dds", d), std::string("0x0"));
    d = dds(512, 256);
    put32le(d, 4, 16);
    CHECK_EQ(size_of("dds", d), std::string("0x0"));
    // An IHDR declaring 4 bytes, or cut before its 13.
    std::vector<uint8_t> p = png(64, 32);
    put32be(p, 8, 4);
    CHECK_EQ(size_of("png", p), std::string("0x0"));
    p = png(64, 32);
    p.resize(24);
    CHECK_EQ(size_of("png", p), std::string("0x0"));
    // A frame header declaring 4 bytes, its size bytes following anyway.
    CHECK_EQ(size_of("jpeg", jpeg(76, 69, 0xC0, 14, 4)), std::string("0x0"));
    CHECK_EQ(size_of("jpeg", jpeg(76, 69, 0xC0, 14, 8)), std::string("76x69"));  // no components: still whole
    // A segment that runs past the data.
    std::vector<uint8_t> j = jpeg(76, 69);
    j.resize(j.size() - 12);
    CHECK_EQ(size_of("jpeg", j), std::string("0x0"));
    // A WebP first chunk declaring fewer bytes than the size needs, the rest there.
    std::vector<uint8_t> x = webp("VP8X", 4, 6);
    x[24] = 0x1F;
    x[27] = 0x57;
    CHECK_EQ(size_of("webp", x), std::string("0x0"));
    std::vector<uint8_t> lossless = webp("VP8L", 2, 4);
    lossless[20] = 0x2F;
    put32le(lossless, 21, (64u - 1) | ((48u - 1) << 14));
    CHECK_EQ(size_of("webp", lossless), std::string("0x0"));
    std::vector<uint8_t> lossy = webp("VP8 ", 6, 4);
    lossy[23] = 0x9D; lossy[24] = 0x01; lossy[25] = 0x2A;
    put16le(lossy, 26, 320);
    put16le(lossy, 28, 200);
    CHECK_EQ(size_of("webp", lossy), std::string("0x0"));
}

CM_TEST(catalog_facts, language_codes_follow_the_game_language) {
    CHECK_EQ(std::string(language_code(0)), std::string("en"));
    CHECK_EQ(std::string(language_code(1)), std::string("ko"));
    CHECK_EQ(std::string(language_code(2)), std::string("fr"));
    CHECK_EQ(std::string(language_code(3)), std::string("de"));
    CHECK_EQ(std::string(language_code(4)), std::string("es"));
    CHECK_EQ(std::string(language_code(5)), std::string("zh"));
    CHECK_EQ(std::string(language_code(6)), std::string(""));
    CHECK_EQ(std::string(language_code(-1)), std::string(""));
}

CM_TEST(catalog_facts, text_kinds_one_of_each) {
    CHECK_EQ(kind_of("<!DOCTYPE html>\n<html><head><title>x</title></head><body></body></html>"), std::string("html"));
    CHECK_EQ(kind_of("\xEF\xBB\xBF  <html lang=\"en\"><body>hi</body></html>"), std::string("html"));
    CHECK_EQ(kind_of("<div class=\"panel\">\n  <span>text</span>\n</div>"), std::string("html"));
    CHECK_EQ(kind_of("<?xml version=\"1.0\"?>\n<root><item id=\"1\"/></root>"), std::string("xml"));
    CHECK_EQ(kind_of("<catalog>\n  <entry name=\"a\"/>\n</catalog>"), std::string("xml"));
    // An XHTML page declares itself XML first.
    CHECK_EQ(kind_of("<?xml version=\"1.0\"?>\n<!DOCTYPE html>\n<html><body/></html>"), std::string("html"));
    CHECK_EQ(kind_of("<?php\n$x = 1;\necho $x;\n?>"), std::string("php"));
    CHECK_EQ(kind_of("{\n  \"name\": \"value\",\n  \"list\": [1, 2, {\"a\": null}]\n}"), std::string("json"));
    CHECK_EQ(kind_of("[{\"id\": 1}, {\"id\": 2}]"), std::string("json"));
    CHECK_EQ(kind_of("body {\n  margin: 0;\n  color: #fff;\n}\n.a > b:hover { color: red; }"), std::string("css"));
    CHECK_EQ(kind_of("@charset \"utf-8\";\n@media screen { .x { display: none; } }"), std::string("css"));
    CHECK_EQ(kind_of("(function () {\n  var x = 1;\n  return x + 2;\n})();"), std::string("javascript"));
    CHECK_EQ(kind_of("YUI.add('thing', function (Y) {\n  Y.Thing = {};\n}, '1.0');"), std::string("javascript"));
    CHECK_EQ(kind_of("package com.example {\n  import flash.display.Sprite;\n  public class Main extends Sprite {\n"
                     "    public function Main() { var x:int = 1; }\n  }\n}"),
             std::string("actionscript"));
    CHECK_EQ(kind_of("Permission is hereby granted, free of charge, to any person obtaining a copy of this software "
                     "and associated documentation files, to deal in the Software without restriction."),
             std::string("license"));
    CHECK_EQ(kind_of("# Widget\n\nA small widget.\n\n## Usage\n\n- first\n- second\n- third\n"), std::string("documentation"));
    CHECK_EQ(kind_of("just some words on one line"), std::string("plain"));
    CHECK_EQ(kind_of(""), std::string("plain"));
    CHECK_EQ(kind_of(" \r\n\t "), std::string("plain"));
}

CM_TEST(catalog_facts, json_with_unescaped_quotes_in_values_is_still_json) {
    CHECK_EQ(kind_of(R"({"caption":"Visit <a href="http://example.test">our site</a>."})"), std::string("json"));
    CHECK_EQ(kind_of(R"({"classes":{"A":{"description":"When the "app-content" module is used."}}})"),
             std::string("json"));
    CHECK_EQ(kind_of(R"(["A "quoted" word", {"a": 1e+5}])"), std::string("json"));
}

CM_TEST(catalog_facts, text_kinds_near_misses) {
    // A licence header in a comment does not make the script under it a licence.
    CHECK_EQ(kind_of("/*\n Permission is hereby granted, free of charge, to any person.\n*/\n"
                     "var a = function () { return 1; };"),
             std::string("javascript"));
    // Nor a stylesheet.
    CHECK_EQ(kind_of("/* Licensed under the MIT license */\n.a { color: red; }\n.b { margin: 0; }"), std::string("css"));
    // An object literal assigned in script is script, not JSON; so is a call.
    CHECK_EQ(kind_of("var config = {\n  \"name\": \"value\"\n};"), std::string("javascript"));
    CHECK_EQ(kind_of("{ \"a\": f(1) }"), std::string("plain"));
    CHECK(kind_of(R"({"a" = "b"})") != "json");
    CHECK(kind_of(R"({"a":{"b": f(1)}})") != "json");
    CHECK(kind_of(R"([settings])") != "json");
    // JSON must close what it opens, and nothing may follow it.
    CHECK_EQ(kind_of("{ \"a\": [1, 2 }"), std::string("plain"));
    CHECK_EQ(kind_of("{ \"a\": 1 } trailing"), std::string("plain"));
    // Script that builds markup in strings is still script.
    CHECK_EQ(kind_of("function render() {\n  var s = '<div>' + name + '</div>';\n  return s;\n}"),
             std::string("javascript"));
    // Every result is one of the listed kinds.
    for (const char* sample : {"<a>", "{", "@", "/*", "//", "<?", "#", "- - -", "function", "{}", "[]"}) {
        const std::string k = kind_of(sample);
        bool known = false;
        for (const char* name : kTextKinds) known = known || k == name;
        CHECK_MSG(known, std::string(sample) + " -> " + k);
    }
}
