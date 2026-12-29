/// @file
/// @brief Reading one archive entry in checked pieces (read_entry, read_stored_entry), and
///        the slow reference decoder our fast ones are compared with (decoder_check.h).

#include "castlemist/native/cmp_compress_method0.hpp"
#include "castlemist/native/cmp_reference_method0.hpp"
#include "castlemist/native/decoder_check.h"
#include "castlemist/native/gw2dat.h"
#include "test_framework.h"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <random>

namespace {

namespace cmp = castlemist::cmp;
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

/// Bytes that pack: runs, repeats from far back and some noise.
Bytes mixed(size_t n, uint32_t seed) {
    std::mt19937 rng(seed);
    Bytes out;
    while (out.size() < n) {
        const uint32_t kind = rng() % 3, len = 1 + rng() % 400;
        for (uint32_t i = 0; i < len && out.size() < n; ++i) {
            if (kind == 0) out.push_back(static_cast<uint8_t>(rng()));
            else if (kind == 1 || out.size() < 30000) out.push_back(static_cast<uint8_t>(len));
            else out.push_back(out[out.size() - 29999]);
        }
    }
    return out;
}

/// One entry in a file of its own, after 100 other bytes and before 50 more.
struct OneEntry {
    fs::path path;
    MftData entry;
    OneEntry(const Bytes& raw, bool packed, size_t cut = 0) {
        static int n = 0;
        path = fs::temp_directory_path() / ("cm_entry_read_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(n++));
        entry.offset = 100;
        entry.size = static_cast<uint32_t>(raw.size());
        entry.compression_flag = packed ? 8 : 0;
        std::ofstream f(path, std::ios::binary);
        const std::string pad(100, 'x');
        f.write(pad.data(), 100);
        f.write(reinterpret_cast<const char*>(raw.data()), static_cast<std::streamsize>(raw.size() - cut));
        if (!cut) f.write(pad.data(), 50);
    }
    ~OneEntry() {
        std::error_code ec;
        fs::remove(path, ec);
    }
    Bytes read(size_t max = SIZE_MAX) const { return read_entry(path.string(), entry, max); }
    Bytes pieces() const {
        Bytes out;
        read_stored_entry(path.string(), entry, [&](std::span<const uint8_t> p) { out.insert(out.end(), p.begin(), p.end()); });
        return out;
    }
};

template <class F> std::string refusal(F&& f) {
    try {
        f();
    } catch (const std::exception& e) {
        return e.what();
    }
    return {};
}

bool has(const std::string& text, const char* words) { return text.find(words) != std::string::npos; }

/// @p packed with its content cut by @p drop bytes and its checksums made right again.
Bytes shortened(const Bytes& packed, size_t drop) {
    Bytes content = cmp::strip_crc32(packed);
    content.resize(content.size() - drop);
    return cmp::add_crc32_framing(content);
}

} // namespace

CM_TEST(entry_read, gives_the_same_bytes_as_reading_it_whole) {
    // Around one block, around the first larger read, and several of them.
    for (const size_t n : {size_t{0}, size_t{1}, size_t{0xFFFB}, size_t{0xFFFC}, size_t{0xFFFD}, size_t{0x20000}, size_t{0x111111}, size_t{0x2A0003}}) {
        const Bytes file = mixed(n, 7);
        const OneEntry stored(cmp::add_crc32_framing(file), false), packed(cmp::compress_entry(file), true);
        CHECK(stored.read() == file);
        CHECK(stored.pieces() == file);
        CHECK(packed.read() == file);
        for (const size_t head : {size_t{0}, size_t{16}, size_t{0xFFFC}, size_t{0x10001}, size_t{0x120000}}) {
            const Bytes want(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(std::min(head, n)));
            CHECK(stored.read(head) == want);
            CHECK(packed.read(head) == want);
        }
    }
    CHECK(read_entry("no such file", MftData{}).empty());
}

CM_TEST(entry_read, a_wrong_checksum_is_named_not_passed_on) {
    const Bytes file = mixed(0x90000, 11);
    for (const bool packed : {false, true}) {
        const Bytes good = packed ? cmp::compress_entry(file) : cmp::add_crc32_framing(file);
        const size_t blocks = (good.size() + 0xFFFF) / 0x10000;
        CHECK(blocks > 3);
        // In a block's content, in a checksum word, and in the last word of the entry.
        for (const size_t at : {size_t{0x20123}, size_t{0x2FFFE}, good.size() - 1}) {
            Bytes bad = good;
            bad[at] ^= 0x10;
            const OneEntry e(bad, packed);
            const std::string why = refusal([&] { e.read(); });
            CHECK(has(why, "damaged"));
            CHECK(has(why, ("part " + std::to_string(at / 0x10000 + 1) + " of " + std::to_string(blocks)).c_str()));
            if (!packed) CHECK_EQ(refusal([&] { e.pieces(); }), why);
            CHECK_EQ(e.read(16).size(), size_t{16});   // the first block is whole: a head can be read
        }
    }
    // The archive's own tables have no checksums inside.
    OneEntry table(mixed(4096, 3), false);
    CHECK_FALSE(refusal([&] { table.read(); }).empty());
    table.entry.framed = false;
    CHECK_EQ(table.read().size(), size_t{4092});
}

CM_TEST(entry_read, a_file_that_ends_inside_the_entry_is_named) {
    const Bytes file = mixed(0x50000, 13);
    for (const size_t cut : {size_t{1}, size_t{0x10000}, size_t{0x30000}}) {
        const OneEntry stored(cmp::add_crc32_framing(file), false, cut), packed(cmp::compress_entry(file), true, cut);
        CHECK(has(refusal([&] { stored.read(); }), "cut short"));
        CHECK(has(refusal([&] { stored.pieces(); }), "cut short"));
        CHECK(has(refusal([&] { packed.read(); }), "cut short"));
    }
}

CM_TEST(entry_read, a_packed_stream_that_lacks_its_last_words_is_refused) {
    // The checksums are right, so only the decoder can tell. Up to four words used to be read
    // as zeros, and the last bytes of the file came out wrong with no error.
    const Bytes file = mixed(0x18000, 17), packed = cmp::compress_entry(file);
    for (const size_t drop : {size_t{4}, size_t{8}, size_t{16}, size_t{400}}) {
        const Bytes cut = shortened(packed, drop);
        CHECK_FALSE(refusal([&] { cmp::reference::decode_entry(cut, true); }).empty());
        for (const cmp::NamedDecoder& d : cmp::entry_decoders(true)) CHECK_FALSE(refusal([&] { d.decode(cut); }).empty());
        const OneEntry e(cut, true);
        CHECK_FALSE(refusal([&] { e.read(); }).empty());
        CHECK_EQ(e.read(64), Bytes(file.begin(), file.begin() + 64));
    }
}

CM_TEST(decoder_check, every_decoder_agrees_with_the_reference) {
    for (const size_t n : {size_t{0}, size_t{1}, size_t{0xFFFC}, size_t{0x10004}, size_t{0x48123}})
        for (const bool packed : {false, true}) {
            const Bytes file = mixed(n, static_cast<uint32_t>(n) + 1);
            const Bytes raw = packed ? cmp::compress_entry(file) : cmp::add_crc32_framing(file);
            CHECK(cmp::reference::decode_entry(raw, packed) == file);
            const cmp::DecoderCheck c = cmp::check_decoders(raw, packed, cmp::entry_decoders(packed));
            CHECK_EQ(c.size, n);
            CHECK(c.refused.empty());
            CHECK(c.differences.empty());
        }
}

CM_TEST(decoder_check, says_where_a_wrong_decoder_differs) {
    const Bytes file = mixed(5000, 5), raw = cmp::compress_entry(file);
    const std::vector<cmp::NamedDecoder> wrong{
        {"flips", [](std::span<const uint8_t> r) { Bytes b = cmp::decompress_entry(r); b[1234] ^= 1; return b; }},
        {"short", [](std::span<const uint8_t> r) { return cmp::decompress_entry(r, 4000); }},
        {"long", [](std::span<const uint8_t> r) { Bytes b = cmp::decompress_entry(r); b.push_back(9); return b; }},
        {"refuses", [](std::span<const uint8_t>) -> Bytes { throw cmp::decode_error("no"); }},
        {"right", [](std::span<const uint8_t> r) { return cmp::decompress_entry(r); }}};
    const auto d = cmp::check_decoders(raw, true, wrong).differences;
    CHECK_EQ(d.size(), size_t{4});
    CHECK_EQ(d[0].decoder, std::string("flips"));
    CHECK_EQ(d[0].offset, size_t{1234});
    CHECK_EQ(d[0].expected, int(file[1234]));
    CHECK_EQ(d[0].got, int(file[1234] ^ 1));
    CHECK_EQ(d[1].offset, size_t{4000});
    CHECK_EQ(d[1].got, -1);
    CHECK_EQ(d[1].got_size, size_t{4000});
    CHECK_EQ(d[2].offset, size_t{5000});
    CHECK_EQ(d[2].expected, -1);
    CHECK_EQ(d[2].got, 9);
    CHECK_EQ(d[3].error, std::string("refuses refused it: no"));

    // An entry the reference cannot unpack: a decoder that gives bytes for it is wrong too.
    const Bytes cut = shortened(raw, 8);
    const cmp::DecoderCheck c = cmp::check_decoders(
        cut, true, std::vector<cmp::NamedDecoder>{{"guesses", [](std::span<const uint8_t>) { return Bytes(3); }}});
    CHECK_FALSE(c.refused.empty());
    CHECK_EQ(c.differences.size(), size_t{1});
}

CM_TEST(decoder_check, damaged_streams_end_the_same_way_in_every_decoder) {
    const Bytes good = cmp::strip_crc32(cmp::compress_entry(mixed(20000, 23)));
    std::mt19937 rng(128);
    size_t refused = 0;
    for (int i = 0; i < 300; ++i) {
        Bytes content = good;
        for (uint32_t k = 0; k <= rng() % 3; ++k) content[8 + rng() % (content.size() - 8)] ^= static_cast<uint8_t>(1u << rng() % 8);
        if (rng() % 4 == 0) content.resize(8 + rng() % (content.size() - 8));
        const cmp::DecoderCheck c = cmp::check_decoders(cmp::add_crc32_framing(content), true, cmp::entry_decoders(true));
        refused += !c.refused.empty();
        for (const cmp::DecoderDifference& d : c.differences)
            ::castlemist::test::fail(__FILE__, __LINE__, "round " + std::to_string(i) + ", " + d.decoder + " at " + std::to_string(d.offset) + " " + d.error);
    }
    CHECK(refused > 50);
}
