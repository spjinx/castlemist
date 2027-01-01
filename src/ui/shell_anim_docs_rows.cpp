/// @file
/// @brief The animation document cards' rows: sequences, emotes and bone scales
///        (castlemist/ui/shell_anim_docs.h). Pure.

#include "castlemist/ui/shell_anim_docs.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "castlemist/extract/anim_view.h"

namespace castlemist::ui::shell {
namespace {

namespace cm = castlemist::model;
namespace ex = castlemist::extract;

const char kDot[] = " \xC2\xB7 ";  // a middle dot between facts

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool contains(const std::string& text, const std::string& lowered_filter) {
    return lowered_filter.empty() || lower(text).find(lowered_filter) != std::string::npos;
}

std::string fmt(const char* f, double v) {
    char b[64];
    std::snprintf(b, sizeof b, f, v);
    return b;
}

std::string hex64(uint64_t v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%016llx", static_cast<unsigned long long>(v));
    return b;
}

/// "1,854"
std::string grouped(size_t n) {
    std::string s = std::to_string(n);
    for (int at = static_cast<int>(s.size()) - 3; at > 0; at -= 3) s.insert(static_cast<size_t>(at), ",");
    return s;
}

std::string count(size_t n, const char* one, const char* many) { return grouped(n) + " " + (n == 1 ? one : many); }

/// Seconds from stored milliseconds: three decimals under a second, two above ("0.250 s", "2.83 s").
std::string secs(double ms) {
    const double s = ms / 1000.0;
    return fmt(std::fabs(s) < 1.0 ? "%.3f s" : "%.2f s", s);
}

/// Seconds as stored floats ("0.25 s").
std::string fsecs(float s) { return fmt("%g", s) + " s"; }

std::string num(float v) {
    if (v == 0.0f) return "0";  // and -0
    return fmt("%.4g", v);
}

std::string vec3(const std::array<float, 3>& v) { return num(v[0]) + ", " + num(v[1]) + ", " + num(v[2]); }

} // namespace

std::string anim_token_name(uint64_t token) {
    std::string s = cm::labelName64(token);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s.empty() ? hex64(token) : s;
}

std::string seq_name(uint64_t sequence) {
    if (!sequence) return "(none)";
    std::string s = cm::labelName64(sequence);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    if (s.empty()) return hex64(sequence);
    for (char& c : s)
        if (c == ' ') c = '?';
    return s;
}

// ------------------------------------------------------------- sequences --

std::vector<SeqListRow> seq_list_rows(const ex::AnimSequencesDoc& doc, const std::string& filter) {
    std::vector<SeqListRow> out;
    const std::string f = lower(filter);
    for (size_t i = 0; i < doc.sequences.size(); ++i) {
        const cm::AnimSequence& s = doc.sequences[i];
        SeqListRow r;
        r.sequence = static_cast<int>(i);
        r.name = seq_name(s.sequence);
        r.variants = static_cast<int>(s.animationData.size());
        bool keep = contains(r.name, f);
        for (size_t k = 0; !keep && k < s.animationData.size(); ++k)
            keep = s.animationData[k].token && contains(anim_token_name(s.animationData[k].token), f);
        if (keep) out.push_back(std::move(r));
    }
    return out;
}

std::string seq_list_summary(const ex::AnimSequencesDoc& doc, const std::vector<SeqListRow>& rows) {
    size_t variants = 0;
    for (const SeqListRow& r : rows) variants += static_cast<size_t>(r.variants);
    return grouped(rows.size()) + " of " + count(doc.sequences.size(), "sequence", "sequences") + kDot +
           count(variants, "variant", "variants");
}

std::vector<SeqCard> seq_cards(const cm::AnimSequence& sequence) {
    std::vector<SeqCard> out;
    for (size_t v = 0; v < sequence.animationData.size(); ++v) {
        const cm::AnimSequenceData& d = sequence.animationData[v];
        SeqCard c;
        c.variant = static_cast<int>(v);
        c.name = d.token ? anim_token_name(d.token) : std::string("(default)");
        double total = 0;
        for (const cm::AnimSequenceStep& s : d.steps) total += ex::sequence_step_ms(s);
        c.seconds = static_cast<float>(total / 1000.0);
        c.facts = secs(total) + kDot + "blend " + fsecs(d.blendInTime) + " in / " + fsecs(d.blendOutTime) + " out";
        if (d.flags) c.flags = "flags " + std::to_string(d.flags);
        double at = 0;
        for (size_t k = 0; k < d.steps.size(); ++k) {
            const cm::AnimSequenceStep& s = d.steps[k];
            const uint32_t ms = ex::sequence_step_ms(s);
            if (total > 0) {
                SeqSegment g;
                g.start = static_cast<float>(at / total);
                g.span = static_cast<float>(ms / total);
                g.label = secs(ms);
                if (s.animationSpeed != 1.0f) g.label += " \xC3\x97" + num(s.animationSpeed);
                g.move = s.hasMove && !s.hasAction;
                c.segments.push_back(std::move(g));
            }
            at += ms;
            SeqStepRow r;
            r.index = std::to_string(k + 1);
            r.step = s.hasAction && s.hasMove ? "Action + move" : s.hasMove ? "Move" : s.hasAction ? "Action" : "None";
            r.type = std::to_string(s.type);
            r.duration = secs(ms);
            r.speed = num(s.animationSpeed);
            if (s.hasMove) r.velocity = num(s.velocity[0]) + ", " + num(s.velocity[1]);
            if (s.flags) r.flags = std::to_string(s.flags);
            if (const std::string says = ex::sequence_flags_text(s.flags); !says.empty()) r.flags += " (" + says + ")";
            c.steps.push_back(std::move(r));
        }
        for (const cm::AnimSequenceTrigger& t : d.triggers) {
            SeqMarker m;
            m.kind = t.trigger;
            m.outside = t.time > total + 0.5;
            m.pos = total > 0 ? static_cast<float>(std::min<double>(t.time, total) / total) : 0.0f;
            if (total <= 0 && t.time > 0) m.outside = true;
            c.markers.push_back(m);
            SeqChip chip;
            chip.kind = t.trigger;
            chip.text = "kind " + std::to_string(t.trigger) + " @ " + secs(t.time);
            chip.tip = "Trigger number " + std::to_string(t.trigger) + " at " + std::to_string(t.time) + " ms" +
                       (t.flags ? ", flags " + std::to_string(t.flags) : std::string()) +
                       (m.outside ? ", after the last step ends" : std::string()) + ". ";
            if (const std::string says = ex::sequence_trigger_text(t.trigger); !says.empty())
                chip.tip += "Here " + says + ".";
            else if (t.trigger >= 3 && t.trigger <= 5)
                chip.tip += "Probably a hit (UNPROVEN).";
            else
                chip.tip += "What the number means is UNPROVEN.";
            if (t.flags) chip.text += "  f" + std::to_string(t.flags);
            c.chips.push_back(std::move(chip));
        }
        if (!d.chargeStages.empty()) {
            c.charge = "Charge stages: ";
            for (size_t k = 0; k < d.chargeStages.size(); ++k) {
                if (k) c.charge += ", ";
                c.charge += secs(d.chargeStages[k].duration) + " to level " + std::to_string(d.chargeStages[k].endingChargeLevel);
            }
        }
        out.push_back(std::move(c));
    }
    return out;
}

// ---------------------------------------------------------------- emotes --

std::vector<EmoteListRow> emote_list_rows(const ex::EmotesDoc& doc, const std::string& filter) {
    std::vector<EmoteListRow> out;
    const std::string f = lower(filter);
    for (size_t i = 0; i < doc.emotes.size(); ++i) {
        const cm::EmoteAnimation& e = doc.emotes[i];
        EmoteListRow r;
        r.emote = static_cast<int>(i);
        r.name = anim_token_name(e.token);
        r.variants = static_cast<int>(e.timings.size());
        if (contains(r.name, f)) out.push_back(std::move(r));
    }
    return out;
}

std::vector<EmoteVariantRow> emote_variant_rows(const cm::EmoteAnimation& emote,
                                                const std::function<std::string(uint32_t)>& kind_of_file) {
    std::vector<EmoteVariantRow> out;
    double widest = 0;
    for (const cm::EmoteAnimation::Timing& t : emote.timings)
        widest = std::max(widest, double(t.intro) + double(t.loop) + double(t.outro));
    for (const cm::EmoteAnimation::Timing& t : emote.timings) {
        EmoteVariantRow r;
        r.file = t.modelFileId;
        r.file_label = t.modelFileId ? std::to_string(t.modelFileId) : std::string("(none)");
        if (kind_of_file && t.modelFileId) r.kind = kind_of_file(t.modelFileId);
        if (widest > 0) {
            r.intro = static_cast<float>(t.intro / widest);
            r.loop = static_cast<float>(t.loop / widest);
            r.outro = static_cast<float>(t.outro / widest);
        }
        r.one_shot = t.loop == 0;
        r.total = secs(double(t.intro) + double(t.loop) + double(t.outro));
        r.parts = "intro " + secs(t.intro) + kDot + (r.one_shot ? std::string("no loop (one-shot)") : "loop " + secs(t.loop)) +
                  kDot + "outro " + secs(t.outro);
        r.blend = num(t.blendIn) + " / " + num(t.blendOut) + " s";
        r.start = std::to_string(t.startOffset) + " ms";
        out.push_back(std::move(r));
    }
    return out;
}

std::string emote_clip_line(const cm::EmoteAnimation& emote) {
    bool intro = false, loop = false, outro = false;
    for (const cm::EmoteAnimation::Timing& t : emote.timings) {
        intro = intro || t.intro;
        loop = loop || t.loop;
        outro = outro || t.outro;
    }
    if (!intro && !loop && !outro) return {};
    const ex::EmoteClips c = ex::emote_clips(emote.token);
    if (c.single) return "Candidate clip (not matched to a model): " + anim_token_name(c.single);
    std::string parts;
    const auto add = [&](bool on, const char* part, uint64_t token) {
        if (!on) return;
        if (!parts.empty()) parts += ", ";
        parts += std::string(part) + " " + anim_token_name(token);
    };
    add(intro, "intro", c.intro);
    add(loop, "loop", c.loop);
    add(outro, "outro", c.outro);
    return "Candidate clips (not matched to a model): " + parts;
}

// ----------------------------------------------------------- bone scales --

std::vector<BoneScaleRow> bone_scale_rows(const ex::BoneScaleDoc& doc) {
    std::vector<BoneScaleRow> out;
    for (size_t i = 0; i < doc.regions.size(); ++i) {
        const ex::BoneScaleRegion& g = doc.regions[i];
        BoneScaleRow r;
        r.kind = BoneRowKind::Region;
        r.name = g.name ? anim_token_name(g.name) : "Region " + std::to_string(i + 1);
        r.value = "value " + num(g.value);
        r.range = count(g.bones.size(), "bone", "bones");
        out.push_back(std::move(r));
        for (const ex::BoneScaleBone& b : g.bones) {
            BoneScaleRow s;
            s.kind = BoneRowKind::Bone;
            s.name = anim_token_name(b.name);
            s.value = std::to_string(b.flags);
            s.range = num(b.min) + " \xE2\x80\xA6 " + num(b.max);
            s.rotate = vec3(b.rotate);
            s.scale = vec3(b.scale);
            s.translate = vec3(b.translate);
            out.push_back(std::move(s));
        }
    }
    if (!doc.morphs.empty()) {
        BoneScaleRow h;
        h.kind = BoneRowKind::MorphHeading;
        h.name = "Morph weights";
        h.range = count(doc.morphs.size(), "weight", "weights");
        out.push_back(std::move(h));
        for (const ex::BoneScaleMorph& m : doc.morphs) {
            BoneScaleRow r;
            r.kind = BoneRowKind::Morph;
            r.name = anim_token_name(m.name);
            r.value = num(m.value);
            out.push_back(std::move(r));
        }
    }
    return out;
}

std::string bone_scale_summary(const ex::BoneScaleDoc& doc) {
    return "Version " + std::to_string(doc.version) + kDot + count(doc.regions.size(), "body region", "body regions") +
           kDot + count(doc.bones, "bone", "bones") + kDot +
           (doc.morphs.empty() ? std::string("no morph weights") : count(doc.morphs.size(), "morph weight", "morph weights"));
}

} // namespace castlemist::ui::shell
