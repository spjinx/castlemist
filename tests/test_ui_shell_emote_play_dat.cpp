/// @file
/// @brief Real-data checks for playing emotes (castlemist/ui/shell_emote_play.h).
///
/// Both need GW2_TEST_INDEX_DB and GW2_TEST_DAT, and skip without them.
///   - The sample: one variant of every tenth model file looked up, and one of each body
///     kind played to the end.
///   - The census, with CM_EMOTE_CENSUS=1 (about 7 minutes in debug): loads every variant,
///     prints how many have a body and a clip and why the others do not.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/extract/anim_docs.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/ui/shell_emote_play.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace db = castlemist::db;
namespace gw2 = castlemist::test::gw2;
namespace ex = castlemist::extract;
using namespace castlemist::ui::shell;

namespace {

const char* why_name(EmoteWhy w) {
    switch (w) {
    case EmoteWhy::Ok: return "body and clip";
    case EmoteWhy::NoFile: return "model file missing";
    case EmoteWhy::NoClip: return "no clip";
    case EmoteWhy::BankFailed: return "animation file missing";
    case EmoteWhy::NoBody: return "no body";
    case EmoteWhy::BodyFailed: return "body did not load";
    case EmoteWhy::ClipFailed: return "clip did not load";
    case EmoteWhy::WrongRig: return "clip is for other bones";
    case EmoteWhy::Cancelled: return "cancelled";
    }
    return "?";
}

const char* kind_name(const EmoteAsk& a, const EmotePlay& p) {
    return !p.race.empty() ? "race body" : p.body_file == a.timing.modelFileId ? "its own model" : "a model that uses the skeleton";
}

struct EmoteFile {
    uint32_t base = 0;
    size_t emotes = 0;
    std::vector<EmoteAsk> asks;  ///< every variant, model by model so that each file is read once
    std::shared_ptr<EmoteSource> source;
};

/// Every emote file the index lists. Skips the test without the data. @p with_graph false: the
/// models for bare skeletons are not listed from the animation graph (7 s in debug); the
/// file after a skeleton, which is nearly always its model, stands in for that list.
std::vector<EmoteFile> emote_files(bool with_graph) {
    const char* path = std::getenv("GW2_TEST_DAT");
    const char* idx = std::getenv("GW2_TEST_INDEX_DB");
    if (castlemist::test::gate_data_free() || !path || !*path || !idx || !*idx)
        SKIP_NO_DATA("needs GW2_TEST_DAT and GW2_TEST_INDEX_DB");
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    Gw2Dat dat;
    load_dat_file(dat, path);
    std::string err;
    const std::string s(idx);
    if (!db::open(std::wstring(s.begin(), s.end()), err)) SKIP_NO_DATA("GW2_TEST_INDEX_DB did not open: " + err);
    db::bind_archive(db::archive_identity_of(dat).to_string());
    const std::vector<uint32_t> bases = db::query_base_ids("", "emoc", 0, false, false, 100);
    const std::vector<uint32_t> graphs =
        with_graph ? db::query_base_ids("", "anic", 0, false, false, 100) : std::vector<uint32_t>();
    db::close();
    db::bind_archive("");
    CHECK(!bases.empty());
    const auto tpl = castlemist::tpl::get();
    // As AnimViewer::graph_base: the largest is the one with the machines.
    uint32_t graph = 0;
    size_t graph_size = 0;
    for (uint32_t b : graphs) {
        const size_t n = ex::anim_read_base(dat, b).size();
        if (n > graph_size) {
            graph_size = n;
            graph = b;
        }
    }
    CHECK(!with_graph || graph != 0);
    std::vector<EmoteFile> out;
    for (uint32_t base : bases) {
        const ex::EmotesDoc doc = ex::read_emotes(ex::anim_read_base(dat, base), *tpl);
        CHECK(doc.ok);
        EmoteFile f;
        f.base = base;
        f.emotes = doc.emotes.size();
        std::vector<uint32_t> models;
        for (const auto& e : doc.emotes)
            for (const auto& t : e.timings) {
                models.push_back(t.modelFileId);
                if (!with_graph) models.push_back(t.modelFileId + 1);
                f.asks.push_back({e.token, t, graph});
            }
        std::stable_sort(f.asks.begin(), f.asks.end(),
                         [](const EmoteAsk& x, const EmoteAsk& y) { return x.timing.modelFileId < y.timing.modelFileId; });
        f.source = emote_dat_source(path, tpl, models);
        out.push_back(std::move(f));
    }
    return out;
}

} // namespace

