// The Game Content Portal viewer's rows and the content XML (castlemist/ui/shell_portal.h),
// the content map GUID directory (castlemist/format/content_map_guids.h), and the
// viewer registry's picks for prlt and cntc. Hand-made files, no archive.

#include "test_framework.h"

#include "castlemist/format/map_names.h"
#include "castlemist/format/content_map_guids.h"
#include "castlemist/format/content_schema.h"
#include "castlemist/ui/shell_portal.h"
#include "castlemist/ui/shell_viewers.h"
#include "portal_manifest_fixture.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <thread>
#include <algorithm>
#include <memory>
#include <set>

namespace {

namespace fmt = castlemist::format;
namespace sh = castlemist::ui::shell;
using namespace cm_test_portal;

fmt::PortalManifest sample_manifest() {
    Map a;
    a.guid[3] = 0x2b;
    Start s;
    s.token = 0xd2fa8d3f;
    s.pos[0] = -12810.4f, s.pos[1] = -19599.0f, s.pos[2] = -910.0f;
    s.radius = 150.0f;
    for (uint32_t i = 0; i < 567; ++i) s.models.push_back({1000 + i, 0, 0, 0});
    for (uint32_t i = 0; i < 89; ++i) s.models.push_back({5000 + i, 1, 0, 0x10});
    for (uint32_t i = 0; i < 12; ++i) s.models.push_back({9000 + i, 0, 0, 0});
    s.models.push_back({0, 0, 7, 0});   // a null file name, and a type other than 0
    a.starts.push_back(s);
    Redirector r;
    r.guid[0] = 9;
    r.token = 3;
    a.redirectors.push_back(r);
    Map b;
    b.guid[3] = 0x77;
    std::vector<uint8_t> bytes = Builder(8, 2).build({a, b});
    return fmt::read_portal_manifest(bytes);
}

/// The smallest cntc pack with a type table, file references, strings, two objects
/// (a map, type 45, and an item, type 35) and the map's GUID at offset 56.
struct CntcBuilder {
    std::vector<uint8_t> d;
    static constexpr size_t kChunk = 12, kBase = 28, kDesc = 32, kEnd = 32 + 11 * 12;
    void ensure(size_t n) {
        if (d.size() < n) d.resize(n, 0);
        const uint32_t len = static_cast<uint32_t>(d.size() - (kChunk + 8));
        std::memcpy(d.data() + kChunk + 4, &len, 4);
    }
    void u32(size_t at, uint32_t v) {
        ensure(at + 4);
        std::memcpy(d.data() + at, &v, 4);
    }
    void i64(size_t at, int64_t v) {
        ensure(at + 8);
        std::memcpy(d.data() + at, &v, 8);
    }
    void arr(int i, uint32_t count, size_t target) {
        const size_t p = kDesc + static_cast<size_t>(i) * 12;
        u32(p, count);
        i64(p + 4, static_cast<int64_t>(target) - static_cast<int64_t>(p + 4));
    }
    /// @p map_size: the map object's bytes; its type (+44) and name text (+360) when they fit.
    explicit CntcBuilder(uint32_t guid_at = 56, uint32_t map_size = 288, uint32_t map_type = 5, uint32_t name_text = 0) {
        d.assign(kEnd, 0);
        const uint8_t head[] = {'P', 'F', 5, 0, 0, 0, kChunk, 0, 'c', 'n', 't', 'c', 'M', 'a', 'i', 'n'};
        std::memcpy(d.data(), head, sizeof head);
        ensure(kEnd);
        // Type table: 46 rows of 17 bytes, every offset absent but the map's GUID.
        const size_t types = kEnd;
        ensure(types + 46 * 17);
        for (size_t t = 0; t < 46; ++t)
            for (int f = 0; f < 4; ++f) u32(types + t * 17 + static_cast<size_t>(f) * 4, 0xFFFFFFFFu);
        u32(types + 45 * 17, guid_at);
        u32(types + 45 * 17 + 4, 20);
        u32(types + 45 * 17 + 8, 40);
        arr(0, 46, types);
        // fileRefs: one, file 187544.
        const size_t refs = d.size();
        ensure(refs + 12);
        i64(refs, 8);
        const uint32_t id = 187544 + 0xFF00FF;
        uint32_t lo = id % 0xFF00, hi = id / 0xFF00;
        if (lo < 0x100) lo += 0xFF00, hi -= 1;
        d[refs + 8] = static_cast<uint8_t>(lo), d[refs + 9] = static_cast<uint8_t>(lo >> 8);
        d[refs + 10] = static_cast<uint8_t>(hi), d[refs + 11] = static_cast<uint8_t>(hi >> 8);
        arr(2, 1, refs);
        // Two index entries: the map at 0, the item after it.
        const size_t entries = d.size();
        ensure(entries + 32);
        u32(entries, 45);
        u32(entries + 4, 0);
        u32(entries + 8, 0);
        u32(entries + 12, 0xFFFFFFFFu);
        u32(entries + 16, 35);
        u32(entries + 20, map_size);
        u32(entries + 24, 1);
        u32(entries + 28, 0xFFFFFFFFu);
        arr(3, 2, entries);
        // Strings: "Lion's <Arch> & co".
        const size_t strings = d.size();
        const std::u16string s = u"Lion's <Arch> & co";
        ensure(strings + 8 + (s.size() + 1) * 2);
        i64(strings, 8);
        std::memcpy(d.data() + strings + 8, s.data(), s.size() * 2);
        arr(9, 1, strings);
        // Content: the map (uid 7, map id 50, GUID, file ref 0, codename 0), the item.
        const size_t content = d.size();
        ensure(content + map_size + 288);
        u32(content + 20, 7);
        u32(content + 40, 50);
        u32(content + 44, map_type);
        if (map_size >= 364) u32(content + 360, name_text);
        for (int k = 0; k < 16; ++k) d[content + 56 + static_cast<size_t>(k)] = static_cast<uint8_t>(0xA0 + k);
        u32(content + 104, 0);
        u32(content + 176, 0);
        u32(content + 272, 0xFFFFFFFFu);
        u32(content + map_size + 20, 9);
        u32(content + map_size + 40, 1234);
        arr(10, map_size + 288, content);
    }
};

/// The sample's kinds by file id, as the catalogue would say them.
std::string kind_of(uint32_t id) {
    if (!id) return "none";
    if (id >= 9000) return "skeleton";
    if (id >= 5000) return "animated";
    return "static";
}

} // namespace

