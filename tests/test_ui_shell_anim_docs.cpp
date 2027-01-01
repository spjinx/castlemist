/// @file
/// @brief Tests for the shell's animation document cards below the Slint surface
///        (castlemist/ui/shell_anim_docs.h): the sequence list and cards, the emote
///        rows, the bone scale rows, the viewer registry's choice, and the reading
///        session over the hand-built files of anim_docs_fixture.h.
///
/// No Slint and no window here: the bridge into the classic pane needs the running
/// app and is covered by the shell tour instead.

#include "test_framework.h"

#include "anim_docs_fixture.h"

#include "castlemist/ui/shell_anim_docs.h"
#include "castlemist/ui/shell_viewers.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

using namespace anim_docs_fixture;
namespace shell = castlemist::ui::shell;

namespace {

const char kDot[] = " \xC2\xB7 ";

cm::AnimSequenceStep action(uint32_t ms, float speed, uint32_t flags = 0) {
    cm::AnimSequenceStep s;
    s.hasAction = true;
    s.actionDuration = ms;
    s.animationSpeed = speed;
    s.flags = flags;
    return s;
}

cm::AnimSequenceTrigger trigger(uint8_t kind, uint32_t ms, uint32_t flags = 0) {
    cm::AnimSequenceTrigger t;
    t.trigger = kind;
    t.time = ms;
    t.flags = flags;
    return t;
}

/// "summon": a default variant of four action steps (6.08 s) with one trigger, and
/// "summonley" with no steps and a trigger.
cm::AnimSequence summon() {
    cm::AnimSequence q;
    q.sequence = tok("summon");
    cm::AnimSequenceData a;
    a.blendInTime = 0.25f;
    a.blendOutTime = 0.25f;
    a.steps = {action(1000, 0.5f), action(2000, 0.25f), action(250, 2.0f, 48), action(2830, 1.0f)};
    a.triggers = {trigger(3, 3250)};
    q.animationData.push_back(a);
    cm::AnimSequenceData b;
    b.token = tok("summonley");
    b.flags = 4;
    b.triggers = {trigger(4, 1000, 2)};
    cm::AnimSequenceChargeStage c;
    c.duration = 800;
    c.endingChargeLevel = 3;
    b.chargeStages = {c};
    q.animationData.push_back(b);
    return q;
}

ex::AnimSequencesDoc doc_of(std::vector<cm::AnimSequence> seqs) {
    ex::AnimSequencesDoc d;
    d.ok = true;
    d.sequences = std::move(seqs);
    for (const cm::AnimSequence& s : d.sequences) d.variants += s.animationData.size();
    return d;
}

} // namespace

// ------------------------------------------------------------- sequences --

CM_TEST(shell_anim_docs, sequence_list_filters_by_sequence_or_variant_name) {
    cm::AnimSequence other;
    other.sequence = tok("harden");
    other.animationData.resize(3);
    const ex::AnimSequencesDoc d = doc_of({other, summon()});
    const std::vector<shell::SeqListRow> all = shell::seq_list_rows(d, "");
    CHECK_EQ(all.size(), size_t(2));
    if (all.size() == 2) {
        CHECK_EQ(all[0].name, std::string("harden"));
        CHECK_EQ(all[0].variants, 3);
        CHECK_EQ(all[1].sequence, 1);
    }
    CHECK_EQ(shell::seq_list_summary(d, all), std::string("2 of 2 sequences") + kDot + "5 variants");
    // A variant's name finds its sequence; the case is ignored.
    const std::vector<shell::SeqListRow> byVariant = shell::seq_list_rows(d, "LEY");
    CHECK_EQ(byVariant.size(), size_t(1));
    if (!byVariant.empty()) CHECK_EQ(byVariant[0].name, std::string("summon"));
    CHECK_EQ(shell::seq_list_summary(d, byVariant), std::string("1 of 2 sequences") + kDot + "2 variants");
    CHECK(shell::seq_list_rows(d, "nothing").empty());
}

