/// @file
/// @brief The sounds that the clips of the effects' models start, over the skills of the real archive
///        (castlemist/ui/skill_sounds.h). Skips without GW2_TEST_DAT / GW2_TEST_TEMPLATE. No sound is played.
///
/// The count over every skill loads some thousand models: set CM_SKILL_SOUND_CENSUS=1 for it.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/anim_docs.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/content_professions.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/skillfx/skill_book.h"
#include "castlemist/skillfx/skill_timeline.h"
#include "castlemist/ui/shell_audio.h"
#include "castlemist/ui/skill_sounds.h"
#include "ui/detail/skill_poses.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>

using namespace castlemist::skillfx;
using namespace castlemist::ui;
using namespace castlemist::ui::shell;
namespace cm = castlemist::model;
namespace cmap = castlemist::cmap;
namespace ex = castlemist::extract;
namespace gw2 = castlemist::test::gw2;
namespace snd = castlemist::snd;

namespace {

constexpr uint32_t kAnic = 184788;  // the game's one anic file

struct Real {
    Gw2Dat dat;
    std::string path;
    SkillBook book;
    std::vector<cm::AnimSequence> sequences;
};
Real& real() {
    static Real r;
    if (!r.path.empty()) return r;
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    load_dat_file(r.dat, path);
    r.book = read_skill_book(read_content_packs([&](uint32_t id) -> std::vector<uint8_t> {
        const uint32_t base = get_by_base_id(r.dat, id);
        if (base == 0 || base > r.dat.mft_data_list.size()) return {};
        const auto& row = r.dat.mft_data_list[base - 1];
        return castlemist::cntc::decompress_cntc(read_entry_bytes(path, row), row.compression_flag != 0);
    }));
    r.sequences = ex::read_anim_sequences(gw2::row_bytes(r.dat, FIXTURE_ROW(r.dat, kAnic, "anic")), *castlemist::tpl::get()).sequences;
    r.path = path;
    return r;
}

std::shared_ptr<SkillShow> show_of(const Real& r, const BookSkill& s) {
    auto show = std::make_shared<SkillShow>(make_show(1, [&](size_t, float d) {
        TimelineOptions o;
        o.distance = d;
        return make_timeline(s, find_sequence(r.sequences, s.sequence[s.way()], s.variant[s.way()]), {}, nullptr, o);
    }));
    return show;
}

std::shared_ptr<ModelPreview> model_of(Real& r, uint32_t file) {
    ModelLoadOptions o{/*wantGame=*/false, /*decodeTextures=*/false};
    o.resolveAnimImports = false;
    o.bakeSurfaces = false;
    try {
        return load_model_by_fileid(r.dat, file, o);
    } catch (const std::exception&) {
        return nullptr;
    }
}

/// A sound script as SkillSounds reads it.
struct Script {
    SoundScripts views;
    ex::SoundRunSet set;
    std::unordered_map<uint64_t, std::vector<ClipMark>> marks;
};
std::optional<Script> script_of(AudioSource& source, uint32_t file) {
    const auto read = [&](uint32_t f) { return source.read_file(f); };
    const std::vector<uint8_t> bytes = read(file);
    auto own = std::make_shared<ex::SoundScriptView>(ex::read_sound_script(bytes, *castlemist::tpl::get()));
    if (!own->ok) return std::nullopt;
    Script s;
    s.views = {own};
    std::vector<std::pair<uint32_t, const ex::SoundScriptView*>> others;
    for (ex::SharedSoundScript& x : ex::read_shared_scripts(*own, bytes, read, *castlemist::tpl::get(), true)) {
        s.views.push_back(std::make_shared<ex::SoundScriptView>(std::move(x.view)));
        others.emplace_back(x.from.fileId, s.views.back().get());
    }
    s.set = ex::sound_run_set(*own, others);
    s.marks = clip_marks(s.views);
    return s;
}

std::string name(uint64_t token) { return token ? cm::labelName64(token) : std::string("-"); }

}  // namespace

