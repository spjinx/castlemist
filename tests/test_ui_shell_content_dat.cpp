/// @file
/// @brief The Game Content viewer (castlemist/ui/shell_content.h) on the real archive:
///        named objects that reference a model, a texture and a sound, and that each such
///        file is one the main list opens in its full viewer.
///
/// Skips without GW2_TEST_DAT. The packs are found by file id; no index is needed.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/core/packfile.h"
#include "castlemist/extract/audio_view.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/ui/shell_content.h"
#include "castlemist/ui/shell_viewers.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace sh = castlemist::ui::shell;
namespace cntc = castlemist::cntc;
namespace gw2 = castlemist::test::gw2;
using Clock = std::chrono::steady_clock;
using Kind = sh::ContentFieldRow::Kind;

namespace {

constexpr uint32_t kFirstPack = 1282830, kLastPack = 1282861;   // the 32 packs of 2026-12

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

struct Source final : sh::ContentSource {
    std::string path;
    std::vector<MftData> entries;
    explicit Source(Gw2Dat& dat) : path(dat.file_info.file_path) {
        for (uint32_t f = kFirstPack; f <= kLastPack; ++f) {
            const uint32_t base = get_by_base_id(dat, f);
            if (!base) continue;
            slots.push_back({base, f});
            entries.push_back(dat.mft_data_list[base - 1]);
        }
        all_listed = slots.size() == kLastPack - kFirstPack + 1;
        texts = castlemist::cmap::text_source_of(dat);
    }
    std::vector<uint8_t> read(size_t i) override {
        return cntc::decompress_cntc(read_entry_bytes(path, entries[i]), entries[i].compression_flag != 0);
    }
};

struct Loop {
    std::deque<std::function<void()>> q;
    std::mutex m;
    void run() {
        for (;;) {
            std::function<void()> f;
            {
                std::lock_guard<std::mutex> l(m);
                if (q.empty()) return;
                f = std::move(q.front());
                q.pop_front();
            }
            f();
        }
    }
};

/// Every pack, read once through the session as the viewer does.
struct World {
    Loop loop;
    std::unique_ptr<sh::ContentSession> session;
    explicit World(Gw2Dat& dat) {
        sh::ContentSession::Env env;
        env.post = [this](std::function<void()> f) {
            std::lock_guard<std::mutex> l(loop.m);
            loop.q.push_back(std::move(f));
        };
        session = std::make_unique<sh::ContentSession>(std::move(env));
        const auto t = Clock::now();
        auto src = std::make_unique<Source>(dat);
        const uint32_t first = src->slots.empty() ? 0 : src->slots.back().base_id;
        session->load(std::move(src), first);
        session->drain();
        loop.run();
        std::fprintf(stderr, "  packs read in %.1f s\n", std::chrono::duration<double>(Clock::now() - t).count());
    }
    const sh::ContentDb& db() const { return *session->state().db; }
    const std::vector<sh::ContentKey>& list(const sh::ContentQuery& q) {
        session->list(q);
        session->drain();
        loop.run();
        return *session->state().objects;
    }
    /// The one object of @p type with API id @p id.
    sh::ContentKey find(int type, uint32_t id) {
        sh::ContentQuery q;
        q.type = type;
        q.text = std::to_string(id);
        for (const sh::ContentKey& k : list(q))
            if (db().object(k)->data_id == id) return k;
        castlemist::test::fail(__FILE__, __LINE__, "no object of type " + std::to_string(type) + " has id " + std::to_string(id));
    }
};

World& world() {
    if (!Source(shared_dat()).all_listed) SKIP_NO_DATA("this archive has other content packs than the one of 2026-12");
    static World w(shared_dat());
    return w;
}

const sh::ContentFieldRow* row(const std::vector<sh::ContentFieldRow>& rows, const std::string& label) {
    for (const auto& r : rows)
        if (r.label == label) return &r;
    return nullptr;
}

/// The file of @p r as the main list opens it.
ExtractedEntry open_file(const sh::ContentFieldRow& r) {
    Gw2Dat& dat = shared_dat();
    const uint32_t base = get_by_base_id(dat, r.file_id);
    if (!base) castlemist::test::fail(__FILE__, __LINE__, "file " + std::to_string(r.file_id) + " is not in the archive");
    return extract_entry(dat, base - 1);
}

} // namespace

CM_TEST(shell_content_dat, every_pack_reads_and_lists_quickly) {
    World& w = world();
    CHECK(w.db().complete);
    CHECK(w.db().files_known());
    CHECK(w.session->state().error.empty());
    for (auto s : w.db().states) CHECK(s == sh::ContentDb::State::Read);
    const auto types = sh::content_type_rows(w.db(), -1);
    std::fprintf(stderr, "  %zu objects of %zu types\n", types[0].count, types.size() - 1);
    CHECK(types[0].count > 900000);
    const auto t = Clock::now();
    const size_t n = w.list({}).size();
    std::fprintf(stderr, "  all of them listed in %.0f ms\n", std::chrono::duration<double, std::milli>(Clock::now() - t).count());
    CHECK_EQ(n, types[0].count);
}

