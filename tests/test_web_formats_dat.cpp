/// @file
/// @brief Real-data checks for the web browser formats (castlemist/format/web_*.h):
///        every ICU data file, resource pack, V8 snapshot and Flash movie the index
///        lists reads, with the facts printed for the branch report.
///
/// These files have no file id (the archive names them by base id only, and a base id
/// moves with patches), so the entries come from the index: GW2_TEST_INDEX_DB, an
/// index of this archive. Skips without GW2_TEST_DAT or the index. The exact counts are
/// those read by hand from the archive revision of 2026-12-16 (kMeasuredRevision);
/// another archive only has to read.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/format/sdk_image.h"
#include "castlemist/format/web_icu.h"
#include "castlemist/format/web_pak.h"
#include "castlemist/format/web_swf.h"
#include "castlemist/format/web_v8.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace web = castlemist::format::web;

namespace {

constexpr const char* kMeasuredRevision =
    "cmrev1:823655:1129291:a9b50cc672fff79d1c3cd4a0366736d2862865d161771e4a3bf01bb6c6e03868";

// AVIF census and text resource ids from the four packs in the 2026-12-20 archive.
constexpr const char* kPackRevision =
    "cmrev1:823656:1129292:38e3a3ad91429d8f813903aff156363bf9be686a9c3ed30a38adb61f44b54ef0";

struct WebEntries {
    std::map<std::string, std::vector<uint32_t>> bases;   ///< index type -> base ids
    bool measured = false;
    bool pack_measured = false;
};

Gw2Dat& web_dat() {
    static Gw2Dat dat;
    static int state = 0;
    if (state == 0) {
        state = 2;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            try {
                load_dat_file(dat, path);
                if (!dat.mft_data_list.empty()) state = 1;
            } catch (const std::exception&) {
            }
        }
    }
    if (state != 1) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

const WebEntries& web_entries(Gw2Dat& dat) {
    static WebEntries e;
    static int state = 0;
    if (state == 0) {
        state = 2;
        const char* idx = std::getenv("GW2_TEST_INDEX_DB");
        std::string err;
        if (idx && *idx) {
            const std::string s = idx;
            if (castlemist::db::open(std::wstring(s.begin(), s.end()), err)) {
                const std::string revision = castlemist::db::archive_identity_of(dat).to_string();
                castlemist::db::bind_archive(revision);
                castlemist::db::load_meta_map([&](uint32_t base, const char* type, const char*) {
                    if (!type) return;
                    const std::string t = type;
                    if (t == "icu" || t == "pak" || t == "v8" || t == "swf") e.bases[t].push_back(base);
                });
                castlemist::db::bind_archive("");
                castlemist::db::close();
                e.measured = revision == kMeasuredRevision;
                e.pack_measured = revision == kPackRevision;
                if (!e.measured) std::fprintf(stderr, "  (archive %s differs from the original web census)\n", revision.c_str());
                state = 1;
            }
        }
    }
    if (state != 1) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB (an index of this archive)");
    return e;
}

std::vector<uint8_t> entry(Gw2Dat& dat, uint32_t base) { return castlemist::test::gw2::row_bytes(dat, base - 1); }

double ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

} // namespace

CM_TEST(web_formats_dat, icu_data_lists_every_item_and_its_bundles_read) {
    Gw2Dat& dat = web_dat();
    const WebEntries& e = web_entries(dat);
    const auto it = e.bases.find("icu");
    CHECK(it != e.bases.end() && !it->second.empty());
    if (it == e.bases.end()) return;
    for (uint32_t base : it->second) {
        const std::vector<uint8_t> d = entry(dat, base);
        const auto t0 = std::chrono::steady_clock::now();
        const web::IcuData icu = web::read_icu_common(d.data(), d.size());
        CHECK(icu.ok);
        if (!icu.ok) continue;
        std::map<std::string, size_t> trees;
        for (const web::IcuEntry& x : icu.entries) ++trees[x.tree.empty() ? "(root)" : x.tree];
        std::printf("    base %u: %s, format %s, data %s, %zu entries, %.1f ms\n", base, icu.package.c_str(),
                    web::icu_version_label(icu.header.format_version).c_str(),
                    web::icu_version_label(icu.header.data_version).c_str(), icu.entries.size(), ms_since(t0));
        std::string line = "     ";
        for (const auto& [t, c] : trees) line += " " + t + " " + std::to_string(c);
        std::printf("%s\n", line.c_str());
        if (e.measured) {
            CHECK_EQ(icu.entries.size(), size_t(2124));
            CHECK_EQ(trees["(root)"], size_t(626));
            CHECK_EQ(trees["coll"], size_t(99));
            CHECK_EQ(trees["zone"], size_t(249));
        }
        // Every resource bundle reads (the pool bundles included), and how long the
        // biggest took.
        size_t bundles = 0, failed = 0, truncated = 0, odd = 0, local = 0, mixed = 0;
        double worst = 0;
        std::string worst_name, first_error;
        for (size_t i = 0; i < icu.entries.size(); ++i) {
            if (web::icu_item_kind(icu.entries[i].name) != "resource bundle") continue;
            ++bundles;
            const auto t1 = std::chrono::steady_clock::now();
            const web::IcuText t = web::icu_bundle_text(icu, d.data(), d.size(), i);
            const double ms = ms_since(t1);
            if (ms > worst) {
                worst = ms;
                worst_name = icu.entries[i].name;
            }
            if (!t.ok) {
                ++failed;
                if (first_error.empty()) first_error = icu.entries[i].name + ": " + t.error;
            }
            if (t.truncated) ++truncated;
            if (t.has_local_keys) ++local;
            if (t.has_local_keys && t.uses_pool) ++mixed;
            odd += t.odd_keys;
            if (t.odd_keys && odd == t.odd_keys) std::printf("      first odd keys in %s: %zu\n", icu.entries[i].name.c_str(), t.odd_keys);
            if (icu.entries[i].name == "en.res") {
                std::printf("      en.res: ok %d (%s), %zu nodes, %zu bytes of text\n%s\n", int(t.ok), t.error.c_str(), t.nodes,
                            t.text.size(), t.text.substr(0, 1500).c_str());
                CHECK(t.ok);
                CHECK(t.text.find("NumberElements {") != std::string::npos);
            }
        }
        std::printf("      %zu bundles, %zu failed, %zu odd keys, %zu cut at a bound; slowest %s %.1f ms%s%s\n", bundles, failed, odd, truncated,
                    worst_name.c_str(), worst, first_error.empty() ? "" : "; first failure: ", first_error.c_str());
        std::printf("      %zu bundles with local keys, %zu mixing local and pooled keys\n", local, mixed);
        CHECK_EQ(failed, size_t(0));
        CHECK_EQ(odd, size_t(0));
    }
}

