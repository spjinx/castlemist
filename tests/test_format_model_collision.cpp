/// @file
/// @brief The model collision reader (format/model_collision.h) on hand-built files:
///        both pointer widths, every cut-off length, bad pointers and bad numbers.

#include "test_framework.h"

#include "model_collision_fixture.h"

#include "castlemist/format/model_collision.h"

#include <limits>

namespace {

namespace fmt = castlemist::format;
namespace cf = collision_fixture;
using Status = fmt::ModelCollisionRead;

} // namespace

CM_TEST(model_collision, reads_parts_blockers_states_and_geometries_at_both_pointer_widths) {
    for (size_t ptr : {size_t{4}, size_t{8}}) {
        fmt::ModelCollision c;
        std::string error = "stale";
        CHECK(fmt::read_model_collision(cf::gate_bytes(ptr), c, &error) == Status::Ok);
        CHECK(error.empty());
        CHECK_EQ(c.version, 16);
        CHECK_EQ(c.parts.size(), size_t{2});
        CHECK_EQ(c.triangles(), size_t{24});
        CHECK_EQ(c.parts[0].vertices.size(), size_t{24});
        CHECK_EQ(c.parts[0].indices.size(), size_t{36});
        CHECK(c.parts[1].vertices[0] == -2.0f && c.parts[1].vertices[1] == -0.5f);
        CHECK(c.parts[0].surfaces == std::vector<uint16_t>({65535}));
        CHECK_EQ(c.parts[0].mopp_bytes, size_t{5});
        CHECK_EQ(c.blockers.size(), size_t{1});
        CHECK_EQ(c.blockers[0].vertices.size(), size_t{24});
        CHECK_EQ(c.states.size(), size_t{3});
        CHECK_EQ(c.states[0].sequence, uint64_t{464399});
        CHECK(c.states[1].parts == std::vector<uint32_t>({1, 0}));
        CHECK(c.states[1].blockers == std::vector<uint32_t>({0}));
        CHECK(c.states[0].blockers.empty());
        CHECK_EQ(c.geometries.size(), size_t{1});
        CHECK_EQ(c.geometries[0].quantized_extents, uint8_t{2});
        CHECK(c.geometries[0].states == std::vector<uint32_t>({0, 1, 2}));
        CHECK_EQ(c.bad_references, size_t{0});
    }
}

CM_TEST(model_collision, an_empty_file_reads_as_no_parts) {
    fmt::ModelCollision c;
    CHECK(fmt::read_model_collision(cf::Writer(8).write({}), c) == Status::Ok);
    CHECK(c.parts.empty() && c.blockers.empty() && c.states.empty() && c.geometries.empty());
    CHECK_EQ(c.triangles(), size_t{0});
}

CM_TEST(model_collision, the_flags_are_kept_as_stored) {
    cf::File f = cf::gate();
    f.flags = 0x80000005u;
    fmt::ModelCollision c;
    CHECK(fmt::read_model_collision(cf::Writer(8).write(f), c) == Status::Ok);
    CHECK_EQ(c.flags, 0x80000005u);
}

// Cut off anywhere, the file never reads past its end and never reads as whole.
CM_TEST(model_collision, every_cut_off_length_is_refused) {
    for (size_t ptr : {size_t{4}, size_t{8}}) {
        const std::vector<uint8_t> whole = cf::gate_bytes(ptr);
        for (size_t n = 0; n < whole.size(); ++n) {
            // An exact-size copy: a read past the end is a heap overrun the sanitizers and
            // the debug allocator see.
            const std::vector<uint8_t> cut(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(n));
            fmt::ModelCollision c;
            std::string error;
            const Status s = fmt::read_model_collision(cut, c, &error);
            CHECK(s == Status::Malformed || s == Status::NotCollision);
            CHECK(!error.empty());
            CHECK(c.parts.empty() && c.states.empty());
            if (s == Status::Ok) return;   // one report is enough
        }
    }
}

// The same bytes with the chunk's size lowered to match: the lists then point past the chunk.
CM_TEST(model_collision, lists_that_run_past_the_chunk_are_malformed) {
    cf::Writer w(8);
    const std::vector<uint8_t> whole = w.write(cf::gate());
    for (size_t drop : {size_t{1}, size_t{7}, size_t{40}, size_t{200}}) {
        std::vector<uint8_t> cut(whole.begin(), whole.end() - static_cast<std::ptrdiff_t>(drop));
        const uint32_t size = static_cast<uint32_t>(cut.size() - 20);
        for (int k = 0; k < 4; ++k) cut[16 + static_cast<size_t>(k)] = static_cast<uint8_t>(size >> (8 * k));
        fmt::ModelCollision c;
        std::string error;
        CHECK(fmt::read_model_collision(cut, c, &error) == Status::Malformed);
        CHECK(error.find("damaged") != std::string::npos);
        CHECK(c.parts.empty());
    }
}