CM_TEST(shell_anim_docs, sequence_names_show_empty_slots) {
    // A template with an empty first slot (filled at run time) and one with a gap.
    CHECK_EQ(shell::seq_name(tok("summon")), std::string("summon"));
    CHECK_EQ(shell::seq_name(0), std::string("(none)"));
    const uint64_t gm = tok("gmrun") << 5;  // "_gmrun"
    CHECK_EQ(shell::seq_name(gm), std::string("?gmrun"));
}

CM_TEST(shell_anim_docs, a_card_shows_steps_triggers_and_blend) {
    const std::vector<shell::SeqCard> cards = shell::seq_cards(summon());
    CHECK_EQ(cards.size(), size_t(2));
    if (cards.size() != 2) return;
    const shell::SeqCard& a = cards[0];
    CHECK_EQ(a.name, std::string("(default)"));
    CHECK_EQ(a.facts, std::string("6.08 s") + kDot + "blend 0.25 s in / 0.25 s out");
    CHECK(a.flags.empty());
    CHECK(std::fabs(a.seconds - 6.08f) < 1e-4f);
    CHECK_EQ(a.segments.size(), size_t(4));
    if (a.segments.size() == 4) {
        CHECK_EQ(a.segments[0].label, std::string("1.00 s \xC3\x97") + "0.5");
        CHECK_EQ(a.segments[2].label, std::string("0.250 s \xC3\x97") + "2");
        CHECK_EQ(a.segments[3].label, std::string("2.83 s"));  // speed 1: no factor
        CHECK(std::fabs(a.segments[1].start - 1000.0f / 6080.0f) < 1e-5f);
        CHECK(std::fabs(a.segments[1].span - 2000.0f / 6080.0f) < 1e-5f);
    }
    CHECK_EQ(a.steps.size(), size_t(4));
    if (a.steps.size() == 4) {
        CHECK_EQ(a.steps[0].step, std::string("Action"));
        CHECK_EQ(a.steps[0].duration, std::string("1.00 s"));
        CHECK_EQ(a.steps[0].speed, std::string("0.5"));
        CHECK(a.steps[0].flags.empty());
        CHECK_EQ(a.steps[2].flags, std::string("48 (this step repeats)"));
        CHECK(a.steps[2].velocity.empty());
    }
    CHECK_EQ(a.markers.size(), size_t(1));
    if (!a.markers.empty()) {
        CHECK_EQ(a.markers[0].kind, 3);
        CHECK_FALSE(a.markers[0].outside);
        CHECK(std::fabs(a.markers[0].pos - 3250.0f / 6080.0f) < 1e-5f);
    }
    CHECK_EQ(a.chips.size(), size_t(1));
    if (!a.chips.empty()) {
        CHECK_EQ(a.chips[0].text, std::string("kind 3 @ 3.25 s"));
        CHECK(a.chips[0].tip.find("UNPROVEN") != std::string::npos);
    }

    // No steps: no bar segments, the trigger lies past the end, flags and charge shown.
    const shell::SeqCard& b = cards[1];
    CHECK_EQ(b.name, std::string("summonley"));
    CHECK_EQ(b.flags, std::string("flags 4"));
    CHECK(b.segments.empty());
    CHECK(b.steps.empty());
    CHECK_EQ(b.markers.size(), size_t(1));
    if (!b.markers.empty()) CHECK(b.markers[0].outside);
    if (!b.chips.empty()) CHECK_EQ(b.chips[0].text, std::string("kind 4 @ 1.00 s  f2"));
    CHECK_EQ(b.charge, std::string("Charge stages: 0.800 s to level 3"));
}

CM_TEST(shell_anim_docs, a_move_step_shows_its_velocity) {
    cm::AnimSequence q;
    q.sequence = tok("dodge");
    cm::AnimSequenceData d;
    cm::AnimSequenceStep m;
    m.hasMove = true;
    m.moveDuration = 400;
    m.animationSpeed = 1.0f;
    m.velocity[0] = 3.0f;
    m.velocity[1] = -1.0f;
    d.steps = {m};
    d.triggers = {trigger(1, 900)};  // past the 400 ms step
    q.animationData.push_back(d);
    const std::vector<shell::SeqCard> cards = shell::seq_cards(q);
    CHECK_EQ(cards.size(), size_t(1));
    if (cards.empty() || cards[0].steps.empty() || cards[0].segments.empty() || cards[0].markers.empty()) return;
    CHECK_EQ(cards[0].steps[0].step, std::string("Move"));
    CHECK_EQ(cards[0].steps[0].velocity, std::string("3, -1"));
    CHECK(cards[0].segments[0].move);
    CHECK(cards[0].markers[0].outside);
    CHECK(std::fabs(cards[0].markers[0].pos - 1.0f) < 1e-6f);
}