CM_TEST(shell_emote_play_dat, a_sample_of_the_variants_plays) {
    for (const EmoteFile& f : emote_files(false)) {
        EmoteResolver r(f.source);
        std::map<std::string, EmoteAsk> play;  // one variant per body kind
        std::map<std::string, int> found;
        int files = 0, looked = 0, no_clip = 0;
        uint32_t last = 0;
        for (const EmoteAsk& a : f.asks) {
            const uint32_t file = a.timing.modelFileId;
            if (file == last) continue;
            last = file;
            if (files++ % 10) continue;
            const std::shared_ptr<const EmoteModel> m = f.source->model(file);
            CHECK(m != nullptr);
            if (!m) continue;
            // Looking for a bare skeleton's body reads many models: one will do.
            const bool bare = !m->meshes && f.source->race_of(file).empty();
            if (bare && found.count("a model that uses the skeleton")) continue;
            const EmotePlay p = r.resolve(a, {}, {}, /*load=*/false);
            ++looked;
            if (p.why == EmoteWhy::NoClip) ++no_clip;
            else CHECK_EQ(p.message, std::string());
            if (p.why != EmoteWhy::Ok) continue;
            ++found[kind_name(a, p)];
            play.emplace(kind_name(a, p), a);
        }
        std::printf("[emotes] base %u: %d model files looked up, %d without the clip\n", f.base, looked, no_clip);
        CHECK_EQ(play.size(), size_t(3));
        CHECK(looked > 10 && no_clip * 5 <= looked);
        for (const auto& [kind, a] : play) {
            const EmotePlay p = r.resolve(a);
            CHECK_EQ(p.message, std::string());
            CHECK(p.why == EmoteWhy::Ok && p.body && !p.body->meshes.empty() && p.seconds() > 0);
            if (!p.body) continue;
            std::printf("[emotes]   on %s: %s, %s, %.2f s, body %.1f MB. %s\n", kind.c_str(), p.label.c_str(),
                        p.clip_names.c_str(), double(p.seconds()), double(emote_body_bytes(*p.body)) / (1 << 20), p.note.c_str());
        }
    }
}

CM_TEST(shell_emote_play_dat, census_of_every_variant) {
    const char* on = std::getenv("CM_EMOTE_CENSUS");
    if (!on || std::string(on) != "1") SKIP_OPT_IN("set CM_EMOTE_CENSUS=1 to load every emote variant");
    for (const EmoteFile& f : emote_files(true)) {
        EmoteResolver r(f.source);
        std::map<std::string, int> count, by_body;
        std::map<uint32_t, uint32_t> stand_in;  // a bare skeleton's body
        size_t found = 0;
        for (const EmoteAsk& a : f.asks) {
            const EmotePlay p = r.resolve(a);
            ++count[why_name(p.why)];
            if (p.why != EmoteWhy::Ok) {
                CHECK(!p.message.empty());
                std::printf("[emotes]   %s: %s\n", castlemist::model::labelName64(a.token).c_str(), p.message.c_str());
                continue;
            }
            ++found;
            ++by_body[kind_name(a, p)];
            if (p.race.empty() && p.body_file != a.timing.modelFileId) stand_in[a.timing.modelFileId] = p.body_file;
            CHECK(p.message.empty() && p.body && p.clips && !p.parts.empty() && p.clips->animClips.size() == p.parts.size());
        }
        for (const auto& [skeleton, body] : stand_in) std::printf("[emotes]   skeleton %u on model %u\n", skeleton, body);
        std::printf("[emotes] base %u: %zu emotes, %zu variants, all loaded\n", f.base, f.emotes, f.asks.size());
        for (const auto& [k, n] : count) std::printf("[emotes]   %-28s %d\n", k.c_str(), n);
        for (const auto& [k, n] : by_body) std::printf("[emotes]     on %-32s %d\n", k.c_str(), n);
        CHECK(found * 10 >= f.asks.size() * 9);
    }
}
