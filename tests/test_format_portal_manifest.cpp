// The Game Content Portal manifest reader (castlemist/format/portal_manifest.h) on
// hand-made files: every version, both pointer widths, nulls, and damage.

#include "test_framework.h"

#include "castlemist/format/portal_manifest.h"
#include "portal_manifest_fixture.h"

#include <cmath>

namespace {

namespace fmt = castlemist::format;
using namespace cm_test_portal;

const uint8_t kGuid[16] = {0xe0, 0xba, 0x89, 0x2b, 0x72, 0x04, 0xe9, 0x48,
                           0xa8, 0x42, 0x1f, 0x40, 0x96, 0xb9, 0x75, 0xca};

std::vector<Map> sample() {
    Map a;
    std::memcpy(a.guid, kGuid, 16);
    a.map_id = 50;
    Start s;
    s.token = 0xd2fa8d3f;
    s.pos[0] = -12810.0f, s.pos[1] = -19599.0f, s.pos[2] = -910.0f;
    s.radius = 150.0f;
    s.models = {{1200313, 0, 0, 0x1122334455667788ull}, {195842, 4, 1, 0}, {0, 0, 2, 0}};
    a.starts.push_back(s);
    Start t;
    t.token = 7;
    t.models = {{65535, 0, 0, 0}};
    a.starts.push_back(t);
    Redirector r;
    r.guid[0] = 1;
    r.map_id = 51;
    r.token = 9;
    r.pos[0] = 1.5f;
    r.radius = 20.0f;
    a.redirectors.push_back(r);
    Map b;   // a map with nothing: 0 starts, 0 models
    b.guid[15] = 0xff;
    b.map_id = 52;
    return {a, b};
}

} // namespace

CM_TEST(portal_manifest, reads_v2_with_both_pointer_widths) {
    for (int ptr : {4, 8}) {
        const auto bytes = Builder(ptr, 2).build(sample());
        const fmt::PortalManifest m = fmt::read_portal_manifest(bytes);
        CHECK(m.ok);
        CHECK_EQ(m.error, std::string());
        CHECK_EQ(m.version, uint16_t{2});
        CHECK_EQ(m.pointer_size, ptr);
        CHECK_EQ(m.maps.size(), size_t{2});
        CHECK_EQ(m.start_count, size_t{2});
        CHECK_EQ(m.model_count, size_t{4});
        const fmt::PortalMap& a = m.maps[0];
        CHECK_EQ(fmt::content_map_guid_text(a.guid), std::string("{2b89bae0-0472-48e9-a842-1f4096b975ca}"));
        CHECK_EQ(a.model_count, size_t{4});
        CHECK_EQ(a.starts.size(), size_t{2});
        const fmt::PortalStart& s = a.starts[0];
        CHECK_EQ(s.token, 0xd2fa8d3fu);
        CHECK(s.position[0] == -12810.0f && s.position[1] == -19599.0f && s.position[2] == -910.0f);
        CHECK(s.radius == 150.0f);
        CHECK_EQ(s.models.size(), size_t{3});
        CHECK_EQ(s.models[0].file_id, 1200313u);
        CHECK_EQ(s.models[0].permutation, 0x1122334455667788ull);
        CHECK_EQ(s.models[1].file_id, 195842u);
        CHECK_EQ(s.models[1].flags, 4u);
        CHECK_EQ(s.models[1].type, 1u);
        CHECK_EQ(s.models[2].file_id, 0u);   // a null filename
        CHECK_EQ(s.models[2].type, 2u);
        CHECK_EQ(a.starts[1].models[0].file_id, 65535u);
        CHECK_EQ(a.redirectors.size(), size_t{1});
        CHECK_EQ(a.redirectors[0].guid[0], uint8_t{1});
        CHECK_EQ(a.redirectors[0].token, 9u);
        CHECK(a.redirectors[0].position[0] == 1.5f && a.redirectors[0].radius == 20.0f);
        CHECK(m.maps[1].starts.empty());
        CHECK_EQ(m.maps[1].model_count, size_t{0});
    }
}

