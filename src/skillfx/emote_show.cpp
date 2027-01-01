#include "castlemist/skillfx/emote_show.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace castlemist::skillfx {

namespace {

constexpr double kShortLook = 1.0;     ///< of an effect with no known length
constexpr double kLongLook = 60.0;     ///< a finisher's model may go on for a long time
constexpr double kLongestAfter = 5.0;
constexpr const char* kDots = "\xE2\x80\xA6";

bool seen_or_heard(const SkillPart& p) { return p.model || p.sound || !p.cues.empty() || p.picture || glows(p) || p.shake; }

double length_of(const SkillPart& p, const TimelineOptions& o) {
    double s = o.length ? o.length(p) : -1.0;
    if (p.last_ms) return p.last_ms / 1000.0;
    for (const auto& [name, delay] : p.cues) s = std::max(s, static_cast<double>(delay));
    return std::min(s >= 0 ? s / (p.speed > 0 ? static_cast<double>(p.speed) : 1.0) : kShortLook, kLongLook);
}

}  // namespace

const char* act_clip_word(ActClip::Kind kind) {
    static constexpr const char* kWords[] = {"Start", "Goes round", "End", "The move", "Lies on the ground", "Dies"};
    return kWords[kind];
}

ActClip::Kind act_clip_kind(uint64_t name) {
    switch (name >> 60) {
        case 4: return ActClip::Start;
        case 8: return ActClip::Round;
        case 12: return ActClip::End;
    }
    return ActClip::Whole;
}

int ActShow::round_at(double s) const {
    if (!loops || round <= 0 || s < round_begin) return -1;
    const int n = static_cast<int>(std::floor((s - round_begin) / round + 1e-9));
    return n < rounds ? n : -1;
}

double ActShow::bar_total() const { return show.total - (loops ? (rounds - 1) * round : 0.0); }

double ActShow::to_bar(double s) const {
    s = std::clamp(s, 0.0, show.total);
    if (!loops || s < round_begin) return s;
    if (const int n = round_at(s); n >= 0) return s - n * round;
    return s - (rounds - 1) * round;
}

double ActShow::from_bar(double s) const {
    s = std::clamp(s, 0.0, bar_total());
    return !loops || s < round_begin + round ? s : s + (rounds - 1) * round;
}

std::vector<EmoteEffect> effects_for(const BookEmote& emote, int race, int sex) {
    std::vector<EmoteEffect> out;
    for (const EmoteEffect& e : emote.effects)
        if (e.fits(race, sex)) out.push_back(e);
    return out;
}