CM_TEST(shell_portal, labels) {
    CHECK_EQ(sh::portal_number(0), std::string("0"));
    CHECK_EQ(sh::portal_number(999), std::string("999"));
    CHECK_EQ(sh::portal_number(12810), std::string("12,810"));
    CHECK_EQ(sh::portal_number(-1234567), std::string("-1,234,567"));
    const float p[3] = {-12810.4f, -19599.0f, -910.6f};
    CHECK_EQ(sh::portal_position(p), std::string("-12,810, -19,599, -911"));
    CHECK_EQ(sh::portal_token(0xd2fa8d3f), std::string("0xd2fa8d3f"));
    CHECK_EQ(sh::portal_token(7), std::string("0x00000007"));
}

CM_TEST(shell_portal, map_rows_filter_and_summary) {
    const fmt::PortalManifest m = sample_manifest();
    CHECK(m.ok);
    auto rows = sh::portal_map_rows(m, "");
    CHECK_EQ(rows.size(), size_t{2});
    CHECK_EQ(rows[0].sub, std::string("1 start · 669 models"));
    CHECK_EQ(rows[1].sub, std::string("0 starts · 0 models"));
    CHECK_EQ(sh::portal_summary(m, 2), std::string("2 maps · 1 start point · 669 models"));
    // By GUID text, case ignored, and by codename.
    rows = sh::portal_map_rows(m, "{2B000000");
    CHECK_EQ(rows.size(), size_t{1});
    CHECK_EQ(rows[0].map, 0);
    rows = sh::portal_map_rows(m, "arch", [](int i) { return i == 1 ? std::string("Lion's Arch") : std::string(); });
    CHECK_EQ(rows.size(), size_t{1});
    CHECK_EQ(rows[0].map, 1);
    CHECK_EQ(rows[0].codename, std::string("Lion's Arch"));
    CHECK_EQ(sh::portal_summary(m, 1), std::string("1 of 2 maps"));
}