CM_TEST(model_collision, bad_pointers_and_counts_are_malformed) {
    for (size_t ptr : {size_t{4}, size_t{8}}) {
        cf::Writer w(ptr);
        w.write(cf::gate());
        const size_t parts = w.root() + 32;   // the collisions array_ptr
        fmt::ModelCollision c;

        // A count no file has.
        cf::Writer huge(ptr);
        huge.write(cf::gate());
        huge.put(parts, std::numeric_limits<uint32_t>::max(), 4);
        CHECK(fmt::read_model_collision(huge.bytes(), c) == Status::Malformed);

        // A count that does not fit the bytes left.
        cf::Writer many(ptr);
        many.write(cf::gate());
        many.put(parts, 60000, 4);
        CHECK(fmt::read_model_collision(many.bytes(), c) == Status::Malformed);

        // A pointer before the chunk, one past it, and a null one with a count.
        for (int64_t delta : {int64_t{-100000}, int64_t{100000}, int64_t{0}}) {
            cf::Writer bad(ptr);
            bad.write(cf::gate());
            bad.put(parts + 4, static_cast<uint64_t>(delta), ptr);
            CHECK(fmt::read_model_collision(bad.bytes(), c) == Status::Malformed);
            CHECK(c.parts.empty());
        }

        // A part's vertex list longer than the file.
        cf::Writer verts(ptr);
        verts.write(cf::gate());
        // Element 0 of collisions sits where the pointer leads; its vertices field is one array on.
        const auto read_ptr = [&](const std::vector<uint8_t>& v, size_t at) {
            int64_t d = 0;
            for (size_t k = 0; k < ptr; ++k) d |= static_cast<int64_t>(v[at + k]) << (8 * k);
            if (ptr == 4) d = static_cast<int32_t>(d);
            return static_cast<size_t>(static_cast<int64_t>(at) + d);
        };
        const size_t element = read_ptr(verts.bytes(), parts + 4);
        verts.put(element + w.array_size(), 1u << 24, 4);
        CHECK(fmt::read_model_collision(verts.bytes(), c) == Status::Malformed);
    }
}

CM_TEST(model_collision, triangles_that_name_missing_vertices_are_left_out) {
    cf::File f = cf::gate();
    f.parts[0].indices[3] = 8;        // one past the 8 corners
    f.parts[0].indices[7] = 65535;
    f.parts[1].indices.push_back(0);  // a stray index: not a whole triangle
    fmt::ModelCollision c;
    CHECK(fmt::read_model_collision(cf::Writer(8).write(f), c) == Status::Ok);
    CHECK_EQ(c.parts[0].dropped_triangles, size_t{2});
    CHECK_EQ(c.parts[0].triangles(), size_t{10});
    CHECK_EQ(c.parts[1].triangles(), size_t{12});
    for (const fmt::CollisionPart& p : c.parts)
        for (uint16_t i : p.indices) CHECK(i < p.vertices.size() / 3);
}

CM_TEST(model_collision, state_entries_past_the_arrays_are_kept_and_counted) {
    cf::File f = cf::gate();
    f.states[0].parts = {0, 9};
    f.states[1].blockers = {0, 3, 4};
    fmt::ModelCollision c;
    CHECK(fmt::read_model_collision(cf::Writer(4).write(f), c) == Status::Ok);
    CHECK(c.states[0].parts == std::vector<uint32_t>({0, 9}));
    CHECK_EQ(c.bad_references, size_t{3});
}

CM_TEST(model_collision, other_files_and_versions_say_what_they_are) {
    fmt::ModelCollision c;
    std::string error;
    CHECK(fmt::read_model_collision({}, c, &error) == Status::NotCollision);
    CHECK(!error.empty());
    const std::vector<uint8_t> text = {'h', 'e', 'l', 'l', 'o', ' ', 'w', 'o', 'r', 'l', 'd', '!', '!', '!', '!', '!'};
    CHECK(fmt::read_model_collision(text, c, &error) == Status::NotCollision);

    // A packfile without a havk chunk.
    std::vector<uint8_t> other = cf::gate_bytes();
    other[12] = 'x';
    CHECK(fmt::read_model_collision(other, c, &error) == Status::NotCollision);
    CHECK(error.find("havk") != std::string::npos);

    // A version the reader has no layout for is named, not guessed at.
    cf::File f = cf::gate();
    f.version = 14;
    CHECK(fmt::read_model_collision(cf::Writer(8).write(f), c, &error) == Status::Unsupported);
    CHECK(error.find("14") != std::string::npos);
    CHECK(c.parts.empty());
    f.version = 15;
    CHECK(fmt::read_model_collision(cf::Writer(8).write(f), c, &error) == Status::Ok);

    // A map's havk chunk reads the same way (another container).
    CHECK(fmt::read_model_collision(cf::Writer(8).write(cf::gate(), "mapc"), c) == Status::Ok);
    CHECK_EQ(c.parts.size(), size_t{2});
}