// ---------------------------------------------------------------- emotes --

CM_TEST(shell_anim_docs, emote_rows_scale_to_the_widest_timing) {
    const ex::EmotesDoc d = ex::read_emotes(emote_file(), emoteTemplate());
    CHECK(d.ok);
    if (!d.ok) return;
    const std::vector<shell::EmoteListRow> list = shell::emote_list_rows(d, "");
    CHECK_EQ(list.size(), size_t(2));
    if (list.size() == 2) {
        CHECK_EQ(list[0].name, std::string("shake"));
        CHECK_EQ(list[0].variants, 2);
        CHECK_EQ(list[1].variants, 0);
    }
    CHECK_EQ(shell::emote_list_rows(d, "WAV").size(), size_t(1));

    std::vector<uint32_t> asked;
    const auto rows = shell::emote_variant_rows(d.emotes[0], [&](uint32_t f) {
        asked.push_back(f);
        return f == kHumanRig ? std::string("Skeletons") : std::string();
    });
    CHECK_EQ(rows.size(), size_t(2));
    CHECK_EQ(asked.size(), size_t(2));
    if (rows.size() != 2) return;
    const shell::EmoteVariantRow& h = rows[0];
    CHECK_EQ(h.file, kHumanRig);
    CHECK_EQ(h.file_label, std::to_string(kHumanRig));
    CHECK_EQ(h.kind, std::string("Skeletons"));
    CHECK(std::fabs(h.intro - 1.0f / 6.0f) < 1e-6f);
    CHECK(std::fabs(h.loop - 0.5f) < 1e-6f);
    CHECK(std::fabs(h.outro - 2.0f / 6.0f) < 1e-6f);
    CHECK_EQ(h.total, std::string("6.00 s"));
    CHECK_EQ(h.parts, std::string("intro 1.00 s") + kDot + "loop 3.00 s" + kDot + "outro 2.00 s");
    CHECK_EQ(h.blend, std::string("0.25 / 0.5 s"));
    CHECK_EQ(h.start, std::string("7 ms"));
    CHECK_FALSE(h.one_shot);
    const shell::EmoteVariantRow& c = rows[1];
    CHECK(c.one_shot);
    CHECK(c.parts.find("one-shot") != std::string::npos);
    CHECK(std::fabs(c.intro - 500.0f / 6000.0f) < 1e-6f);  // on the same scale as the widest
    CHECK_EQ(c.total, std::string("1.00 s"));

    CHECK_EQ(shell::emote_list_rows(ex::EmotesDoc{}, "").size(), size_t(0));
}

// The clip names come from the token, not a model: candidates, and only for the parts
// some timing gives a duration (the game's "shake" has no loop or outro in any of its
// 20 timings).
CM_TEST(shell_anim_docs, emote_clip_line_names_candidates_for_timed_parts_only) {
    const ex::EmotesDoc d = ex::read_emotes(emote_file(), emoteTemplate());
    CHECK(d.ok);
    if (!d.ok || d.emotes.size() != 2) return;
    const std::string kHead = "Candidate clips (not matched to a model): ";
    CHECK_EQ(shell::emote_clip_line(d.emotes[0]), kHead + "intro shake04, loop shake08, outro shake12");
    cm::EmoteAnimation introOnly = d.emotes[0];
    for (cm::EmoteAnimation::Timing& t : introOnly.timings) t.loop = t.outro = 0;
    CHECK_EQ(shell::emote_clip_line(introOnly), kHead + "intro shake04");
    cm::EmoteAnimation loopOnly = introOnly;
    for (cm::EmoteAnimation::Timing& t : loopOnly.timings) t.intro = 0;
    loopOnly.timings[1].loop = 250;  // one timing is enough
    CHECK_EQ(shell::emote_clip_line(loopOnly), kHead + "loop shake08");
    cm::EmoteAnimation untimed = loopOnly;
    untimed.timings[1].loop = 0;
    CHECK_EQ(shell::emote_clip_line(untimed), std::string());
    CHECK_EQ(shell::emote_clip_line(d.emotes[1]), std::string());  // "wave": no timing at all
    cm::EmoteAnimation tired = d.emotes[0];
    tired.token |= 12ull << 60;
    CHECK_EQ(shell::emote_clip_line(tired), std::string("Candidate clip (not matched to a model): shake12"));
}