CM_TEST(shell_portal, start_rows_count_each_kind) {
    const fmt::PortalManifest m = sample_manifest();
    CHECK(sh::portal_start_rows(m.maps[0])[0].statics.empty());   // no classifier, no chips
    const auto starts = sh::portal_start_rows(m.maps[0], kind_of);
    CHECK_EQ(starts.size(), size_t{1});
    CHECK_EQ(starts[0].token, std::string("0xd2fa8d3f"));
    CHECK_EQ(starts[0].position, std::string("-12,810, -19,599, -910"));
    CHECK_EQ(starts[0].radius, std::string("150"));
    CHECK_EQ(starts[0].total, std::string("669"));
    CHECK_EQ(starts[0].statics, std::string("567 static"));
    CHECK_EQ(starts[0].animated, std::string("89 animated"));
    CHECK_EQ(starts[0].skeleton, std::string("12 skeleton"));
    CHECK_EQ(starts[0].other, std::string("1 other"));
    CHECK(sh::portal_start_rows(m.maps[1]).empty());
    const auto red = sh::portal_redirector_rows(m, m.maps[0]);
    CHECK_EQ(red.size(), size_t{1});
    CHECK_EQ(red[0].token, std::string("0x00000003"));
    CHECK(red[0].target.find("{00000009-") == 0);
}

CM_TEST(shell_portal, model_rows_kind_filter_names_and_links) {
    const fmt::PortalManifest m = sample_manifest();
    const fmt::PortalStart& s = m.maps[0].starts[0];
    sh::PortalModelOptions o;
    auto rows = sh::portal_model_rows(s, o);
    CHECK_EQ(rows.size(), size_t{669});
    CHECK(rows[0].kind.empty());   // no classifier
    o.kind_of = kind_of;
    rows = sh::portal_model_rows(s, o);
    CHECK_EQ(rows[0].id, std::string("1000"));
    CHECK_EQ(rows[0].kind, std::string("static"));
    CHECK(rows[0].flags.empty());
    CHECK(rows[0].type.empty());
    CHECK(rows[0].link);
    CHECK_EQ(rows[567].kind, std::string("animated"));
    CHECK_EQ(rows[567].flags, std::string("1"));
    CHECK_EQ(rows[567].permutation, std::string("0x10"));
    CHECK_EQ(rows[668].id, std::string("none"));
    CHECK_EQ(rows[668].kind, std::string("none"));
    CHECK_EQ(rows[668].type, std::string("7"));
    CHECK(!rows[668].link);   // a null file name opens nothing
    o.kind = "skeleton";
    CHECK_EQ(sh::portal_model_rows(s, o).size(), size_t{12});
    o.kind = "other";
    CHECK_EQ(sh::portal_model_rows(s, o).size(), size_t{1});
    o.kind.clear();
    o.filter = "ANIMATED";   // the kind, case ignored
    CHECK_EQ(sh::portal_model_rows(s, o).size(), size_t{89});
    o.filter = "Tree";
    o.name = [](uint32_t id) { return id == 1003 ? std::string("Big tree") : std::string(); };
    rows = sh::portal_model_rows(s, o);
    CHECK_EQ(rows.size(), size_t{1});
    CHECK_EQ(rows[0].file_id, 1003u);
    CHECK_EQ(rows[0].name, std::string("Big tree"));
    o.filter.clear();
    o.name = nullptr;
    o.present = [](uint32_t id) { return id != 1000; };
    rows = sh::portal_model_rows(s, o);
    CHECK(!rows[0].link);
    CHECK(rows[1].link);
}