// Skills whose effects have a script that waits for the clip of its model: with the clips there is more to hear, and what
// both name is heard once.
CM_TEST(skill_sounds_dat, the_clips_of_effects_are_heard) {
    Real& r = real();
    std::set<uint32_t> weapons;
    for (const BookSlot& s : r.book.slots)
        if (s.profession)
            for (const uint32_t id : r.book.chain_of(s.skill)) weapons.insert(id);
    int played = 0;
    SkillSounds::Env env;
    env.open = [path = r.path] { return audio_dat_source(path); };
    env.tpl = castlemist::tpl::get_or_auto_load();
    env.play = [&](snd::Pcm&&) { ++played; };
    SkillSounds sounds(env);
    const auto heard = [&](const std::shared_ptr<SkillShow>& show, const std::vector<BodyClip>& clips) {
        sounds.set_show(show, 0, clips);
        for (int i = 0; i < 6000 && !sounds.ready(); ++i) Sleep(5);
        CHECK(sounds.ready());
        return sounds.found();
    };
    size_t more = 0, looked = 0;
    for (const uint32_t id : weapons) {
        if (more >= 10 || looked >= 60) break;
        const BookSkill& s = *r.book.find(id);
        const auto show = show_of(r, s);
        StagePlay play;
        std::set<uint32_t> files;
        for (const SkillPart& p : show->casts.front().line.parts)
            if (p.sound && stage_draws(p) && files.insert(p.model).second)
                if (auto m = model_of(r, p.model)) play.add_effect(p.model, std::move(m));
        if (files.empty()) continue;
        ++looked;
        const std::vector<BodyClip> clips = effect_body_clips(play.clips_heard(*show));
        if (clips.empty()) continue;
        const size_t before = heard(show, {}), now = heard(show, clips);
        CHECK(now >= before);
        if (now == before) continue;
        ++more;
        const int was = played;
        sounds.passed(-1, 1000);
        std::printf("  skill %u: %zu sounds, with the clips %zu, %d played\n", id, before, now, played - was);
        CHECK(played > was);
    }
    std::printf("  %zu of %zu skills with a script on an effect's model have more to hear\n", more, looked);
    CHECK(more >= 5);
}

