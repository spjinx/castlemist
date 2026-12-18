/// @file
/// @brief The STAR reader's bounds (format/star_field.h over model::Extractor::parseStars)
///        and the CSV / JSON forms, on synthetic STAR packfiles (docs/research/gw2-sky.md §8.2).

#include "test_framework.h"

#include "castlemist/format/star_field.h"

#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace {

namespace fmt = castlemist::format;

/// A STAR packfile laid out as §8.2 reads it: chunk STAR at 12, its data at 28 =
/// {float S, u32 count, ptr stars, ptr filename}, then the filename's four words,
/// then the stars.
struct StarBytes {
    std::vector<uint8_t> bytes;
    size_t ptr;
    static constexpr size_t chunk = 12, c = 28;
    size_t name_field() const { return c + 8 + ptr; }
    size_t name_at() const { return c + 8 + 2 * ptr; }
    size_t stars_at() const { return name_at() + 8; }

    void put(size_t at, uint64_t value, size_t size) {
        for (size_t i = 0; i < size; ++i) bytes.at(at + i) = static_cast<uint8_t>(value >> (i * 8));
    }
    void putf(size_t at, float f) { put(at, std::bit_cast<uint32_t>(f), 4); }
    /// Point the self-relative pointer at @p field to absolute @p target.
    void point(size_t field, size_t target) { put(field, static_cast<uint64_t>(target) - field, ptr); }
    void set_chunk_size(size_t n) { put(chunk + 4, n, 4); }
    void set_count(uint32_t n) { put(c + 4, n, 4); }

    StarBytes(size_t ptr_size, const std::vector<fmt::Star>& stars, float scale = 0.125f, uint32_t atlas = 187543)
        : ptr(ptr_size) {
        bytes.assign(stars_at() + stars.size() * 24, 0);
        std::memcpy(bytes.data(), "PF", 2);
        put(2, ptr == 8 ? 5 : 1, 2);
        put(6, 12, 2);
        std::memcpy(bytes.data() + 8, "STAR", 4);
        std::memcpy(bytes.data() + chunk, "STAR", 4);
        set_chunk_size(bytes.size() - chunk - 8);
        put(chunk + 8, 0, 2);    // chunk version 0
        put(chunk + 10, 16, 2);  // chunk header size
        putf(c, scale);
        set_count(static_cast<uint32_t>(stars.size()));
        point(c + 8, stars_at());
        if (atlas) {
            point(name_field(), name_at());
            put(name_at(), 0x100 + (atlas - 1) % 0xFF00, 2);
            put(name_at() + 2, 0x100 + (atlas - 1) / 0xFF00, 2);
        }
        for (size_t i = 0; i < stars.size(); ++i) {
            const fmt::Star& s = stars[i];
            const float f[6] = {s.e0, s.e1, s.u0, s.u1, s.v0, s.v1};
            for (int k = 0; k < 6; ++k) putf(stars_at() + i * 24 + k * 4, f[k]);
        }
    }
    fmt::StarField read() const { return fmt::read_star_field(bytes.data(), bytes.size()); }
};

const std::vector<fmt::Star> kTwo = {
    {0.0f, 0.0f, 0.0f, 0.125f, 0.0f, 0.25f},
    {-1.5f, 1.25f, 0.5f, 0.625f, 0.75f, 1.0f},
};

bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

} // namespace

CM_TEST(star_field, reads_both_pointer_widths) {
    for (size_t ptr : {4u, 8u}) {
        StarBytes pf(ptr, kTwo);
        const fmt::StarField f = pf.read();
        CHECK(f.present);
        CHECK(f.ok());
        CHECK(f.error.empty());
        CHECK_EQ(f.scale, 0.125f);
        CHECK_EQ(f.atlas, 187543u);   // §8.2: words (0xdf96, 0x0102)
        CHECK_EQ(f.stars.size(), size_t{2});
        if (f.stars.size() == 2) {
            CHECK_EQ(f.stars[1].e0, -1.5f);
            CHECK_EQ(f.stars[1].e1, 1.25f);
            CHECK_EQ(f.stars[1].u0, 0.5f);
            CHECK_EQ(f.stars[1].u1, 0.625f);
            CHECK_EQ(f.stars[1].v0, 0.75f);
            CHECK_EQ(f.stars[1].v1, 1.0f);
        }
    }
}

CM_TEST(star_field, no_atlas_and_no_stars_are_not_errors) {
    StarBytes pf(8, {}, 0.5f, 0);
    const fmt::StarField f = pf.read();
    CHECK(f.ok());
    CHECK_EQ(f.atlas, 0u);
    CHECK(f.stars.empty());
}

CM_TEST(star_field, star_array_must_fit_the_chunk) {
    {  // one star more than the chunk holds
        StarBytes pf(8, kTwo);
        pf.set_count(3);
        const fmt::StarField f = pf.read();
        CHECK(f.present);
        CHECK_FALSE(f.ok());
        CHECK(f.stars.empty());
        CHECK(has(f.error, "3 stars"));
    }
    {  // a count whose byte size wraps 32 bits: refused before anything is reserved
        StarBytes pf(4, kTwo);
        pf.set_count(0xFFFFFFFFu);
        const fmt::StarField f = pf.read();
        CHECK_FALSE(f.ok());
        CHECK(f.stars.empty());
    }
    {  // the file goes on past the chunk, but the stars must end inside it
        StarBytes pf(8, kTwo);
        pf.set_chunk_size(pf.bytes.size() - StarBytes::chunk - 8 - 24);
        const fmt::StarField f = pf.read();
        CHECK_FALSE(f.ok());
        CHECK(f.stars.empty());
    }
    {  // the array pointer leaves the chunk backwards
        StarBytes pf(8, kTwo);
        pf.point(StarBytes::c + 8, 4);
        CHECK_FALSE(pf.read().ok());
    }
    {  // a count with a null array pointer
        StarBytes pf(8, kTwo);
        pf.put(StarBytes::c + 8, 0, 8);
        const fmt::StarField f = pf.read();
        CHECK_FALSE(f.ok());
        CHECK(has(f.error, "null"));
    }
}