CM_TEST(shell_portal, content_directory_finds_a_map_by_guid) {
    CntcBuilder b;
    CHECK(castlemist::cschema::parse_content_pack(b.d).has_value());
    fmt::ContentMapDirectory dir;
    dir.add_pack(b.d);
    dir.add_pack(std::vector<uint8_t>{1, 2, 3});   // not a pack: skipped
    dir.finish();
    CHECK_EQ(dir.packs_read(), size_t{1});
    CHECK_EQ(dir.packs_skipped(), size_t{1});
    CHECK_EQ(dir.note(), std::string());
    CHECK_EQ(dir.maps().size(), size_t{1});
    fmt::ContentGuid g{};
    for (int k = 0; k < 16; ++k) g[static_cast<size_t>(k)] = static_cast<uint8_t>(0xA0 + k);
    const fmt::ContentMapRef* r = dir.find(g);
    CHECK(r != nullptr);
    if (r) {
        CHECK_EQ(r->map_file_id, 187544u);
        CHECK_EQ(r->uid, 7u);
        CHECK_EQ(r->data_id, 50u);
        CHECK_EQ(r->codename, std::string("Lion's <Arch> & co"));
    }
    g[0] = 0;
    CHECK(dir.find(g) == nullptr);
}

CM_TEST(shell_portal, content_directory_reads_a_maps_type_and_name_text) {
    const auto read = [](uint32_t map_size, uint32_t text) {
        CntcBuilder b(56, map_size, 16, text);
        auto dir = std::make_unique<fmt::ContentMapDirectory>();
        dir->add_pack(b.d);
        dir->finish();
        return dir;
    };
    const auto whole = read(368, 18856);
    CHECK_EQ(whole->maps().size(), size_t{1});
    CHECK_EQ(whole->maps().at(0).type, 16u);
    CHECK_EQ(whole->maps().at(0).name_text, 18856u);
    CHECK_EQ(read(364, 18856)->maps().at(0).name_text, 18856u);   // the field ends the object
    // Too short for the field: no name, and not the next object's bytes.
    for (uint32_t size : {360u, 288u}) {
        const auto cut = read(size, 18856);
        CHECK_EQ(cut->maps().size(), size_t{1});
        CHECK_EQ(cut->maps().at(0).type, 16u);
        CHECK_EQ(cut->maps().at(0).name_text, 0u);
    }

    // The name itself: text 18856 (Lion's Arch) as the first text of the second file.
    fmt::TextManifest texts;
    texts.per_file = 18856;
    texts.languages = {{1000, 1001}, {}};
    const auto text_file = [](uint32_t file) {
        std::vector<uint8_t> f;
        if (file != 1001) return f;
        const std::u16string s = u"Lion's Arch";
        const uint16_t size = static_cast<uint16_t>(6 + (s.size() + 1) * 2);
        f = {'s', 't', 'r', 's', static_cast<uint8_t>(size), static_cast<uint8_t>(size >> 8), 0, 0, 16, 0};   // raw UTF-16
        for (char16_t c : s) f.push_back(static_cast<uint8_t>(c)), f.push_back(static_cast<uint8_t>(c >> 8));
        f.insert(f.end(), 2, 0);
        return f;
    };
    std::string why;
    const fmt::MapNames names = fmt::name_maps(*whole, texts, 0, text_file, &why);
    CHECK_EQ(names.maps().size(), size_t{1});
    CHECK_EQ(names.file_name(187544), std::string("Lion's Arch"));
    CHECK_EQ(names.by_id(50) ? names.by_id(50)->type : 0u, 16u);
    CHECK(why.empty());
    CHECK(fmt::name_maps(*whole, texts, 1, text_file, &why).empty());   // a language without files
    CHECK(!why.empty());
    // A patch moved the field: no names at all, never wrong ones.
    why.clear();
    CHECK(fmt::name_maps(*read(368, 18857), texts, 0, text_file, &why).empty());
    CHECK(why.find("changed") != std::string::npos);
    why.clear();
    CHECK(fmt::name_maps(*read(288, 0), texts, 0, text_file, &why).empty());
    CHECK(why.find("changed") != std::string::npos);
}

