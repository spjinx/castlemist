/// @file
/// @brief Real-data checks for the shell's composite data viewer
///        (castlemist/ui/shell_composite.h).
///
/// Finds the Composite through the index (the packfile with a "comp" v19 chunk), so it
/// needs GW2_TEST_INDEX_DB as well as Gw2.dat, and skips without them. It reads the
/// file through the viewer's own session, builds every view of every race, checks
/// that every file id the file names is in the archive, and draws one part of each
/// slot of each race through the archive source. It prints what it finds; the checks
/// are what must hold in any archive revision.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/ui/shell_composite.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace db = castlemist::db;
namespace gw2 = castlemist::test::gw2;
namespace cmp = castlemist::composite;
using namespace castlemist::ui::shell;

namespace {

Gw2Dat& shared_dat() {
    static Gw2Dat dat;
    static int state = 0;  // 0 untried, 1 open, 2 absent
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

struct TestIndex {
    explicit TestIndex(Gw2Dat& dat) {
        const char* idx = std::getenv("GW2_TEST_INDEX_DB");
        if (!idx || !*idx) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB");
        std::string err;
        const std::string s(idx);
        if (!db::open(std::wstring(s.begin(), s.end()), err)) SKIP_NO_DATA("GW2_TEST_INDEX_DB did not open: " + err);
        db::bind_archive(db::archive_identity_of(dat).to_string());
        std::string why;
        if (!db::usable_for_archive(&why)) {
            close();
            castlemist::test::fail(__FILE__, __LINE__, "GW2_TEST_INDEX_DB is not for this Gw2.dat: " + why);
        }
    }
    ~TestIndex() { close(); }
    static void close() {
        db::close();
        db::bind_archive("");
    }
};

struct Loop {
    std::deque<std::function<void()>> q;
    std::mutex m;
    void post(std::function<void()> f) {
        std::lock_guard<std::mutex> lock(m);
        q.push_back(std::move(f));
    }
    void run() {
        for (;;) {
            std::function<void()> f;
            {
                std::lock_guard<std::mutex> lock(m);
                if (q.empty()) return;
                f = std::move(q.front());
                q.pop_front();
            }
            f();
        }
    }
};

double ms_since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}

} // namespace

