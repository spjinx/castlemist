/// @file
/// @brief Real-data checks for Tools > Emotes and finishers (castlemist/ui/shell_emotes.h): what the lists have, who
///        has the moves and how much of it can be shown. Needs GW2_TEST_DAT and GW2_TEST_INDEX_DB, and skips without them.

#include "armor_real_data.h"
#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/ui/shell_content_tree.h"
#include "castlemist/ui/shell_emotes.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <map>

using namespace castlemist;
using namespace castlemist::ui::shell;
namespace fx = castlemist::skillfx;

namespace {

struct Source : ContentTreeSource {
    std::string path;
    std::map<uint32_t, MftData> rows;
    explicit Source(Gw2Dat& dat) : path(dat.file_info.file_path) {
        texts = cmap::text_source_of(dat);
        for (uint32_t file = cschema::CONTENT_ROOT_FILE_ID; file < cschema::CONTENT_ROOT_FILE_ID + 4000; ++file)
            if (const uint32_t base = get_by_base_id(dat, file); base && base <= dat.mft_data_list.size()) rows[file] = dat.mft_data_list[base - 1];
    }
    std::vector<uint8_t> read_pack(uint32_t file) override {
        const auto at = rows.find(file);
        return at == rows.end() ? std::vector<uint8_t>() : cntc::decompress_cntc(read_entry_bytes(path, at->second), at->second.compression_flag != 0);
    }
};

struct Real {
    Gw2Dat dat;
    std::string path;
    EmoteContent content;
    CreatureMoves who;
    EmoteList list;
};
Real& real() {
    static Real* ready = nullptr;
    if (ready) return *ready;
    static Real r;
    r.path = test_armor::real_data().dat_path;   // the index and the content map; skips without them
    load_dat_file(r.dat, r.path);
    Source source(r.dat);
    r.content = read_emote_content(source, r.path, {});
    r.who = read_creature_moves(r.content.book, r.path);
    r.list = list_emotes(r.content, &r.who);
    ready = &r;
    return r;
}

} // namespace

CM_TEST(shell_emotes_dat, the_lists_and_how_much_can_be_shown) {
    const Real& r = real();
    CHECK(r.content.error.empty());
    CHECK(r.content.book.emotes.size() > 1200);
    CHECK(r.content.book.finishers.size() >= 71);
    std::printf("  emotes in the files: %zu, rows: %zu; finishers: %zu; models of creatures: %zu\n", r.content.book.emotes.size(), r.list.emotes.size(),
                r.list.finishers.size(), r.who.models);
    for (size_t f = 0; f < kEmoteFilters; ++f) {
        size_t rows = 0, ids = 0;
        for (const EmoteEntry& e : r.list.emotes)
            if (emote_fits(e, static_cast<EmoteFilter>(f))) ++rows, ids += e.ids.size();
        std::printf("  %-28s %4zu rows, %4zu emotes\n", emote_filter_name(static_cast<EmoteFilter>(f)), rows, ids);
    }
    static constexpr const char* kWords[] = {"whole", "nobody has the move", "not all of it", "nothing"};
    for (const bool fin : {false, true}) {
        std::array<size_t, 4> rows{}, ids{};
        std::map<uint32_t, size_t> kinds;   // of the effects that are not shown
        for (const EmoteEntry& e : fin ? r.list.finishers : r.list.emotes) {
            const auto how = static_cast<size_t>(how_much_shown(r.content, e, fin));
            ++rows[how], ids[how] += e.ids.size();
            const auto look = [&](const fx::SkillPart& p) {
                if (!p.model && !p.sound && p.cues.empty() && !p.picture && !fx::glows(p) && !p.shake) ++kinds[p.kind];
            };
            if (fin) for (const auto& x : r.content.book.finishers[e.at].effects) look(x.part);
            else for (const auto& x : r.content.book.emotes[e.at].effects) look(x.part);
        }
        for (size_t i = 0; i < 4; ++i) std::printf("  %s %-20s %4zu rows, %4zu numbers\n", fin ? "finisher" : "emote   ", kWords[i], rows[i], ids[i]);
        for (const auto& [kind, n] : kinds) std::printf("    not shown: effect kind %u, %zu times\n", kind, n);
    }
    size_t named = 0, by_clip = 0, stands_in = 0;
    for (const EmoteEntry& e : r.list.emotes) (e.by_clip ? by_clip : named)++, stands_in += e.stands_in;
    size_t fin_named = 0;
    for (const EmoteEntry& e : r.list.finishers) fin_named += !e.name.starts_with("Finisher ");
    std::printf("  named by the game: %zu rows, by the clip: %zu, played with a stand-in: %zu; finishers with a name: %zu\n", named, by_clip, stands_in, fin_named);
    std::map<std::pair<int, int>, size_t> whose;   // race and sex of the effects
    for (const fx::BookEmote& e : r.content.book.emotes)
        for (const fx::EmoteEffect& x : e.effects) ++whose[{x.race, x.sex}];
    for (const auto& [who, n] : whose) std::printf("  effects for race %d, sex %d: %zu\n", who.first, who.second, n);
    // Every one but a few plays on somebody.
    CHECK(std::ranges::count_if(r.list.emotes, [](const EmoteEntry& e) { return !e.bodies && !e.creatures; }) < 60);
    CHECK(std::ranges::count_if(r.list.emotes, [](const EmoteEntry& e) { return emote_fits(e, EmoteFilter::Players); }) > 80);
    CHECK(fin_named > 40);   // the others have a text the game has not opened
}

CM_TEST(shell_emotes_dat, a_body_with_its_move_for_a_file) {
    const Real& r = real();
    const auto dance = std::ranges::find_if(r.list.emotes, [](const EmoteEntry& e) { return e.for_players && e.goes_on && e.bodies == 0x3FF; });
    CHECK(dance != r.list.emotes.end());
    StageOrder o;
    auto act = std::make_shared<fx::ActOrder>();
    act->emote = r.content.book.emotes[dance->at];
    act->race = 2, act->sex = 1;
    o.act = act;
    o.caster = plain_person("Human", true).caster;
    std::string why;
    const auto body = stage_act_body(r.path, o, nullptr, why);
    CHECK(body != nullptr);
    if (!body) return;
    std::printf("  \"%s\": %zu clips on %zu meshes\n", dance->name.c_str(), body->animClips.size(), body->meshes.size());
    CHECK(!body->animClips.empty() && body->animClips.size() <= 3);
}