CM_TEST(portal_manifest, reads_v1_and_v0_map_ids) {
    for (uint16_t v : {uint16_t{0}, uint16_t{1}}) {
        const auto bytes = Builder(8, v).build(sample());
        const fmt::PortalManifest m = fmt::read_portal_manifest(bytes);
        CHECK(m.ok);
        CHECK_EQ(m.version, v);
        CHECK_EQ(m.maps.size(), size_t{2});
        CHECK_EQ(m.maps[0].map_id, 50u);
        CHECK_EQ(m.maps[1].map_id, 52u);
        CHECK_EQ(m.maps[0].redirectors[0].map_id, 51u);
        CHECK_EQ(fmt::portal_map_label(m, m.maps[0]), std::string("map 50"));
        CHECK_EQ(m.maps[0].starts[0].models[1].file_id, 195842u);
        // v0 models have no permutation.
        CHECK_EQ(m.maps[0].starts[0].models[0].permutation, v == 0 ? 0ull : 0x1122334455667788ull);
    }
}

CM_TEST(portal_manifest, empty_manifest_reads) {
    const auto bytes = Builder(8, 2).build({});
    const fmt::PortalManifest m = fmt::read_portal_manifest(bytes);
    CHECK(m.ok);
    CHECK(m.maps.empty());
}

CM_TEST(portal_manifest, refuses_other_files_and_versions) {
    CHECK(!fmt::read_portal_manifest(std::vector<uint8_t>{}).ok);
    auto bytes = Builder(8, 2).build(sample());
    auto other = bytes;
    std::memcpy(other.data() + 8, "cmaC", 4);
    const auto m1 = fmt::read_portal_manifest(other);
    CHECK(!m1.ok);
    CHECK(m1.error.find("not a Game Content Portal") != std::string::npos);
    auto v3 = bytes;
    v3[20] = 3;
    const auto m2 = fmt::read_portal_manifest(v3);
    CHECK(!m2.ok);
    CHECK(m2.error.find("version 3") != std::string::npos);
    auto nochunk = bytes;
    std::memcpy(nochunk.data() + 12, "xxxx", 4);
    CHECK(fmt::read_portal_manifest(nochunk).error.find("no mfst") != std::string::npos);
}

CM_TEST(portal_manifest, damage_never_reads_outside_the_chunk) {
    const auto good = Builder(8, 2).build(sample());
    // A truncated file: the chunk runs past the end.
    auto cut = good;
    cut.resize(cut.size() - 3);
    CHECK(!fmt::read_portal_manifest(cut).ok);
    // A count too large for the bytes behind it.
    auto big = good;
    big[28] = 0xff, big[29] = 0xff, big[30] = 0xff, big[31] = 0x7f;
    const auto m = fmt::read_portal_manifest(big);
    CHECK(!m.ok);
    CHECK(m.maps.empty());
    // A pointer outside the chunk.
    auto far = good;
    far[32 + 7] = 0x40;
    CHECK(!fmt::read_portal_manifest(far).ok);
    // A count with a null pointer.
    auto null = good;
    std::memset(null.data() + 32, 0, 8);
    CHECK(!fmt::read_portal_manifest(null).ok);
    // Every single-byte change of the payload is read or refused, never more.
    for (size_t i = 28; i < good.size(); ++i) {
        auto b = good;
        b[i] ^= 0xa5;
        const auto r = fmt::read_portal_manifest(b);
        CHECK(r.ok || !r.error.empty());
    }
}

CM_TEST(portal_manifest, guid_text_round_trips) {
    fmt::ContentGuid g{};
    std::memcpy(g.data(), kGuid, 16);
    fmt::ContentGuid back{};
    CHECK(fmt::parse_content_map_guid(fmt::content_map_guid_text(g), back));
    CHECK(back == g);
    CHECK(fmt::parse_content_map_guid("2b89bae0-0472-48e9-a842-1f4096b975ca", back));
    CHECK(back == g);
    CHECK(!fmt::parse_content_map_guid("{2b89bae0-0472}", back));
    CHECK(!fmt::parse_content_map_guid("zz89bae0-0472-48e9-a842-1f4096b975ca", back));
}
