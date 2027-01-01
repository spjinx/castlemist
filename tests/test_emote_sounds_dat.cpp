/// @file
/// @brief The sounds that the effects of emotes start on a character, and what of Mounts and more has a sound script, on
///        the real archive (castlemist/format/content_map.h, castlemist/ui/skill_sounds.h). No sound is played.
///
/// Needs GW2_TEST_DAT and GW2_TEST_TEMPLATE, and skips without them.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/audio_view.h"
#include "castlemist/extract/character_sound.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/extract/worn_live.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/ripper/worn_live.h"
#include "castlemist/skillfx/emote_book.h"
#include "castlemist/ui/shell_audio.h"
#include "castlemist/ui/shell_mounts.h"
#include "castlemist/ui/skill_sounds.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>

using namespace castlemist::ui;
using namespace castlemist::ui::shell;
namespace cm = castlemist::model;
namespace cmap = castlemist::cmap;
namespace collect = castlemist::collect;
namespace ex = castlemist::extract;
namespace gw2 = castlemist::test::gw2;
namespace snd = castlemist::snd;

namespace {

struct Real {
    std::shared_ptr<Gw2Dat> dat = std::make_shared<Gw2Dat>();
    std::string path;
    std::vector<uint8_t> pack(uint32_t file) const {
        const uint32_t base = get_by_base_id(*dat, file);
        if (!base || base > dat->mft_data_list.size()) return {};
        const MftData& e = dat->mft_data_list[base - 1];
        return castlemist::cntc::decompress_cntc(read_entry_bytes(path, e), e.compression_flag != 0);
    }
};
Real& real() {
    static Real r;
    if (!r.path.empty()) return r;
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    load_dat_file(*r.dat, path);
    std::vector<MftData> entries;
    std::vector<uint32_t> packs;
    for (uint32_t file = 1282830; file <= 1282861; ++file)
        if (const uint32_t base = get_by_base_id(*r.dat, file); base && base <= r.dat->mft_data_list.size()) {
            entries.push_back(r.dat->mft_data_list[base - 1]);
            packs.push_back(file);
        }
    cmap::clear();
    cmap::build(path, entries, packs, nullptr, nullptr);
    r.path = path;
    return r;
}

std::string name(uint64_t token) { return token ? cm::labelName64(token) : std::string("-"); }
uint64_t tok(const char* s) { return cm::tokenizeBoneName(s); }

/// A player that keeps what it is told.
struct Listener {
    int played = 0, stopped = 0;
    SkillSounds sounds;
    explicit Listener(const std::string& path)
        : sounds({.open = [path] { return audio_dat_source(path); },
                  .tpl = castlemist::tpl::get_or_auto_load(),
                  .play = [this](snd::Pcm&&) { ++played; },
                  .stop = [this] { ++stopped; }}) {}
    void read(ToHear what, uint32_t body) {
        sounds.set(std::move(what), body);
        for (int i = 0; i < 12000 && !sounds.ready(); ++i) Sleep(5);
        CHECK(sounds.ready());
    }
};

constexpr const char* kRace = "HumanMale";
const ex::CharacterBody& human() { return *ex::character_body("Human", "male"); }

std::shared_ptr<const ex::WornMore> human_more() {
    static const auto more = castlemist::ripper::worn_more(real().dat, kRace, {"root", "aura", "lefthand", "righthand"}, false);
    return more;
}

std::optional<ex::SoundScriptView> view_of(AudioSource& source, uint32_t file) {
    static std::map<uint32_t, std::optional<ex::SoundScriptView>> read;
    const auto [at, fresh] = read.try_emplace(file);
    if (fresh)
        if (ex::SoundScriptView v = ex::read_sound_script(source.read_file(file), *castlemist::tpl::get()); v.ok) at->second = std::move(v);
    return at->second;
}

}  // namespace