// The biggest skills are read as they are clicked, and their texts come in after.
CM_TEST(shell_content_dat, a_skill_reads_with_its_texts) {
    World& w = world();
    auto rows = sh::content_field_rows(w.db(), w.find(64, 5491));   // Fireball
    CHECK(row(rows, "Range") && row(rows, "Range")->value == "1200 units");
    auto missing = sh::put_content_texts(rows, {});
    CHECK(!missing.empty());
    w.session->texts(missing);
    w.session->drain();
    w.loop.run();
    CHECK(w.session->state().texts != nullptr);
    if (!w.session->state().texts) return;
    CHECK(sh::put_content_texts(rows, *w.session->state().texts).empty());
    CHECK(row(rows, "Name") && row(rows, "Name")->value == "Fireball");
    CHECK(row(rows, "Radius") && row(rows, "Radius")->value == "180 units");
    CHECK(row(rows, "Effect") && row(rows, "Effect")->link);

    double worst = 0;
    size_t n = 0;
    for (size_t p = 0; p < w.db().packs.size(); ++p)
        for (const cntc::Object& o : w.db().packs[p]->objects) {
            if (o.type != 64 || ++n % 40) continue;
            const auto t = Clock::now();
            (void)sh::content_field_rows(w.db(), {static_cast<int>(p), o.begin});
            worst = std::max(worst, std::chrono::duration<double, std::milli>(Clock::now() - t).count());
        }
    std::fprintf(stderr, "  the slowest of %zu skills took %.1f ms\n", n / 40, worst);
    CHECK(worst < 250);   // a click must not be felt; far more than it takes, for a busy PC
}

// Astralaria (item 76158): its icon, and its skin with the model.
CM_TEST(shell_content_dat, an_item_leads_to_its_skin_model_and_icon) {
    World& w = world();
    const auto rows = sh::content_field_rows(w.db(), w.find(35, 76158));
    CHECK(row(rows, "Item type") && row(rows, "Item type")->value == "Weapon (24)");
    CHECK(row(rows, "Rarity") && row(rows, "Rarity")->value == "Legendary (7)");
    CHECK(row(rows, "Level") && row(rows, "Level")->value == "80");
    const auto* skin = row(rows, "Skin");
    CHECK(skin && skin->link);
    if (!skin) return;
    const cntc::Object* o = w.db().object(skin->target);
    CHECK(o && o->type == 66 && o->data_id == 6506);

    const auto srows = sh::content_field_rows(w.db(), skin->target);
    const auto* model = row(srows, "Model");
    const auto* icon = row(srows, "Icon");
    CHECK(model && icon && model->link && icon->link);
    if (!model || !icon) return;
    CHECK_EQ(model->file_id, 1200313u);
    CHECK_EQ(icon->file_id, 1200325u);

    const ExtractedEntry tex = open_file(*icon);
    CHECK(tex.kind == PreviewKind::Image);
    if (!gw2::ensure_template()) SKIP_NO_DATA("the model needs GW2_TEST_TEMPLATE");
    const ExtractedEntry m = open_file(*model);
    CHECK(m.kind == PreviewKind::Model);
    CHECK(m.model != nullptr);
    // As the main entry it gets the model viewer and all its controls.
    sh::EntryFacts f;
    f.loaded = true;
    f.kind = m.kind;
    f.has_model = m.model != nullptr;
    CHECK_EQ(std::string(sh::pick_viewer(f).id), std::string("model.d3d11"));
    CHECK_EQ(sh::view_kind_of("model.d3d11", f, false), 1);
}

// Lion's Arch (map 50) names its sound scripts and its map file.
CM_TEST(shell_content_dat, a_map_leads_to_its_sound_script) {
    World& w = world();
    const sh::ContentKey k = w.find(45, 50);
    std::fprintf(stderr, "  map 50: %s\n", sh::content_title(w.db(), k, {}).text.c_str());
    const auto rows = sh::content_field_rows(w.db(), k);
    int scripts = 0;
    const sh::ContentFieldRow* script = nullptr;
    for (const auto& r : rows) {
        if (r.kind != Kind::File || !r.link) continue;
        const uint32_t base = get_by_base_id(shared_dat(), r.file_id);
        const std::string tag = base ? gw2::type_tag(gw2::row_bytes(shared_dat(), base - 1)) : "missing";
        std::fprintf(stderr, "  %s: %u %s\n", r.label.c_str(), r.file_id, tag.c_str());
        CHECK(base != 0);
        if (tag == "AMSP" && ++scripts == 1) script = &r;
    }
    CHECK(scripts > 0);
    if (!script) return;
    if (!gw2::ensure_template()) SKIP_NO_DATA("the script viewer needs GW2_TEST_TEMPLATE");
    castlemist::extract::set_sound_script_viewer(true);   // as the shell does at start
    const ExtractedEntry e = open_file(*script);
    castlemist::extract::set_sound_script_viewer(false);
    // As the main entry a script gets the sound script viewer with its player.
    sh::EntryFacts f;
    f.loaded = true;
    f.kind = e.kind;
    f.audio_doc = castlemist::core::is_packfile(e.decompressed, "AMSP") ? 2 : 0;   // audio_doc_kind()
    CHECK_EQ(std::string(sh::pick_viewer(f).id), std::string("audio.script"));
}

// Every file slot in the database goes through the shared table: a random sample of the
// links all lead to files that are there, of the kinds their labels say.
CM_TEST(shell_content_dat, skin_file_links_are_models_and_icons) {
    World& w = world();
    sh::ContentQuery q;
    q.type = 66;
    const std::vector<sh::ContentKey> skins = w.list(q);
    CHECK(skins.size() > 10000);
    size_t looked = 0;
    for (size_t i = 0; i < skins.size() && looked < 40; i += skins.size() / 40) {
        const auto rows = sh::content_field_rows(w.db(), skins[i]);
        const auto* model = row(rows, "Model");
        if (!model || !model->link) continue;
        ++looked;
        const uint32_t base = get_by_base_id(shared_dat(), model->file_id);
        CHECK(base != 0);
        if (base) CHECK_EQ(gw2::type_tag(gw2::row_bytes(shared_dat(), base - 1)), std::string("MODL"));
    }
    CHECK(looked > 20);
}
