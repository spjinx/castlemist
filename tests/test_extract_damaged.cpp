/// @file
/// @brief The preview's extraction of an entry whose stored checksum does not match.

#include "test_framework.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/native/cmp_compress_method0.hpp"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <string>

CM_TEST(damaged_entry, extraction_says_so) {
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / ("cm_damaged_" + std::to_string(GetCurrentProcessId()) + ".bin");
    struct Gone {
        const std::filesystem::path& p;
        ~Gone() { std::error_code ec; std::filesystem::remove(p, ec); }
    } gone{path};
    std::vector<uint8_t> text(70000);
    for (size_t i = 0; i < text.size(); ++i) text[i] = static_cast<uint8_t>("game files "[i % 11]);

    const auto extract = [&](const std::vector<uint8_t>& raw, bool packed, bool framed = true) {
        std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
        MftData e;
        e.size = static_cast<uint32_t>(raw.size());
        e.compression_flag = packed ? 8 : 0;
        e.framed = framed;
        return extract_entry(path.string(), e);
    };
    const std::vector<uint8_t> stored = castlemist::cmp::add_crc32_framing(text), packed = castlemist::cmp::compress_entry(text);
    for (const bool p : {false, true}) {
        const ExtractedEntry e = extract(p ? packed : stored, p);
        CHECK(e.damage.empty());
        CHECK(e.decompressed == text);
        CHECK(e.compressed == (p ? packed : stored));
        CHECK(e.kind == PreviewKind::Text);
    }

    // A stored file still shows; its damage goes with it.
    std::vector<uint8_t> bad = stored;
    bad[0x10010] ^= 1;
    const ExtractedEntry shown = extract(bad, false);
    CHECK_EQ(shown.decompressed.size(), text.size());
    CHECK(shown.damage.find("part 2 of 2") != std::string::npos);
    CHECK(extract(bad, false, false).damage.empty());   // one of the archive's own tables

    // A packed one that no longer unpacks: the checksum is the reason given, not the decoder's.
    std::vector<uint8_t> broken = packed;
    broken[8] ^= 0xFF;
    broken[11] ^= 0xFF;
    std::string why;
    try {
        extract(broken, true);
    } catch (const std::exception& e) {
        why = e.what();
    }
    CHECK(why.find("damaged") != std::string::npos);
}