CM_TEST(emote_sounds_dat, a_census_of_emotes_and_their_sounds) {
    Real& r = real();
    const castlemist::skillfx::EmoteBook book = castlemist::skillfx::read_emote_book(castlemist::skillfx::read_content_packs([&](uint32_t id) { return r.pack(id); }));
    std::set<uint64_t> clips;
    for (const castlemist::skillfx::BookEmote& e : book.emotes)
        if (e.clip) clips.insert(e.clip);
    size_t shows = 0, sounds = 0, both = 0, parts = 0, held = 0, only = 0, of_body = 0, delays = 0, pauses = 0, whole = 0;
    size_t opens = 0, blends = 0, fading = 0, sprites = 0;
    Listener hears(r.path);
    size_t heard = 0, silent = 0, twice = 0;
    for (const uint64_t clip : clips) {
        const auto& effects = cmap::emote_effects(clip);
        const auto& s = cmap::emote_sounds(clip);
        shows += !effects.empty(), sounds += !s.empty(), both += !effects.empty() && !s.empty();
        for (const cmap::ShownSound& x : s) {
            ++parts;
            held += !(x.by.shows.when & cmap::ArmorEffect::kOnce), only += !x.by.shows.file, of_body += !x.script, delays += x.delay_ms != 0, pauses += x.by.pause_ms != 0;
            whole += x.cues.empty();
        }
        const auto live = human_more()->emote(clip);
        if (!live) continue;
        for (const ex::WornEffect& e : live->effects) {
            if (!e.fades) continue;
            ++fading, sprites += !e.model->emitters.empty();
            for (const ModelMeshCPU& m : e.model->meshes) {
                const bool known = m.materialIndex >= 0 && static_cast<size_t>(m.materialIndex) < e.model->materials.size();
                const uint64_t state = known ? e.model->materials[static_cast<size_t>(m.materialIndex)].renderState : 0;
                (state & 0x0ffff000 ? blends : opens) += 1;
                if (std::getenv("CM_EMOTE_ROWS")) std::printf("MESH\t%s\t%u\t%llx\n", name(clip).c_str(), e.file, static_cast<unsigned long long>(state));
            }
        }
        if (live->sounds.empty()) continue;
        const ToHear hear = emote_to_hear(live->sounds, clip, 3.0, 12.0);
        hears.read(hear, human().script);
        const size_t found = hears.sounds.found();
        const auto all = hears.sounds.heard();
        (found ? heard : silent) += 1;
        size_t cues = 0;
        for (const ex::WornSound& w : live->sounds) cues += w.cues.size() + (w.cues.empty() && w.script);
        if (std::getenv("CM_EMOTE_ROWS")) {
            std::printf("EMOTE\t%s\teffects %zu\tsounds %zu\tcues %zu\tfirst round %zu\tall %zu\tsilent %zu\t", name(clip).c_str(), live->effects.size(), live->sounds.size(), cues,
                        hears.sounds.found_until(3), found, hears.sounds.silent());
            for (const ex::WornSound& w : live->sounds)
                std::printf(" [%u %s%s %zu cues, %zu clips%s]", w.script, w.held ? "held" : "once", w.length > 0 ? " timed" : "", w.cues.size(), w.clips.size(), w.delay > 0 ? " late" : "");
            ToHear alone = hear;
            alone.clips.clear();
            hears.read(alone, human().script);
            std::printf(" ; by the cues alone");
            for (const SkillSounds::Heard& h : hears.sounds.heard()) std::printf(" %.2f:%u/%d%s", h.at, h.script, h.sound, h.loops > 0 ? " loop" : "");
            std::printf("\n");
        }
        ToHear body{{}, {}, hear.total};
        for (BodyClip c : hear.clips)
            if (std::exchange(c.elsewhere, false)) body.clips.push_back(c);
        hears.read(body, human().script);   // the steps and the voice, which another player plays
        auto played = hears.sounds.heard();
        const size_t own = played.size();
        played.insert(played.end(), all.begin(), all.end());
        for (size_t i = own; i < played.size(); ++i)
            for (size_t k = 0; k < i; ++k)
                if (played[i].script == played[k].script && played[i].sound == played[k].sound && std::abs(played[i].at - played[k].at) < 0.099) {
                    ++twice;
                    std::printf("  twice in %s: %.2f and %.2f, sound %d of %u\n", name(clip).c_str(), played[k].at, played[i].at, played[i].sound, played[i].script);
                }
    }
    std::printf("  %zu clips of emotes: %zu show something, %zu have sounds, %zu both\n", clips.size(), shows, sounds, both);
    std::printf("  %zu sounds: %zu held, %zu without a model, %zu on the body's script, %zu late, %zu with a pause, %zu start the whole script\n", parts, held, only, of_body, delays,
                pauses, whole);
    std::printf("  on a man: %zu clips are heard, %zu name a sound that does not come\n", heard, silent);
    std::printf("  %zu effects fade: %zu solid meshes, %zu that blend, %zu effects with particles\n", fading, opens, blends, sprites);
    CHECK(heard >= 40);
    CHECK_EQ(twice, size_t(0));
}