// The GUID offset comes from the pack: one past the object's end, or one so large that
// offset + 16 wraps in 32 bits, must not be read; the object is left out, not keyed by
// a zero GUID.
CM_TEST(shell_portal, content_directory_skips_a_guid_past_the_object) {
    for (const uint32_t at : {0xFFFFFFF8u, 0xFFFFFFF0u, 0x7FFFFFFFu, 280u, 273u}) {
        CntcBuilder b(at);
        CHECK(castlemist::cschema::parse_content_pack(b.d).has_value());
        fmt::ContentMapDirectory dir;
        dir.add_pack(b.d);
        dir.finish();
        CHECK_EQ(dir.packs_read(), size_t{1});
        CHECK_EQ(dir.unreadable(), size_t{1});
        CHECK(dir.maps().empty());
        CHECK(dir.find(fmt::ContentGuid{}) == nullptr);
        CHECK(!dir.note().empty());
    }
    // The last 16 bytes of the 288-byte object still read.
    CntcBuilder b(272);
    fmt::ContentMapDirectory dir;
    dir.add_pack(b.d);
    dir.finish();
    CHECK_EQ(dir.unreadable(), size_t{0});
    CHECK_EQ(dir.maps().size(), size_t{1});
}

// A map object too short for a field has none: not fileRef 0 or string 0, which the
// reads past its end would otherwise give.
CM_TEST(shell_portal, map_fields_past_the_object_are_absent) {
    castlemist::cschema::ContentPack pack;
    pack.strings = {L"first"};
    pack.file_refs = {187544};
    std::vector<uint8_t> bytes(176, 0);   // ends where the codename index starts
    castlemist::cschema::ContentObject o;
    o.type = 45;
    o.bytes = bytes;
    castlemist::cschema::MapFields f = castlemist::cschema::decode_map_fields(o, pack);
    CHECK_EQ(f.map_data_file_ref_index, 0u);   // +104 is inside: stored 0
    CHECK(f.codename.empty());
    CHECK(f.region.empty());
    bytes.resize(100);
    o.bytes = bytes;
    f = castlemist::cschema::decode_map_fields(o, pack);
    CHECK_EQ(f.map_data_file_ref_index, UINT32_MAX);
    bytes.assign(180, 0);   // the codename index is there: string 0
    o.bytes = bytes;
    CHECK(castlemist::cschema::decode_map_fields(o, pack).codename == L"first");
}

CM_TEST(shell_portal, content_xml_has_every_table_and_escapes) {
    CntcBuilder b;
    std::vector<ContentObject> objects(2);
    objects[0].type = 45;
    objects[0].id = 7;
    objects[0].data_id = 50;
    objects[0].name = "vl8Av.4gynM";
    objects[0].assets = {187544};
    objects[1].type = 35;
    objects[1].id = 9;
    objects[1].labels = {"A < B"};
    const std::wstring x = sh::content_xml(b.d, objects, 1282830);
    CHECK(x.find(L"<?xml") == 0);
    CHECK(x.find(L"<contentPack fileId=\"1282830\" objects=\"2\"") != std::wstring::npos);
    CHECK(x.find(L"<typeInfos count=\"46\">") != std::wstring::npos);
    CHECK(x.find(L"guidOffset=\"56\"") != std::wstring::npos);
    CHECK(x.find(L"<fileRef index=\"0\" fileId=\"187544\"/>") != std::wstring::npos);
    CHECK(x.find(L"<entry index=\"0\" type=\"45\"") != std::wstring::npos);
    CHECK(x.find(L"namespaceIndex=\"1\" rootIndex=\"none\"") != std::wstring::npos);
    CHECK(x.find(L"<string index=\"0\">Lion&apos;s") == std::wstring::npos);   // ' needs no escape
    CHECK(x.find(L"<string index=\"0\">Lion's &lt;Arch&gt; &amp; co</string>") != std::wstring::npos);
    CHECK(x.find(L"name=\"vl8Av.4gynM\"") != std::wstring::npos);
    CHECK(x.find(L"<asset fileId=\"187544\"/>") != std::wstring::npos);
    CHECK(x.find(L"<label>A &lt; B</label>") != std::wstring::npos);
    CHECK(x.find(L"</contentPack>") != std::wstring::npos);
    // A cap cuts the text and says so; not a pack gives nothing.
    const std::wstring cut = sh::content_xml(b.d, objects, 1, 300);
    CHECK(cut.size() < 600);
    CHECK(cut.find(L"left out") != std::wstring::npos);
    CHECK(sh::content_xml(std::vector<uint8_t>{1, 2}, objects, 1).empty());
}