ActShow act_show(const ActOrder& order, std::vector<ActClip> clips, const TimelineOptions& options) {
    ActShow out;
    SkillShow::Cast cast;
    SkillTimeline& line = cast.line;
    extract::SkillPlan& plan = line.plan;
    // One clip that goes round by the game's table; else the part that says so in its name.
    if (!order.finisher && clips.size() == 1 && clips[0].kind == ActClip::Whole && order.goes_round) clips[0].kind = ActClip::Round;
    double at = 0, in_clips = 0;
    for (const ActClip& c : clips) {
        int times = 1;
        double seconds = c.seconds, from = in_clips;
        if (c.kind == ActClip::Round && c.seconds > 0.05 && !out.loops) {
            out.loops = true;
            out.round_begin = at, out.round = c.seconds, out.rounds = times = std::max(order.rounds, 1);
        }
        if (c.kind == ActClip::Lies) seconds = kLiesBefore;
        for (int n = 0; n < times; ++n) {
            // A body that lies there breathes on: its clip starts over when it is short.
            for (double left = seconds; left > 1e-9;) {
                const double now = c.seconds > 0.05 ? std::min(left, c.seconds) : left;
                plan.runs.push_back({at, at + now, from, c.seconds > 0.05 ? 1.0 : 0.0});
                at += now, left -= now;
            }
        }
        in_clips += c.seconds;
    }
    out.body_ends = at;

    const double start = order.finisher ? kLiesBefore : 0.0;
    const auto add = [&](const SkillPart& part, double begin, bool held, bool fades, const std::array<float, 3>& from) {
        if (!seen_or_heard(part)) return;
        SkillItem i;
        i.part = static_cast<int>(line.parts.size());
        i.begin = begin + part.delay_ms / 1000.0;
        i.end = held ? std::max(i.begin, at > 0 ? at : i.begin + kShortLook) : i.begin + length_of(part, options);
        // The end of an emote stops every effect of it. One that is as long as its clip and does not fade plays on to its end.
        const bool cut = !order.finisher && !held && at > 0 && i.end > at && (fades || part.last_ms);
        if (cut) i.end = std::max(i.begin, at);
        i.stopped = held || cut;
        i.fades = i.stopped && fades;
        i.on = On::Caster;
        i.from = from;
        line.parts.push_back(part);
        line.items.push_back(i);
    };
    if (order.finisher)
        for (const FinisherEffect& e : order.how.effects) add(e.part, start + e.begin_ms / 1000.0, false, false, {});
    else
        for (const EmoteEffect& e : effects_for(order.emote, order.race, order.sex)) add(e.part, 0, e.held, e.fades, e.from);
    std::ranges::stable_sort(line.items, {}, &SkillItem::begin);

    double total = at;
    for (const SkillItem& i : line.items) {
        const SkillPart& p = line.parts[static_cast<size_t>(i.part)];
        total = std::max(total, i.end + (options.after ? std::clamp(options.after(p, i), 0.0, kLongestAfter) : 0.0));
        if (p.model || p.picture) line.marks.push_back({MarkKind::Effect, i.begin});
        if (p.sound || !p.cues.empty()) line.marks.push_back({MarkKind::Sound, i.begin});
    }
    if (order.finisher && !plan.runs.empty() && total > at) {   // the dead stay where they fell
        plan.runs.push_back({at, total, in_clips, 0.0});
        at = total;
    }
    plan.total = plan.runs.empty() ? 0.0 : at;
    line.total = line.cast_end = total;
    cast.end = total;
    out.show.marks = line.marks;
    out.show.total = total;
    out.show.casts.push_back(std::move(cast));
    out.clips = std::move(clips);
    return out;
}

// -------------------------------------------------------------- the words --

std::string emote_text_words(const std::string& text) {
    if (text == "(new string)") return {};
    std::string s = text;
    const auto trim = [&] {
        while (!s.empty() && s.front() == ' ') s.erase(0, 1);
        while (!s.empty() && s.back() == ' ') s.pop_back();
    };
    trim();
    if (s.starts_with(kDots)) s.erase(0, 3);
    else if (s.starts_with("...")) s.erase(0, 3);
    trim();
    if (s.size() > 1 && s.back() == '.' && s[s.size() - 2] != '.') s.pop_back();
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

std::string emote_command(const std::string& text) {
    if (!text.starts_with('/')) return {};
    size_t n = 1;
    while (n < text.size() && std::isalnum(static_cast<unsigned char>(text[n]))) ++n;
    return n > 1 ? text.substr(0, n) : std::string();
}

std::string emote_clip_words(const std::string& clip_name) {
    std::string s = clip_name;
    while (!s.empty() && std::isdigit(static_cast<unsigned char>(s.back()))) s.pop_back();
    // "ugh...": the weapon, the way it stands (ground, water, down) and the kind of move, a letter each.
    if (s.size() >= 6 && std::string("gwdm").find(s[1]) != std::string::npos && std::string("eahmcdt").find(s[2]) != std::string::npos) s.erase(0, 3);
    std::string out;
    for (const char c : s) {
        const char w = c == '_' ? ' ' : c;
        if (w != ' ' || (!out.empty() && out.back() != ' ')) out += w;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (!out.empty()) out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
    return out;
}

}  // namespace castlemist::skillfx