CM_TEST(skill_sounds_dat, census_of_every_skill) {
    const char* on = std::getenv("CM_SKILL_SOUND_CENSUS");
    if (!on || std::string(on) != "1") SKIP_OPT_IN("set CM_SKILL_SOUND_CENSUS=1 to count over every skill");
    Real& r = real();
    // The names, and which skills are a player's.
    std::vector<MftData> entries;
    std::vector<uint32_t> packs;
    for (uint32_t file = 1282830; file <= 1282861; ++file)
        if (const uint32_t base = get_by_base_id(r.dat, file); base && base <= r.dat.mft_data_list.size()) {
            entries.push_back(r.dat.mft_data_list[base - 1]);
            packs.push_back(file);
        }
    cmap::clear();
    const cmap::TextSource texts = cmap::text_source_of(r.dat);
    cmap::build(r.path, entries, packs, nullptr, &texts);
    std::set<uint32_t> weapons, players;
    for (const BookSlot& s : r.book.slots)
        if (s.profession)
            for (const uint32_t id : r.book.chain_of(s.skill)) weapons.insert(id);
    cmap::professions()->each([&](uint32_t type, uint32_t id, uint16_t) {
        if (const BookSkill* s = type == 64 ? r.book.find(id) : nullptr; s && !s->buff && !cmap::text_names()->name(64, id).empty()) players.insert(id);
    });

    struct Use {
        uint32_t skill;
        double begin;
        SkillPart part;
        SkillItem item;
    };
    std::map<uint32_t, std::vector<Use>> uses;   // by model
    std::map<uint32_t, std::vector<SkillCue>> own, marked;
    size_t of_body = 0, of_body_skills = 0;
    for (const BookSkill& s : r.book.skills) {
        const auto show = show_of(r, s);
        own[s.id] = skill_cues(*show);
        const auto silent = std::ranges::count_if(own[s.id], [](const SkillCue& c) { return !c.script; });
        of_body += static_cast<size_t>(silent), of_body_skills += silent > 0;
        for (const SkillShow::Cast& c : show->casts)
            for (const SkillItem& i : c.line.items)
                if (const SkillPart& p = c.line.parts[static_cast<size_t>(i.part)]; p.sound && stage_draws(p)) uses[p.model].push_back({s.id, c.begin, p, i});
    }
    const auto source = audio_dat_source(r.path);
    std::map<uint32_t, std::optional<Script>> scripts;
    const auto script = [&](uint32_t file) -> const std::optional<Script>& {
        const auto [at, fresh] = scripts.try_emplace(file);
        if (fresh) at->second = script_of(*source, file);
        return at->second;
    };
    size_t models = 0, clips = 0;
    for (const auto& [file, of] : uses) {
        auto m = model_of(r, file);
        if (!m) continue;
        ++models;
        StagePlay play;
        play.add_effect(file, std::move(m));
        for (const Use& u : of)
            for (const EffectClip& e : play.clips_heard(u.part, u.item)) {
                ++clips;
                const std::optional<Script>& s = script(e.script);
                if (!s) continue;
                if (const auto at = s->marks.find(e.name); at != s->marks.end())
                    for (const ClipMark& k : at->second)
                        if (k.time <= e.seconds + 1e-3) marked[u.skill].push_back({u.begin + e.at + k.time / e.speed, e.script, k.cue});
            }
    }
    std::printf("  %zu skills, %zu of weapons, %zu of players; %zu models with a script, %zu clips of theirs\n", r.book.skills.size(), weapons.size(), players.size(), models, clips);
    std::printf("  cues without a script of their own: %zu in %zu skills\n", of_body, of_body_skills);
    // What each cue starts, and how far apart the same cue is.
    struct Play {
        int script, sound;
        double delay;
    };
    std::map<std::pair<uint32_t, uint64_t>, std::vector<Play>> starts;
    const auto sounds_of = [&](uint32_t file, uint64_t cue) -> const std::vector<Play>& {
        const auto [at, fresh] = starts.try_emplace({file, cue});
        if (fresh)
            if (const std::optional<Script>& s = script(file)) {
                ex::SoundRunOptions o;
                o.maxSeconds = 15;
                o.properties = ex::sound_run_defaults(s->set);
                const ex::SoundRunResult run = cue ? ex::run_sound_cue(s->set, cue, o) : ex::run_sound_script(s->set, o);
                for (const ex::SoundRunPlay& p : run.plays)
                    if (p.script >= 0 && p.sound >= 0) at->second.push_back({p.script, p.sound, p.delay});
            }
        return at->second;
    };
    std::map<int, size_t> apart;           // hundredths of a second, -1: more than a second
    size_t same_sound = 0, more[3] = {}, sounds[3] = {}, silent_before[3] = {}, twice = 0, refused = 0;
    std::vector<uint32_t> gained;
    for (const auto& [id, all] : marked) {
        const std::vector<SkillCue> heard = with_clip_marks(own[id], all);
        twice += own[id].size() + all.size() - heard.size();
        for (const SkillCue& k : all) {
            double nearest = 1e9;
            for (const SkillCue& c : own[id])
                if (c.script == k.script && c.cue == k.cue) nearest = std::min(nearest, std::abs(c.at - k.at));
            if (nearest < 1e8) ++apart[nearest > 1 ? -1 : static_cast<int>(std::lround(nearest * 100))];
            // The whole script starts by itself what the clip starts too.
            for (const SkillCue& c : own[id])
                if (c.script == k.script && !c.cue)
                    for (const Play& x : sounds_of(k.script, k.cue))
                        same_sound += std::ranges::count_if(sounds_of(c.script, 0), [&](const Play& y) { return y.script == x.script && y.sound == x.sound; }) > 0;
        }
        // A loop counts once in a show here: how long its file plays is not read.
        const auto count = [&](const std::vector<SkillCue>& cues) {
            std::vector<SoundStart> all_starts;
            for (const SkillCue& c : cues)
                if (c.script)
                    for (const Play& p : sounds_of(c.script, c.cue)) {
                        const ex::ScriptSound& s = script(c.script)->views[static_cast<size_t>(p.script)]->sounds[static_cast<size_t>(p.sound)];
                        all_starts.push_back({c.at + p.delay, static_cast<int>(c.script), p.script, p.sound, s.loopMode == 1 ? 1e6 : static_cast<double>(s.replayDelay.lo)});
                    }
            std::ranges::stable_sort(all_starts, {}, &SoundStart::at);
            const std::vector<bool> kept = sounds_heard(all_starts);
            refused += static_cast<size_t>(std::ranges::count(kept, false));
            return static_cast<size_t>(std::ranges::count(kept, true));
        };
        const size_t before = count(own[id]), now = count(heard);
        if (now <= before) continue;
        const bool in[3] = {true, players.contains(id), weapons.contains(id)};
        for (int k = 0; k < 3; ++k)
            if (in[k]) ++more[k], sounds[k] += now - before, silent_before[k] += before == 0;
        if (in[2]) gained.push_back(id);
    }
    static constexpr const char* kWho[] = {"all skills", "skills of players", "skills of weapons"};
    for (int k = 0; k < 3; ++k) std::printf("  %s: %zu get %zu sounds more, %zu of them had none\n", kWho[k], more[k], sounds[k], silent_before[k]);
    std::printf("  starts of a sound that had just started or still plays, left out: %zu\n", refused);
    std::printf("  cues left out because they are there already: %zu; a clip's sound that the whole script starts too: %zu\n  the same cue, hundredths of a second apart:", twice, same_sound);
    for (const auto& [d, n] : apart) std::printf(" %d: %zu,", d, n);
    std::printf("\n");
    for (size_t i = 0; i < 10 && !gained.empty(); ++i) {
        const uint32_t id = gained[i * gained.size() / 10];
        std::printf("  %u %s\n", id, cmap::text_names()->name(64, id).c_str());
        for (const SkillCue& c : with_clip_marks(own[id], marked[id])) {
            const bool was = std::ranges::find(own[id], c) != own[id].end();
            std::printf("    %s %.2f s script %u %s:", was ? " " : "+", c.at, c.script, c.cue ? name(c.cue).c_str() : "(whole)");
            if (c.script)
                for (const Play& p : sounds_of(c.script, c.cue)) {
                    const ex::ScriptSound& s = script(c.script)->views[static_cast<size_t>(p.script)]->sounds[static_cast<size_t>(p.sound)];
                    std::printf(" %s%s %g", name(s.name).c_str(), s.loopMode == 1 ? " (loop)" : "", double(s.replayDelay.lo));
                }
            std::printf("\n");
        }
    }
    cmap::clear();
    CHECK(more[0] > 0);
}