CM_TEST(shell_composite_dat, the_composite_reads_and_every_view_builds) {
    Gw2Dat& dat = shared_dat();
    CHECK(gw2::ensure_template());
    TestIndex index(dat);
    const std::vector<uint32_t> bases = db::packfiles_with_chunk("comp", 19);
    std::printf("[composite] %zu packfile(s) with a comp v19 chunk\n", bases.size());
    CHECK_EQ(bases.size(), size_t{1});
    if (bases.empty()) return;
    uint32_t row = 0;
    CHECK(mft_row_of_base_id(dat, bases[0], row));
    auto bytes = std::make_shared<const std::vector<uint8_t>>(gw2::row_bytes(dat, row));
    std::printf("[composite] base %u, %zu bytes decompressed\n", bases[0], bytes->size());

    // Through the viewer's own session and archive source.
    Loop loop;
    CompositeSession::Env env = composite_session_env(dat.file_info.file_path);
    env.post = [&loop](std::function<void()> f) { loop.post(std::move(f)); };
    CompositeSession session(env);
    auto t0 = std::chrono::steady_clock::now();
    session.open(bases[0], bytes);
    session.drain();
    loop.run();
    std::printf("[composite] parsed on the worker in %.0f ms\n", ms_since(t0));
    CHECK_EQ(session.state().error, std::string(""));
    CHECK(session.state().doc != nullptr);
    if (!session.state().doc) return;
    const CompositeDoc& doc = *session.state().doc;
    const cmp::Composite& comp = *doc.comp;
    std::printf("[composite] %s\n", composite_summary(doc).c_str());
    CHECK_EQ(comp.chunk_version, 19u);
    CHECK(comp.config_version > 0);
    CHECK(!comp.bone_scales.empty());

    const auto atlases = composite_atlases(comp);
    CHECK_EQ(atlases.size(), comp.blit_sets.size());
    for (size_t i = 0; i < atlases.size(); ++i) {
        size_t slotted = 0;
        for (size_t k = 0; k < comp.blit_sets[i].rects.size(); ++k) slotted += composite_rect_slot(comp.blit_sets[i], k) >= 0;
        std::printf("[composite] atlas %s: %s, %zu drawn, %zu in a slot\n", atlases[i].name.c_str(),
                    atlases[i].facts.c_str(), atlases[i].rects.size(), slotted);
        CHECK_EQ(atlases[i].rects.size(), comp.blit_sets[i].rects.size());
        // Every set's rectIndex reads as an offset table over all its rects (the
        // reading the overview shows as slot names): a revision where it does not is news.
        CHECK_EQ(slotted, comp.blit_sets[i].rects.size());
    }

    // Every view of every race builds, and every file id the file names is in the archive.
    const auto races = composite_race_rows(doc);
    CHECK_EQ(races.size(), comp.races.size());
    std::set<uint32_t> ids;
    size_t sections = 0, cells = 0, parts = 0, variants = 0, details = 0, unresolved_variant_parts = 0;
    for (size_t r = 0; r < comp.races.size(); ++r) {
        const cmp::CompositeRace& race = comp.races[r];
        std::printf("[composite] %-16s %s\n", races[r].name.c_str(), races[r].counts.c_str());
        const auto ov = composite_race_overview(doc, static_cast<int>(r));
        CHECK(!ov.empty());
        sections += ov.size();
        for (const OverviewSection& s : ov) {
            cells += s.cells.size();
            if (s.kind == SectionKind::Table) CHECK_EQ(s.cells.size() % s.columns.size(), size_t{0});
            for (const OverviewCell& c : s.cells) {
                if (c.kind == CellKind::File) ids.insert(c.value);
                if (c.kind == CellKind::Part) CHECK(c.value < doc.parts[r].size());
            }
        }
        CHECK_EQ(composite_part_filter(doc, static_cast<int>(r), "").size(), race.file_data_entries.size());
        parts += race.file_data_entries.size();
        size_t repeated = 0;
        for (const CompositePart& p : doc.parts[r]) repeated += !p.first;
        if (repeated) std::printf("[composite]   %zu entries repeat an earlier entry's name\n", repeated);
        for (const cmp::CompositeFileData& fd : race.file_data_entries)
            for (uint32_t id : {fd.mesh_base, fd.mesh_overlap, fd.texture_base, fd.texture_normal, fd.mask_cut,
                                fd.mask_dye[0], fd.mask_dye[1], fd.mask_dye[2], fd.mask_dye[3]})
                if (id) ids.insert(id);
        const auto vrows = composite_variant_rows(doc, static_cast<int>(r), "");
        CHECK_EQ(vrows.size(), race.variants.size());
        variants += vrows.size();
        for (const VariantRow& v : vrows) {
            const OverviewSection d = composite_variant_detail(doc, static_cast<int>(r), v.variant);
            ++details;
            for (size_t c = 0; c < d.cells.size(); c += d.columns.size())
                if (d.cells[c].tip.find("not a part") != std::string::npos) ++unresolved_variant_parts;
        }
    }
    std::printf("[composite] %zu races: %zu overview sections, %zu cells, %zu parts, %zu variants (%zu details)\n",
                comp.races.size(), sections, cells, parts, variants, details);
    std::printf("[composite] %zu variant components name no part of the race or the race it uses\n",
                unresolved_variant_parts);
    size_t missing = 0;
    for (uint32_t id : ids)
        if (get_by_base_id(dat, id) == 0) {
            if (missing < 20) std::printf("[composite]   file %u is not in the archive\n", id);
            ++missing;
        }
    std::printf("[composite] %zu distinct file ids named, %zu not in the archive\n", ids.size(), missing);
    CHECK_EQ(missing, size_t{0});

    // One part of each slot of each race, drawn through the archive.
    auto source = composite_dat_source(dat.file_info.file_path);
    size_t drawn = 0, mesh_failed = 0, tex_failed = 0, in_rect = 0;
    t0 = std::chrono::steady_clock::now();
    double slowest = 0;
    for (size_t r = 0; r < comp.races.size(); ++r) {
        std::map<unsigned, int> first;  // slot -> part
        for (size_t p = 0; p < doc.parts[r].size(); ++p) {
            const cmp::CompositeFileData& fd = *doc.parts[r][p].fd;
            if (fd.mesh_base && !first.count(fd.type)) first[fd.type] = static_cast<int>(p);
        }
        for (const auto& [slot, p] : first) {
            const cmp::CompositeFileData& fd = *doc.parts[r][static_cast<size_t>(p)].fd;
            const auto t1 = std::chrono::steady_clock::now();
            std::shared_ptr<ModelPreview> model = source->model(fd.mesh_base);
            ModelTextureCPU tex;
            const bool have_tex = fd.texture_base && source->texture(fd.texture_base, tex);
            const PartPreview pv = compose_part_preview(comp, fd, model.get(), have_tex ? &tex : nullptr, 256);
            slowest = std::max(slowest, ms_since(t1));
            ++drawn;
            if (!pv.mesh.valid()) {
                ++mesh_failed;
                const db::EntryInfo info = db::lookup(get_by_base_id(dat, fd.mesh_base));
                std::printf("[composite]   mesh %u: index type '%s', container '%s', %lld bytes\n", fd.mesh_base,
                            info.type.c_str(), info.container.c_str(), static_cast<long long>(info.size_final));
                std::printf("[composite]   %s %s (slot %u): %s\n", comp.races[r].name.c_str(),
                            doc.parts[r][static_cast<size_t>(p)].name.c_str(), slot, pv.mesh_note.c_str());
            }
            if (fd.texture_base && !pv.texture.valid()) {
                ++tex_failed;
                std::printf("[composite]   %s %s (slot %u): %s\n", comp.races[r].name.c_str(),
                            doc.parts[r][static_cast<size_t>(p)].name.c_str(), slot, pv.texture_note.c_str());
            }
            in_rect += pv.atlas_rect >= 0;
        }
    }
    std::printf("[composite] drew %zu parts in %.0f ms (slowest %.0f ms): %zu meshes and %zu textures failed, "
                "%zu placed in an atlas rect\n",
                drawn, ms_since(t0), slowest, mesh_failed, tex_failed, in_rect);
    CHECK(drawn > 0);
    CHECK_EQ(mesh_failed, size_t{0});
    CHECK_EQ(tex_failed, size_t{0});

    // And one end to end through the session: the Warden Coat for SylvariFemale.
    int sylvari = -1;
    for (size_t r = 0; r < comp.races.size(); ++r)
        if (comp.races[r].name == "SylvariFemale") sylvari = static_cast<int>(r);
    CHECK(sylvari >= 0);
    const int coat = composite_part_of(doc, sylvari, 0x00000348C28A32A3ull);
    CHECK(coat >= 0);
    session.preview_part(sylvari, coat);
    session.drain();
    loop.run();
    CHECK(session.state().preview != nullptr);
    if (session.state().preview) {
        std::printf("[composite] Warden Coat: %s; %s\n", session.state().preview->mesh_note.c_str(),
                    session.state().preview->texture_note.c_str());
        CHECK(session.state().preview->mesh.valid());
        CHECK(session.state().preview->texture.valid());
        CHECK(session.state().preview->atlas_rect >= 0);
    }
}