// A loop that plays is over when its emote is, and one that shows something without a sound stays silent.
CM_TEST(emote_sounds_dat, a_loop_ends_with_its_emote) {
    Real& r = real();
    Listener hears(r.path);
    for (const char* emote : {"chairhover", "juggle", "magictrick", "coffeedrink"}) {
        const uint64_t clip = tok(emote);
        const auto live = human_more()->emote(clip);
        CHECK(live != nullptr);
        if (!live) continue;
        const ToHear hear = emote_to_hear(live->sounds, clip, 3.0);
        const bool silent = std::string(emote) == "coffeedrink";
        CHECK_EQ(hear.cues.empty() && hear.clips.size() == 0, silent);
        if (silent) continue;
        hears.read(hear, human().script);
        const int before = hears.played, stops = hears.stopped;
        for (int i = 0; i <= 720; ++i) hears.sounds.follow(i / 60.0, true);
        const auto heard = hears.sounds.heard();
        std::printf("  %s: %zu sounds in twelve seconds, %d played, %zu of all are loops\n", emote, hears.sounds.found_until(12), hears.played - before,
                    static_cast<size_t>(std::ranges::count_if(heard, [](const SkillSounds::Heard& h) { return h.loops > 0; })));
        CHECK(hears.played > before);
        CHECK_EQ(hears.stopped, stops);
        if (std::string(emote) == "chairhover") CHECK(heard.size() >= 2 && heard[1].at > 0 && std::abs(heard[1].at - heard[0].loops) < 0.01);   // it hums on
        hears.sounds.set({});   // the emote is over
        CHECK_EQ(hears.stopped, stops + 1);
        hears.sounds.follow(12.1, true);
        CHECK_EQ(hears.stopped, stops + 1);
    }
}

CM_TEST(emote_sounds_dat, a_mount_that_runs_is_heard) {
    Real& r = real();
    const auto pack = [&](uint32_t file) { return r.pack(file); };
    const auto list = make_mount_list({collect::load_collectibles(pack), collect::load_more_skins(pack)}, {});
    const auto it = std::ranges::find_if(list->list, [](const MountThing& t) { return t.kind == MountKind::Raptor && !t.models.empty() && !t.sounds.empty() && t.sounds[0]; });
    CHECK(it != list->list.end());
    if (it == list->list.end()) return;
    ModelLoadOptions o{false, false};
    o.bakeSurfaces = false;
    const auto m = load_model_by_fileid(*r.dat, it->models[0], o);
    CHECK(m != nullptr);
    if (!m) return;
    std::vector<MoveClip> clips;
    for (size_t i = 0; i < m->animClips.size(); ++i) clips.push_back({m->animClips[i].name, m->animClips[i].duration, ex::clip_name_token(*m, i)});
    Listener hears(r.path);
    size_t with = 0;
    const auto moves = mount_moves(it->kind, clips);
    for (const MountMove& move : moves) {
        MountHearing h = mount_hearing(move, clips, it->sounds[0], 12);
        const double total = h.what.total;
        hears.read(std::move(h.what), 0);
        const auto heard = hears.sounds.heard();
        size_t twice = 0;
        for (size_t i = 0; i < heard.size(); ++i)
            for (size_t k = 0; k < i; ++k) twice += heard[i].script == heard[k].script && heard[i].sound == heard[k].sound && heard[i].at - heard[k].at < 0.099;
        with += !heard.empty();
        CHECK_EQ(twice, size_t(0));
        if (!move.group.empty()) continue;
        const int before = hears.played, stops = hears.stopped;
        for (int i = 0; i / 60.0 < total; ++i) hears.sounds.follow(i / 60.0, true);
        std::printf("  raptor skin %u, %s: %.2f s, %zu sounds in %.1f s, %d played\n", it->id, move.label.c_str(), move.seconds, heard.size(), total, hears.played - before);
        CHECK(hears.played - before <= static_cast<int>(heard.size()));
        hears.sounds.set({});
        CHECK_EQ(hears.stopped, stops + (hears.played > before ? 1 : 0));
    }
    std::printf("  %zu of its %zu moves are heard\n", with, moves.size());
    CHECK(with >= 5);
}