CM_TEST(shell_portal, viewer_registry_picks_portal_and_content_xml) {
    sh::EntryFacts f;
    f.loaded = true;
    f.kind = PreviewKind::Text;
    f.portal = true;
    CHECK_EQ(std::string(sh::pick_viewer(f).id), std::string("portal"));
    CHECK(sh::pick_viewer(f).host == sh::ViewerHost::SlintCard);
    sh::EntryFacts c;
    c.loaded = true;
    c.kind = PreviewKind::Content;
    CHECK_EQ(std::string(sh::pick_viewer(c).id), std::string("content"));
    const auto& acts = sh::pick_viewer(c).actions;
    CHECK(std::find(acts.begin(), acts.end(), "view.content-xml") != acts.end());
    c.content_xml = true;
    CHECK_EQ(std::string(sh::pick_viewer(c).id), std::string("content.xml"));
    const auto& xacts = sh::pick_viewer(c).actions;
    CHECK(std::find(xacts.begin(), xacts.end(), "view.content-browser") != xacts.end());
    CHECK(std::find(xacts.begin(), xacts.end(), "shell.save-content-xml") != xacts.end());
    // The XML flag alone does not take a text entry.
    c.kind = PreviewKind::Text;
    c.text_view = true;
    CHECK_EQ(std::string(sh::pick_viewer(c).id), std::string("text.view"));
}