// ----------------------------------------------------------- bone scales --

CM_TEST(shell_anim_docs, bone_rows_list_regions_then_morphs) {
    const ex::BoneScaleDoc d = ex::read_bone_scales(bone_file(20));
    CHECK(d.ok);
    const std::vector<shell::BoneScaleRow> rows = shell::bone_scale_rows(d);
    // 2 regions with 2 bones each, the morph heading and one weight.
    CHECK_EQ(rows.size(), size_t(8));
    if (rows.size() != 8) return;
    CHECK(rows[0].kind == shell::BoneRowKind::Region);
    CHECK_EQ(rows[0].name, std::string("torso"));
    CHECK_EQ(rows[0].value, std::string("value 1"));
    CHECK_EQ(rows[0].range, std::string("2 bones"));
    CHECK(rows[1].kind == shell::BoneRowKind::Bone);
    CHECK_EQ(rows[1].name, std::string("spine"));
    CHECK_EQ(rows[1].value, std::string("0"));
    CHECK_EQ(rows[1].range, std::string("-1 \xE2\x80\xA6 1"));
    CHECK_EQ(rows[1].rotate, std::string("0.5, 0, 0"));
    CHECK_EQ(rows[1].scale, std::string("0, 1.25, 0"));
    CHECK_EQ(rows[1].translate, std::string("-0.45, 0, 0"));
    CHECK(rows[6].kind == shell::BoneRowKind::MorphHeading);
    CHECK(rows[7].kind == shell::BoneRowKind::Morph);
    CHECK_EQ(rows[7].name, std::string("belly"));
    CHECK_EQ(rows[7].value, std::string("0.75"));
    CHECK_EQ(shell::bone_scale_summary(d),
             std::string("Version 20") + kDot + "2 body regions" + kDot + "4 bones" + kDot + "1 morph weight");
    // Version 11: regions are numbered, there are no morph weights.
    const ex::BoneScaleDoc v11 = ex::read_bone_scales(bone_file(11, 1, 1));
    const std::vector<shell::BoneScaleRow> r11 = shell::bone_scale_rows(v11);
    CHECK_EQ(r11.size(), size_t(2));
    if (!r11.empty()) CHECK_EQ(r11[0].name, std::string("Region 1"));
    CHECK(shell::bone_scale_summary(v11).find("no morph weights") != std::string::npos);
}

// --------------------------------------------------------------- registry --

CM_TEST(shell_anim_docs, the_registry_picks_the_cards_and_the_graph) {
    shell::EntryFacts f;
    f.loaded = true;
    f.kind = PreviewKind::Text;
    f.anim = 2;
    f.anim_doc = 1;
    CHECK_EQ(std::string(shell::pick_viewer(f).id), std::string("anim.sequences"));
    f.anim_doc = 0;  // the anic file turned to its graph face
    const shell::ViewerSpec& graph = shell::pick_viewer(f);
    CHECK_EQ(std::string(graph.id), std::string("anim.graph"));
    CHECK(std::find(graph.actions.begin(), graph.actions.end(), "view.anim-sequences") != graph.actions.end());
    f.anim = 0;
    f.anim_doc = 2;
    CHECK_EQ(std::string(shell::pick_viewer(f).id), std::string("anim.emotes"));
    f.anim_doc = 3;
    CHECK_EQ(std::string(shell::pick_viewer(f).id), std::string("anim.bone-scales"));
    const shell::ViewerSpec* seq = shell::find_viewer("anim.sequences");
    CHECK(seq != nullptr);
    if (seq) {
        CHECK(seq->host == shell::ViewerHost::SlintCard);
        CHECK(std::find(seq->actions.begin(), seq->actions.end(), "view.anim-graph") != seq->actions.end());
    }
}