CM_TEST(emote_sounds_dat, what_of_mounts_and_more_has_sounds) {
    Real& r = real();
    const auto pack = [&](uint32_t file) { return r.pack(file); };
    const auto list = make_mount_list({collect::load_collectibles(pack), collect::load_more_skins(pack)}, {});
    const auto source = audio_dat_source(r.path);
    struct Count {
        size_t all = 0, named = 0, own = 0, reads = 0, starts = 0, marks = 0, loops = 0;
        std::set<uint32_t> scripts;
    };
    std::map<MountKind, Count> n;
    for (const MountThing& t : list->list) {
        Count& c = n[t.kind];
        ++c.all;
        bool named = false, own = false, reads = false, starts = false, marks = false, loops = false;
        for (size_t k = 0; k < t.models.size(); ++k) {
            uint32_t script = k < t.sounds.size() ? t.sounds[k] : 0;
            named |= script != 0;
            const bool many = t.kind < MountKind::Other && c.all > 12;   // their models are large; the skins of one mount are alike
            std::shared_ptr<ModelPreview> m;
            if (!many) {
                ModelLoadOptions o{false, false};
                o.bakeSurfaces = false;
                try {
                    m = load_model_by_fileid(*r.dat, t.models[k], o);
                } catch (const std::exception&) {
                }
            }
            if (!script && m) script = m->soundScript, own |= script != 0;
            if (!script) continue;
            c.scripts.insert(script);
            const auto v = view_of(*source, script);
            if (!v) continue;
            reads = true;
            SoundScripts all{std::make_shared<ex::SoundScriptView>(*v)};
            const auto by_clip = clip_marks(all);
            if (m)
                for (const uint64_t clip : m->animClipTokens) marks |= by_clip.contains(clip);
            if (m) {
                Listener l(r.path);
                l.read({{{0, script, 0}}, {}, 0}, 0);
                starts |= l.sounds.found() > 0;
                const auto heard = l.sounds.heard();
                loops |= std::ranges::any_of(heard, [](const SkillSounds::Heard& h) { return h.loops > 0; });
                if (std::getenv("CM_EMOTE_ROWS"))
                    for (const SkillSounds::Heard& h : heard)
                        std::printf("STARTS\t%s\t%u\t%u\tat %.2f\tsound %d of %u\tloops %.2f\n", mount_kind_name(t.kind), t.id, script, h.at, h.sound, h.script, h.loops);
            }
        }
        c.named += named, c.own += own, c.reads += reads, c.starts += starts, c.marks += marks, c.loops += loops;
    }
    for (const auto& [kind, c] : n)
        std::printf("  %s: %zu, script named by the skin or its effect %zu, by the model %zu, reads %zu (%zu files); a clip has marks %zu, the script starts a sound %zu, a loop %zu\n",
                    mount_kind_name(kind), c.all, c.named, c.own, c.reads, c.scripts.size(), c.marks, c.starts, c.loops);
    CHECK(n[MountKind::Finisher].named >= 50);
}