CM_TEST(web_formats_dat, chromium_pack_text_kinds_match_the_measured_resources) {
    Gw2Dat& dat = web_dat();
    if (!web_entries(dat).pack_measured) SKIP("resource ids are specific to the 2026-12-20 archive");
    if (!web::brotli_available()) SKIP("pack text needs the Brotli decoder");

    using K = web::PakKind;
    auto check_pack = [&](uint32_t base, const std::map<uint16_t, K>& expected) {
        const auto d = entry(dat, base);
        auto pak = web::read_pak(d.data(), d.size());
        CHECK(pak.ok);
        if (!pak.ok) return;
        web::classify_pak(pak, d.data(), d.size());
        std::map<uint16_t, K> actual;
        for (const auto& resource : pak.entries) actual.emplace(resource.id, resource.kind);
        for (const auto& [id, kind] : expected) {
            const auto it = actual.find(id);
            if (it == actual.end() || it->second != kind)
                std::fprintf(stderr, "    pack %u id %u: expected %s, got %s\n", base, unsigned(id),
                             web::pak_kind_label(kind), it == actual.end() ? "missing" : web::pak_kind_label(it->second));
            CHECK(it != actual.end() && it->second == kind);
        }
    };
    check_pack(2798, {{1096, K::Plain}, {5564, K::Plain}, {27586, K::Plain},
                      {5418, K::Html}, {6518, K::Html}, {24559, K::Plain}});
    check_pack(2809, {{37740, K::JavaScript}, {37726, K::JavaScript},
                      {27835, K::Plain}, {37729, K::Plain},
                      {36453, K::Css}, {18298, K::Css},
                      {12598, K::Json}, {19101, K::Json},
                      {31445, K::Css}, {31458, K::Css}, {37803, K::Documentation}});
}