// --------------------------------------------------------------- session --

namespace {

/// A session whose results wait in a queue until the test, as the UI thread, pumps them.
struct Harness {
    std::mutex m;
    std::vector<std::function<void()>> posted;
    int changes = 0;
    std::shared_ptr<const nlohmann::json> tpl = std::make_shared<const nlohmann::json>([] {
        nlohmann::json t = animTemplate();
        const nlohmann::json e = emoteTemplate();
        t["chunks"]["anim"] = e["chunks"]["anim"];
        for (auto it = e["types"].begin(); it != e["types"].end(); ++it) t["types"][it.key()] = it.value();
        return t;
    }());
    bool no_template = false;
    std::unique_ptr<shell::AnimDocsSession> session;

    Harness() {
        shell::AnimDocsSession::Env env;
        env.post = [this](std::function<void()> f) {
            std::lock_guard<std::mutex> lock(m);
            posted.push_back(std::move(f));
        };
        env.tpl = [this] { return no_template ? nullptr : tpl; };
        env.changed = [this] { ++changes; };
        session = std::make_unique<shell::AnimDocsSession>(std::move(env));
    }
    void settle() {
        session->drain();
        std::vector<std::function<void()>> run;
        {
            std::lock_guard<std::mutex> lock(m);
            run.swap(posted);
        }
        for (auto& f : run) f();
    }
    const shell::AnimDocsState& s() const { return session->state(); }
    static std::shared_ptr<const std::vector<uint8_t>> bytes(std::vector<uint8_t> b) {
        return std::make_shared<const std::vector<uint8_t>>(std::move(b));
    }
};

} // namespace

CM_TEST(shell_anim_docs, session_reads_each_document_on_its_worker) {
    Harness h;
    h.session->open(1, 528464, Harness::bytes(anic_file()));
    CHECK_EQ(h.s().kind, 1);
    CHECK(h.s().loading);
    CHECK(h.s().sequences == nullptr);  // nothing is read on the calling thread
    h.settle();
    CHECK_FALSE(h.s().loading);
    CHECK(h.s().error.empty());
    CHECK(h.s().sequences != nullptr);
    if (h.s().sequences) CHECK_EQ(h.s().sequences->sequences.size(), size_t(1));

    h.session->open(2, 327396, Harness::bytes(emote_file()));
    h.settle();
    CHECK_EQ(h.s().kind, 2);
    CHECK(h.s().sequences == nullptr);
    CHECK(h.s().emotes != nullptr);
    if (h.s().emotes) CHECK_EQ(h.s().emotes->emotes.size(), size_t(2));

    h.session->open(3, 299714, Harness::bytes(bone_file(19)));
    h.settle();
    CHECK_EQ(h.s().kind, 3);
    CHECK(h.s().bones != nullptr);
    if (h.s().bones) CHECK_EQ(h.s().bones->version, 19);
    CHECK(h.session->idle());
}

CM_TEST(shell_anim_docs, session_drops_what_a_newer_entry_replaced) {
    Harness h;
    h.session->open(1, 1, Harness::bytes(anic_file()));
    h.session->open(3, 2, Harness::bytes(bone_file(20)));  // before the first result arrives
    h.settle();
    CHECK_EQ(h.s().kind, 3);
    CHECK_EQ(h.s().base, 2u);
    CHECK(h.s().sequences == nullptr);
    CHECK(h.s().bones != nullptr);
    h.session->open(2, 3, Harness::bytes(emote_file()));
    h.session->close();
    h.settle();
    CHECK_EQ(h.s().kind, 0);
    CHECK(h.s().emotes == nullptr);
}