CM_TEST(star_field, atlas_reference_must_be_in_the_chunk) {
    {
        StarBytes pf(8, kTwo);
        pf.point(pf.name_field(), pf.bytes.size() + 64);
        const fmt::StarField f = pf.read();
        CHECK_FALSE(f.ok());
        CHECK(has(f.error, "atlas"));
    }
    {  // two bytes short of its two words
        StarBytes pf(4, kTwo);
        pf.point(pf.name_field(), pf.bytes.size() - 2);
        CHECK_FALSE(pf.read().ok());
    }
}

CM_TEST(star_field, header_chunk_and_file_errors) {
    {  // the chunk ends inside its own header
        StarBytes pf(8, kTwo);
        pf.set_chunk_size(8 + 8);
        CHECK_FALSE(pf.read().ok());
    }
    {  // the chunk claims more bytes than the file has
        StarBytes pf(8, kTwo);
        pf.set_chunk_size(pf.bytes.size());
        const fmt::StarField f = pf.read();
        CHECK_FALSE(f.ok());
        CHECK(f.stars.empty());
    }
    {  // only v0 is known (§8.2)
        StarBytes pf(8, kTwo);
        pf.put(StarBytes::chunk + 8, 1, 2);
        const fmt::StarField f = pf.read();
        CHECK_FALSE(f.ok());
        CHECK(has(f.error, "version 1"));
    }
    {  // cut short anywhere: an error, never a throw
        StarBytes pf(8, kTwo);
        for (size_t n = 0; n < pf.bytes.size(); ++n) {
            const fmt::StarField f = fmt::read_star_field(pf.bytes.data(), n);
            CHECK_FALSE(f.ok());
        }
    }
    {
        const uint8_t junk[16] = {'R', 'I', 'F', 'F'};
        const fmt::StarField f = fmt::read_star_field(junk, sizeof junk);
        CHECK_FALSE(f.present);
        CHECK(has(f.error, "packfile"));
        CHECK_FALSE(fmt::read_star_field(nullptr, 0).ok());
    }
    {  // a packfile without a STAR chunk
        StarBytes pf(8, kTwo);
        std::memcpy(pf.bytes.data() + StarBytes::chunk, "MODL", 4);
        const fmt::StarField f = pf.read();
        CHECK_FALSE(f.present);
        CHECK(has(f.error, "no STAR chunk"));
    }
}

CM_TEST(star_field, range_skips_non_finite_stars) {
    fmt::StarField f;
    f.present = true;
    f.stars = kTwo;
    f.stars.push_back({std::numeric_limits<float>::quiet_NaN(), 0.5f, 0, 0, 0, 0});
    f.stars.push_back({3.0f, std::numeric_limits<float>::infinity(), 0, 0, 0, 0});
    const fmt::StarFieldRange r = fmt::star_field_range(f);
    CHECK(r.any);
    CHECK_EQ(r.non_finite, size_t{2});
    CHECK_EQ(r.az_min, -1.5f);
    CHECK_EQ(r.az_max, 0.0f);
    CHECK_EQ(r.el_min, 0.0f);
    CHECK_EQ(r.el_max, 1.25f);
    CHECK_FALSE(fmt::star_field_range(fmt::StarField{}).any);
}

CM_TEST(star_field, csv_rows) {
    fmt::StarField f;
    f.present = true;
    f.scale = 0.125f;
    f.stars = kTwo;
    f.stars.push_back({0.1f, std::numeric_limits<float>::quiet_NaN(), 0, 0, 0, 0});
    CHECK_EQ(fmt::star_field_csv(f),
             std::string("index,azimuth,elevation,u0,u1,v0,v1\n"
                         "0,0,0,0,0.125,0,0.25\n"
                         "1,-1.5,1.25,0.5,0.625,0.75,1\n"
                         "2,0.100000001,nan,0,0,0,0\n"));
}

CM_TEST(star_field, json_dump) {
    fmt::StarField f;
    f.present = true;
    f.scale = 0.125f;
    f.atlas = 187543;
    f.stars = kTwo;
    const nlohmann::json j = fmt::star_field_json(f);
    CHECK_EQ(j.dump(),
             std::string("{\"atlasFileId\":187543,\"azimuth\":{\"max\":0.0,\"min\":-1.5},\"count\":2,"
                         "\"elevation\":{\"max\":1.25,\"min\":0.0},\"scale\":0.125,\"stars\":["
                         "{\"azimuth\":0.0,\"elevation\":0.0,\"index\":0,\"u0\":0.0,\"u1\":0.125,\"v0\":0.0,\"v1\":0.25},"
                         "{\"azimuth\":-1.5,\"elevation\":1.25,\"index\":1,\"u0\":0.5,\"u1\":0.625,\"v0\":0.75,\"v1\":1.0}]}"));
    // 9 significant digits: 0.1f is written 0.100000001 and reads back as 0.1f.
    f.stars = {{0.1f, 0.2f, 0, 0, 0, 0}};
    f.atlas = 0;
    const nlohmann::json k = fmt::star_field_json(f);
    CHECK(k["atlasFileId"].is_null());
    CHECK_EQ(static_cast<float>(k["stars"][0]["azimuth"].get<double>()), 0.1f);
    CHECK_EQ(static_cast<float>(k["stars"][0]["elevation"].get<double>()), 0.2f);
    CHECK(fmt::star_field_json(fmt::StarField{})["azimuth"].is_null());
}