CM_TEST(web_formats_dat, resource_packs_list_and_classify_every_resource) {
    Gw2Dat& dat = web_dat();
    const WebEntries& e = web_entries(dat);
    const auto it = e.bases.find("pak");
    CHECK(it != e.bases.end() && !it->second.empty());
    if (it == e.bases.end()) return;
    size_t avifs = 0, with_alpha = 0;
    std::printf("    brotli: %s\n", web::brotli_status().c_str());
    for (uint32_t base : it->second) {
        const std::vector<uint8_t> d = entry(dat, base);
        const auto t0 = std::chrono::steady_clock::now();
        web::PakFile p = web::read_pak(d.data(), d.size());
        CHECK(p.ok);
        if (!p.ok) continue;
        const double read_ms = ms_since(t0);
        const auto t1 = std::chrono::steady_clock::now();
        web::classify_pak(p, d.data(), d.size());
        const double classify_ms = ms_since(t1);
        std::map<std::string, size_t> kinds;
        size_t gz = 0, br = 0, notes = 0, failed = 0;
        for (size_t i = 0; i < p.entries.size(); ++i) {
            const auto& x = p.entries[i];
            if (x.kind == web::PakKind::Avif && x.alias_of < 0) {
                const auto u = web::pak_resource(p, d.data(), d.size(), i);
                CHECK(u.ok);
                const auto image = castlemist::img::decode(u.bytes.data(), u.bytes.size(), 8192);
                CHECK(image.has_value());
                if (image) {
                    CHECK_EQ(image->format, std::string("AVIF"));
                    CHECK_EQ(image->rgba.size(), size_t(image->width) * image->height * 4);
                    CHECK(image->width && image->height);
                    ++avifs;
                    if (image->hasAlpha) ++with_alpha;
                }
            }
            ++kinds[web::pak_kind_label(x.kind)];
            if (x.alias_of >= 0) continue;
            if (x.packing == web::Packing::Gzip) ++gz;
            if (x.packing == web::Packing::Brotli) ++br;
            if (!x.note.empty()) ++notes;
            if (x.packing != web::Packing::None && !x.note.empty() && x.note.find("unpack") != std::string::npos) ++failed;
        }
        std::printf("    base %u: v%u %s, %zu resources + %zu aliases (%zu gzip, %zu brotli), read %.1f ms, classified %.0f ms\n",
                    base, p.version, web::pak_encoding_label(p.encoding).c_str(), p.resources, p.aliases, gz, br, read_ms,
                    classify_ms);
        std::string line = "     ";
        for (const auto& [k, c] : kinds) line += " " + k + " " + std::to_string(c);
        std::printf("%s\n", line.c_str());
        for (const web::PakEntry& x : p.entries)
            if (!x.note.empty() && x.alias_of < 0 && x.note != "empty")
                std::printf("      id %u: %s\n", x.id, x.note.c_str());
        // Gzip always unpacks; brotli when the decoder is there.
        CHECK_EQ(failed, size_t(0));
        if (!web::brotli_available() && br > 0) std::printf("      (brotli resources stay binary: no decoder)\n");
    }
    std::printf("    Decoded %zu AVIF resources, %zu with alpha\n", avifs, with_alpha);
    if (e.pack_measured && web::brotli_available()) {
        CHECK_EQ(avifs, size_t(47));
        CHECK_EQ(with_alpha, size_t(19));
    }
    if (e.measured) {
        // The big pack (2026-12-16): 1,941 resources and 14 aliases.
        bool found = false;
        for (uint32_t base : it->second) {
            const std::vector<uint8_t> d = entry(dat, base);
            const web::PakFile p = web::read_pak(d.data(), d.size());
            if (p.ok && p.resources == 1941) {
                found = true;
                CHECK_EQ(p.aliases, size_t(14));
            }
        }
        CHECK(found);
    }
}

CM_TEST(web_formats_dat, v8_snapshots_check_their_checksums_and_sections) {
    Gw2Dat& dat = web_dat();
    const WebEntries& e = web_entries(dat);
    const auto it = e.bases.find("v8");
    CHECK(it != e.bases.end() && !it->second.empty());
    if (it == e.bases.end()) return;
    for (uint32_t base : it->second) {
        const std::vector<uint8_t> d = entry(dat, base);
        const web::V8Snapshot s = web::read_v8_snapshot(d.data(), d.size());
        CHECK(s.ok);
        CHECK(s.checksum_ok);
        CHECK_EQ(s.sections.size(), size_t(s.contexts + 3));
        std::printf("    base %u: V8 %s (Chromium %d), %u contexts, rehashable %d, checksum 0x%08x %s, magic 0x%08x\n", base,
                    s.version.c_str(), s.chromium, s.contexts, int(s.rehashable), s.checksum,
                    s.checksum_ok ? "matches" : "DOES NOT MATCH", s.magic);
        for (const web::V8Section& sec : s.sections) std::printf("      %-16s at %8u, %8u bytes\n", sec.name.c_str(), sec.offset, sec.size);
        if (e.measured) CHECK_EQ(s.version, std::string("10.3.174.18"));
    }
}

CM_TEST(web_formats_dat, flash_movies_read_their_headers_and_code) {
    Gw2Dat& dat = web_dat();
    const WebEntries& e = web_entries(dat);
    const auto it = e.bases.find("swf");
    CHECK(it != e.bases.end() && !it->second.empty());
    if (it == e.bases.end()) return;
    for (uint32_t base : it->second) {
        const std::vector<uint8_t> d = entry(dat, base);
        const web::SwfMovie m = web::read_swf(d.data(), d.size());
        if (!m.ok) std::printf("    base %u: %zu bytes stored, did not read: %s\n", base, d.size(), m.error.c_str());
        CHECK(m.ok);
        CHECK(m.tags_complete);
        std::string classes;
        for (const std::string& c : m.symbol_classes) classes += " " + c;
        std::printf("    base %u: SWF %d %c, %u bytes unpacked, stage %d x %d, %.2f fps, %u frames, %zu tags, "
                    "%zu shapes, %zu placed in frame 1, %zu ABC strings, classes:%s\n",
                    base, int(m.version), m.compression, m.file_length, (m.xmax - m.xmin) / 20, (m.ymax - m.ymin) / 20,
                    m.frame_rate, unsigned(m.frames), m.tags.size(), m.shapes, m.first_frame_placements,
                    m.abc_strings.size(), classes.c_str());
        if (e.measured) {
            CHECK_EQ(int(m.version), 14);
            CHECK_EQ((m.xmax - m.xmin) / 20, 500);
            CHECK_EQ(m.shapes, size_t(0));
        }
    }
}