// Two loose files in a row both have base 0: each applied file is its own document.
CM_TEST(shell_anim_docs, each_applied_file_is_a_new_document) {
    Harness h;
    shell::AnimDocEntry first;
    first.kind = 3;
    first.base = 0;
    first.bytes = Harness::bytes(bone_file(20));
    h.session->open(first.kind, first.base, first.bytes, 1);
    CHECK(shell::anim_doc_is_open(h.s(), first, 1));  // while it reads
    h.settle();
    CHECK_EQ(h.s().doc, uint64_t(1));
    CHECK(shell::anim_doc_is_open(h.s(), first, 1));  // the graph face and back: kept
    shell::AnimDocEntry second = first;
    second.bytes = Harness::bytes(bone_file(19, 1, 1, 0));
    CHECK_FALSE(shell::anim_doc_is_open(h.s(), second, 2));  // the next file, same base
    h.session->open(second.kind, second.base, second.bytes, 2);
    h.settle();
    CHECK(h.s().bones != nullptr);
    if (h.s().bones) CHECK_EQ(h.s().bones->version, 19);
    CHECK_EQ(h.s().doc, uint64_t(2));
    // Another kind or base, nothing to open, or a failed read: not open.
    shell::AnimDocEntry other = second;
    other.base = 7;
    CHECK_FALSE(shell::anim_doc_is_open(h.s(), other, 2));
    CHECK_FALSE(shell::anim_doc_is_open(h.s(), shell::AnimDocEntry{}, 2));
    h.session->open(3, 0, Harness::bytes(bone_file(21)), 3);
    h.settle();
    second.bytes = Harness::bytes(bone_file(21));
    CHECK_FALSE(shell::anim_doc_is_open(h.s(), second, 3));
}

// A template loaded after a read replaces the old one at the next read, and a document
// read with the old one is not "open" for the new one.
CM_TEST(shell_anim_docs, a_new_template_replaces_the_old_one) {
    Harness h;
    const std::shared_ptr<const nlohmann::json> good = h.tpl;
    h.tpl = std::make_shared<const nlohmann::json>(animTemplate());  // no emote chunk: outdated
    shell::AnimDocEntry e;
    e.kind = 2;
    e.base = 327396;
    e.bytes = Harness::bytes(emote_file());
    e.tpl = h.tpl;
    h.session->open(e.kind, e.base, e.bytes, 1);
    h.settle();
    CHECK_FALSE(h.s().error.empty());
    CHECK(h.s().tpl == h.tpl);
    h.tpl = good;  // the corrected template is loaded
    e.tpl = good;
    CHECK_FALSE(shell::anim_doc_is_open(h.s(), e, 1));
    h.session->open(e.kind, e.base, e.bytes, 2);
    h.settle();
    CHECK(h.s().error.empty());
    CHECK(h.s().tpl == good);
    CHECK(h.s().emotes != nullptr);
    if (h.s().emotes) CHECK_EQ(h.s().emotes->emotes.size(), size_t(2));
    CHECK(shell::anim_doc_is_open(h.s(), e, 2));
    // Read with one template, asked about another: read again.
    shell::AnimDocEntry newer = e;
    newer.tpl = std::make_shared<const nlohmann::json>(*good);
    CHECK_FALSE(shell::anim_doc_is_open(h.s(), newer, 2));
    // No template named (none loaded): what is open stays open.
    newer.tpl = nullptr;
    CHECK(shell::anim_doc_is_open(h.s(), newer, 2));
}

CM_TEST(shell_anim_docs, session_says_why_a_document_did_not_read) {
    Harness h;
    h.no_template = true;
    h.session->open(1, 1, Harness::bytes(anic_file()));
    h.settle();
    CHECK_FALSE(h.s().loading);
    CHECK(h.s().error.find("template") != std::string::npos);
    // A bone scale file needs no template.
    h.session->open(3, 2, Harness::bytes(bone_file(20)));
    h.settle();
    CHECK(h.s().error.empty());
    // A broken file says what is wrong.
    h.session->open(3, 3, Harness::bytes(bone_file(21)));
    h.settle();
    CHECK(h.s().error.find("21") != std::string::npos);
    CHECK(h.s().bones != nullptr);
}