namespace {

/// A content database that never ends on its own: it reads "packs" until told to stop.
struct EndlessSource final : sh::PortalSource {
    std::shared_ptr<std::atomic<int>> packs = std::make_shared<std::atomic<int>>(0);
    bool content_packs(const std::function<void(const std::vector<uint8_t>&)>&, const std::function<void(size_t, size_t)>& progress,
                       const std::function<bool()>& stop) override {
        for (size_t i = 0;; ++i) {
            if (stop && stop()) return false;
            ++*packs;
            if (progress) progress(i + 1, 1000000);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
};

} // namespace

// Switching archives while the map list is read: cancel() returns at once, the worker
// stops at its next pack, nothing is posted after, and destroying the session then
// does not wait.
CM_TEST(shell_portal, session_cancel_stops_the_map_scan_without_waiting) {
    auto posted = std::make_shared<std::vector<std::function<void()>>>();
    auto lock = std::make_shared<std::mutex>();
    sh::PortalSession::Env env;
    env.post = [posted, lock](std::function<void()> f) {
        std::lock_guard<std::mutex> l(*lock);
        posted->push_back(std::move(f));
    };
    int changed = 0;
    env.changed = [&] { ++changed; };
    auto session = std::make_unique<sh::PortalSession>(std::move(env));
    auto src = std::make_unique<EndlessSource>();
    const auto packs = src->packs;
    session->load_maps(std::move(src));
    CHECK(session->state().maps_loading);
    const auto t0 = std::chrono::steady_clock::now();
    while (*packs < 3 && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(10))
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(*packs >= 3);
    const auto c0 = std::chrono::steady_clock::now();
    session->cancel();
    CHECK(std::chrono::steady_clock::now() - c0 < std::chrono::milliseconds(50));
    const auto w0 = std::chrono::steady_clock::now();
    while (!session->finished() && std::chrono::steady_clock::now() - w0 < std::chrono::seconds(10))
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(session->finished());
    const int read = *packs;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK_EQ(*packs, read);   // no pack after the stop
    const auto d0 = std::chrono::steady_clock::now();
    session.reset();
    CHECK(std::chrono::steady_clock::now() - d0 < std::chrono::milliseconds(50));
    // The progress posts queued before the cancel run as no-ops: the session is gone.
    std::vector<std::function<void()>> queue;
    {
        std::lock_guard<std::mutex> l(*lock);
        queue.swap(*posted);
    }
    for (auto& f : queue) f();
    CHECK_EQ(changed, 0);
}

// Save XML builds its file as UTF-8 in one pass: the same text as the view's, a cap that
// refuses (no partial file), a stop flag, and nothing for a file that is not a pack.
CM_TEST(shell_portal, content_xml_utf8_matches_the_view_and_refuses_when_cut) {
    CntcBuilder b;
    std::vector<ContentObject> objects(1);
    objects[0].type = 45;
    objects[0].id = 7;
    objects[0].name = "Lion\xE2\x80\x99s \xF0\x9F\xA6\x81";   // ’ and a 4-byte character
    const std::wstring wide = sh::content_xml(b.d, objects, 5);
    const sh::ContentXmlFile f = sh::content_xml_utf8(b.d, objects, 5);
    CHECK(f.ok);
    CHECK(!f.cut);
    CHECK(!f.stopped);
    CHECK(f.utf8.find("<?xml") == 0);
    CHECK(f.utf8.find("name=\"Lion\xE2\x80\x99s \xF0\x9F\xA6\x81\"") != std::string::npos);
    CHECK(f.utf8.size() >= wide.size());
    CHECK(f.utf8.find("</contentPack>") != std::string::npos);
    const sh::ContentXmlFile cut = sh::content_xml_utf8(b.d, objects, 5, 300);
    CHECK(cut.ok);
    CHECK(cut.cut);
    CHECK(cut.utf8.empty());
    std::atomic<bool> stop{true};
    const sh::ContentXmlFile stopped = sh::content_xml_utf8(b.d, objects, 5, sh::kContentXmlFileBytes, &stop);
    CHECK(stopped.stopped);
    CHECK(stopped.utf8.empty());
    const sh::ContentXmlFile bad = sh::content_xml_utf8(std::vector<uint8_t>{1, 2, 3}, objects, 5);
    CHECK(!bad.ok);
    CHECK(bad.utf8.empty());
}

// The placeholder map (file 184799, "Dummy") is known; another map is not.
CM_TEST(shell_portal, placeholder_map_is_known) {
    fmt::ContentMapRef r;
    r.map_file_id = fmt::kContentPlaceholderMapFile;
    CHECK(fmt::content_map_placeholder(r));
    r.map_file_id = 187544;
    CHECK(!fmt::content_map_placeholder(r));
    r.codename = "Dummy";
    CHECK(fmt::content_map_placeholder(r));
    r.codename = "Lion's Arch";
    CHECK(!fmt::content_map_placeholder(r));
    // Only a spot off the placeholder's square is unavailable; any spot of another map is fine.
    const float off[3] = {-3719, -8765, -400}, on[3] = {100, -3072, 0}, nan3[3] = {std::nanf(""), 0, 0};
    CHECK(!fmt::content_map_spot_unavailable(r, off));
    r.map_file_id = fmt::kContentPlaceholderMapFile;
    CHECK(fmt::content_map_spot_unavailable(r, off));
    CHECK(!fmt::content_map_spot_unavailable(r, on));
    CHECK(fmt::content_map_spot_unavailable(r, nan3));
}
