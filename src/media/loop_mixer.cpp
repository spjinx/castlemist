/// @file
/// @brief LoopMix and LoopPlayer (castlemist/media/loop_mixer.h).

#include "castlemist/media/loop_mixer.h"

#include "castlemist/media/reverb.h"
#include "castlemist/media/sound_deck.h"

#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <map>
#include <mutex>
#include <random>
#include <thread>
#include <utility>

namespace castlemist::snd {

namespace {

constexpr float kGlideSeconds = 0.08f;   // the time constant of a volume change
constexpr float kSilent = 1.0f / 8192;   // the echo ends here once it is off
/// The shortest fades: a loop is joined in its middle, a clip that comes now and then at its start.
constexpr float kLeastFadeIn = 0.05f, kLeastClipFadeIn = 0.005f, kLeastFadeOut = 0.05f;
constexpr size_t kMostFading = 24;       // more voices than that on their way out: the others go at once
constexpr float kLeadSeconds = 4.0f;     // so long before it is due a file is asked for (needs)
constexpr size_t kMostDecks = 2048;      // voices whose last files are remembered
constexpr size_t kFilterStep = 32;       // frames between two settings of the low filter
/// The low filter comes in over this much of its number: below it the sound is untouched.
constexpr float kDullFrom = 0.002f, kDullWhole = 0.02f;
constexpr float kHalfPi = 1.57079633f;
constexpr float kDamp = 1.41421356f;     // the filters have no peak
constexpr float kLeastTurn = 0.1f;       // seconds until a sound that found no room tries again, at least
/// How far a sound beside the listener leaves the other ear: a hard left or right is unpleasant.
constexpr float kPanWidth = 0.8f;

float unit(float v, float lo, float hi, float bad) { return std::isfinite(v) ? std::clamp(v, lo, hi) : bad; }

bool usable(const LoopTake& t) {
    if (!t.pcm) return t.id != 0;
    return t.pcm->channels >= 1 && t.pcm->channels <= 8 && t.pcm->sampleRate > 0 &&
           t.pcm->samples.size() >= t.pcm->channels;
}

/// Full scale is never passed: straight up to 0.8, then ever flatter towards 1.
float soft_limit(float x) {
    const float a = std::fabs(x);
    if (a <= 0.8f) return x;
    return std::copysign(0.8f + 0.2f * std::tanh((a - 0.8f) / 0.2f), x);
}

/// What a voice's file is known by from one set() to the next.
uint64_t name_of(const std::vector<LoopTake>& takes, size_t i) { return takes[i].id ? takes[i].id : uint64_t(1) << 32 | i; }

} // namespace

float dull_cutoff(float dull) { return dull > 0 ? -8000.0f * std::log10(std::min(dull, 0.99f)) : 24000.0f; }
float thin_cutoff(float thin) { return thin > 0 ? -8000.0f * std::log10(1.0f - std::min(thin, 0.99f)) : 0.0f; }

struct LoopMix::Impl {
    struct Live {
        LoopVoice v;
        int take = -1, next = -1;   ///< in v.takes: the one that plays or is due, and the one after it
        std::shared_ptr<const Pcm> pcm;          ///< of `take`; null: not here yet
        float volume = 1, pitch = 1;             ///< drawn for this play, the file's own volume in it
        double at = 0;       ///< the place in the clip, in its frames
        double wait = 0;     ///< output frames of silence still to go
        double join = 0;     ///< where in the clip a new loop begins, 0 .. 1
        double begin = 0;    ///< ... or a voice with a set start, in seconds
        float left = 0, right = 0;               ///< the volume now
        float wantLeft = 0, wantRight = 0;
        float send = 0, wantSend = 0;            ///< into the echo, `gain` in it
        float fade = 0, fadeStep = 0;            ///< 0 .. 1, and what it changes by each frame
        float around = 0, wantAround = 0;        ///< the part that is as recorded, `gain` in it
        bool wanted = true, over = false;
        bool sounding = false;                   ///< a play is on
        float dull = 0, thin = 0;                ///< the filters now, without the water
        /// One filter: its two memories for each side, how much of it is heard, and its numbers.
        struct Filter { float memory[2][2] = {}; float wet = 0, a1 = 0, a2 = 0, a3 = 0; };
        Filter low, high;
        size_t frames() const { return pcm->samples.size() / pcm->channels; }
    };
    /// What a voice's files did, kept while it is away.
    struct Memory {
        SoundDeck deck;
        std::vector<uint64_t> names;
        uint64_t due = 0;           ///< the file picked but not played when it went
        uint64_t used = 0;
    };
    double rate;
    float glide;
    std::minstd_rand rng;
    std::vector<Live> live;
    std::map<uint64_t, Memory> memory;
    uint64_t sets = 0;
    float water = 0, waterStep = 0;   ///< 0 above the water, 1 below it
    std::vector<float> sum;
    // The echo: null while off. Its level glides, so switching does not click.
    std::unique_ptr<Reverb> reverb;
    float level = 0, wantLevel = 0;
    std::vector<float> sent, echo;

    Impl(unsigned r, uint32_t seed)
        : rate(std::clamp(r, 8000u, 192000u)), glide(1.0f - std::exp(-1.0f / (kGlideSeconds * static_cast<float>(rate)))), rng(seed) {}

    float between(float lo, float hi) {
        if (!(hi > lo)) return lo;
        return std::uniform_real_distribution<float>(lo, hi)(rng);
    }

    void aim(Live& l) {
        const float g = unit(l.v.gain, 0.0f, 1.0f, 0.0f);
        l.wantSend = g * unit(l.v.send, 0.0f, 1.0f, 0.0f);
        l.wantAround = 0;
        if (l.v.flat) {
            l.wantLeft = l.wantRight = g;
            return;
        }
        // Equal power: the middle is 0.71 in both ears, a side 1 in one of them.
        const float a = (unit(l.v.pan, -1.0f, 1.0f, 0.0f) * kPanWidth + 1.0f) * 0.5f * kHalfPi;
        const float around = unit(l.v.around, 0.0f, 1.0f, 0.0f);
        l.wantLeft = g * std::cos(a) * (1.0f - around);
        l.wantRight = g * std::sin(a) * (1.0f - around);
        l.wantAround = g * 0.70710678f * around;
    }

    /// How many voices sound: all, and those of the group of @p l.
    std::pair<size_t, size_t> sounding(const Live& l) const {
        std::pair<size_t, size_t> n;
        for (const Live& o : live)
            if (o.sounding && !o.over) ++n.first, n.second += o.v.group == l.v.group;
        return n;
    }

    /// The place of the file named @p name, or -1.
    static int place_of(const std::vector<LoopTake>& takes, uint64_t name) {
        for (size_t i = 0; i < takes.size(); ++i)
            if (name_of(takes, i) == name) return static_cast<int>(i);
        return -1;
    }

    /// The voice's memory for the files it has now.
    Memory& memory_of(const Live& l) {
        Memory& mine = memory[l.v.key];
        mine.used = sets;
        std::vector<uint64_t> names;
        for (size_t i = 0; i < l.v.takes.size(); ++i) names.push_back(name_of(l.v.takes, i));
        if (names != mine.names) {
            std::vector<int> to;
            for (const uint64_t n : mine.names) to.push_back(place_of(l.v.takes, n));
            if (!mine.names.empty()) mine.deck.move(to, names.size());
            mine.names = std::move(names);
        }
        return mine;
    }

    int pick(const Live& l) {
        std::vector<double> weights;
        for (const LoopTake& t : l.v.takes) weights.push_back(unit(t.weight, 0.0f, 1e6f, 0.0f));
        return memory_of(l).deck.next(weights, l.v.order, rng);
    }

    float draw(float lo, float hi, int bias) {
        return hi > lo ? draw_between(lo, hi, bias, [this] { return between(0, 1); }) : lo;
    }

    /// Clip @p take is the one that plays now, at a volume and a pitch of its own, and the one after it is picked.
    void begin(Live& l, int take) {
        l.take = take;
        const LoopTake& t = l.v.takes[static_cast<size_t>(take)];
        l.pcm = t.pcm;
        l.volume = unit(t.volume, 0.0f, 4.0f, 1.0f) * unit(draw(l.v.volumeMin, l.v.volumeMax, l.v.volumeBias), 0.0f, 4.0f, 1.0f);
        l.pitch = unit(draw(l.v.pitchMin, l.v.pitchMax, l.v.pitchBias), 0.25f, 4.0f, 1.0f);
        l.at = 0;
        l.next = l.v.takes.size() > 1 ? pick(l) : take;
    }

    /// Its files are now those of @p takes: what plays goes on.
    void take_over(Live& l, const std::vector<LoopTake>& takes) {
        const auto name = [&](int i) { return i >= 0 ? name_of(l.v.takes, static_cast<size_t>(i)) : 0; };
        const uint64_t now = name(l.take), next = name(l.next);
        l.v.takes = takes;
        l.take = place_of(takes, now);
        l.next = place_of(takes, next);
        if (l.next < 0) l.next = pick(l);
        if (l.take < 0 && !l.pcm) begin(l, l.next);   // the one it waited for does not play at all
        else if (!l.pcm) l.pcm = takes[static_cast<size_t>(l.take)].pcm;
    }

    /// The fade towards full volume or silence. @p longest: of a way out.
    void set_fade(Live& l, float longest = 3600) {
        const float in = std::max(unit(l.v.fadeIn, 0.0f, 60.0f, 0.0f), l.v.loop ? kLeastFadeIn : kLeastClipFadeIn);
        const float out = std::max(std::min(unit(l.v.fadeOut, 0.0f, 60.0f, 0.0f), longest), kLeastFadeOut);
        l.fadeStep = 1.0f / ((l.wanted ? in : -out) * static_cast<float>(rate));
    }

    /// Filter @p f of strength @p x, which cuts at @p hz.
    void tune(Live::Filter& f, float x, float hz) {
        const float before = f.wet;
        f.wet = std::clamp((x - kDullFrom) / (kDullWhole - kDullFrom), 0.0f, 1.0f);
        if (f.wet <= 0) return;
        if (before <= 0) f.memory[0][0] = f.memory[0][1] = f.memory[1][0] = f.memory[1][1] = 0;
        const float g = std::tan(2 * kHalfPi * std::min(hz / static_cast<float>(rate), 0.45f));
        f.a1 = 1.0f / (1.0f + g * (g + kDamp));
        f.a2 = g * f.a1;
        f.a3 = g * f.a2;
    }
    /// Both filters, with this much water, after @p frames more on the way to what the voice wants.
    void tune(Live& l, float under, size_t frames) {
        const float way = frames ? 1.0f - std::pow(1.0f - glide, static_cast<float>(frames)) : 1.0f;
        l.dull += (unit(l.v.dull, 0.0f, 0.99f, 0.0f) - l.dull) * way;
        l.thin += (unit(l.v.thin, 0.0f, 0.99f, 0.0f) - l.thin) * way;
        const float dull = join_filters(l.dull, unit(l.v.waterDull, 0.0f, 0.99f, 0.0f) * under);
        tune(l.low, dull, dull_cutoff(dull));
        tune(l.high, l.thin, thin_cutoff(l.thin));
    }
    static float filter(Live::Filter& f, bool high, int side, float x) {
        float* m = f.memory[side];
        const float v3 = x - m[1], v1 = f.a1 * m[0] + f.a2 * v3, v2 = m[1] + f.a2 * m[0] + f.a3 * v3;
        m[0] = 2 * v1 - m[0];
        m[1] = 2 * v2 - m[1];
        return x + ((high ? x - kDamp * v1 - v2 : v2) - x) * f.wet;
    }

    double pause(const LoopVoice& v) {
        const float lo = unit(v.waitMin, 0.0f, 3600.0f, 0.0f), hi = unit(v.waitMax, lo, 3600.0f, lo);
        return between(lo, hi) * rate;
    }

    /// How much water there is @p frames from now.
    float under(size_t frames) const { return std::clamp(water + waterStep * static_cast<float>(frames), 0.0f, 1.0f); }

    void mix(Live& l, size_t frames) {
        if (l.wait >= static_cast<double>(frames) + 1) {   // silent all through: no need to go frame by frame
            l.wait -= static_cast<double>(frames);
            l.left = l.wantLeft;
            l.right = l.wantRight;
            l.around = l.wantAround;
            l.send = l.wantSend;
            tune(l, under(frames), 0);
            return;
        }
        float* out = sum.data();
        const float gain = unit(l.v.waterGain, 0.0f, 4.0f, 1.0f) - 1.0f;
        for (size_t i = 0; i < frames; ++i, out += 2) {
            l.left += (l.wantLeft - l.left) * glide;
            l.right += (l.wantRight - l.right) * glide;
            l.send += (l.wantSend - l.send) * glide;
            l.around += (l.wantAround - l.around) * glide;
            if (i % kFilterStep == 0) tune(l, under(i), l.sounding ? kFilterStep : 0);
            if (l.wait >= 1) { l.wait -= 1; continue; }
            if (!l.pcm) {   // its file is on its way
                if (!l.wanted) { l.over = true; return; }
                continue;
            }
            if (!l.sounding) {
                if (!l.v.loop && !l.v.once) {
                    const auto [all, mine] = sounding(l);
                    if (all >= kMaxSounding || mine >= l.v.groupMost) {   // it is full: this turn is left out
                        l.wait = std::max(pause(l.v), rate * kLeastTurn);
                        continue;
                    }
                }
                l.sounding = true;
            }
            if (l.join > 0) {
                l.at = l.join * static_cast<double>(l.frames() - 1);
                l.join = 0;
            }
            if (l.begin > 0) {
                l.at = l.begin * l.pcm->sampleRate;
                l.begin = 0;
            }
            double step = l.pitch * l.pcm->sampleRate / rate;
            if (l.at >= static_cast<double>(l.frames())) {
                if (l.v.once) {
                    l.sounding = false;
                    l.wait = std::numeric_limits<double>::max();
                    if (!l.wanted) l.over = true;
                    return;
                }
                if (!l.wanted && !l.v.loop) { l.over = true; return; }
                const double over = l.at - static_cast<double>(l.frames()), played = static_cast<double>(l.frames()) / step;
                if (l.next != l.take || l.v.takes.size() > 1 || !l.v.loop) begin(l, l.next);
                if (!l.v.loop) {
                    l.sounding = false;
                    l.fade = 0;
                    l.wait = pause(l.v) - (l.v.waitFromStart ? played : 0.0);
                    continue;
                }
                if (!l.pcm) continue;
                l.at = l.v.loop ? std::fmod(over, static_cast<double>(l.frames())) : 0;   // the seam keeps its time
                step = l.pitch * l.pcm->sampleRate / rate;
            }
            l.fade = std::min(l.fade + l.fadeStep, 1.0f);
            if (l.fade <= 0) { l.over = true; return; }
            const size_t n = l.frames(), a = static_cast<size_t>(l.at);
            // The frame after the last one is the first again only where the same clip follows itself.
            const size_t b = a + 1 < n ? a + 1 : l.v.loop && l.v.takes.size() == 1 ? 0 : a;
            const float f = static_cast<float>(l.at - static_cast<double>(a));
            const unsigned ch = l.pcm->channels;
            const int16_t* sa = l.pcm->samples.data() + a * ch;
            const int16_t* sb = l.pcm->samples.data() + b * ch;
            const float volume = l.volume * l.fade * (1.0f + gain * under(i)) / 32768.0f;
            float x = (sa[0] + (sb[0] - sa[0]) * f) * volume;
            float y = ch > 1 ? (sa[1] + (sb[1] - sa[1]) * f) * volume : x;
            for (const bool high : {false, true}) {
                Live::Filter& cut = high ? l.high : l.low;
                if (cut.wet <= 0) continue;
                x = filter(cut, high, 0, x);
                y = ch > 1 ? filter(cut, high, 1, y) : x;
            }
            const float both = (x + y) * 0.5f;
            if (reverb) sent[i] += both * l.send;
            const bool two = l.v.flat && ch > 1;   // a sound at a place is one point: both sides together
            out[0] += (two ? x : both) * l.left + x * l.around;
            out[1] += (two ? y : both) * l.right + y * l.around;
            l.at += step;
        }
    }

    /// Lets go of the voices that are over.
    void sweep() {
        for (const Live& l : live)
            if (l.over) forget(l);
        std::erase_if(live, [](const Live& l) { return l.over; });
        if (memory.size() <= kMostDecks) return;
        std::erase_if(memory, [&](const auto& kept) {
            return std::none_of(live.begin(), live.end(), [&](const Live& l) { return l.v.key == kept.first; }) && kept.second.used + 600 < sets;
        });
        if (memory.size() > kMostDecks * 4) memory.clear();   // it only costs a repeat
    }

    /// The voice is forgotten, but for its last files.
    void forget(const Live& l) {
        if (l.v.takes.size() < 2) return;
        Memory& mine = memory_of(l);
        const int due = l.wait >= 1 || !l.pcm ? l.take : l.next;
        mine.due = due >= 0 ? name_of(l.v.takes, static_cast<size_t>(due)) : 0;
    }
};

LoopMix::LoopMix(unsigned sampleRate, uint32_t seed) : impl_(std::make_unique<Impl>(sampleRate, seed)) {}
LoopMix::~LoopMix() = default;
LoopMix::LoopMix(LoopMix&&) noexcept = default;
LoopMix& LoopMix::operator=(LoopMix&&) noexcept = default;

void LoopMix::set(const std::vector<LoopVoice>& voices, float longest_fade) {
    Impl& m = *impl_;
    ++m.sets;
    for (Impl::Live& l : m.live) l.wanted = false;
    size_t taken = 0;
    for (LoopVoice v : voices) {
        if (taken >= kMaxLoopVoices) break;
        const auto it = std::find_if(m.live.begin(), m.live.end(), [&](const Impl::Live& l) { return l.v.key == v.key; });
        if (it != m.live.end() && it->wanted) continue;   // the same key twice in one list
        std::erase_if(v.takes, [](const LoopTake& t) { return !usable(t); });
        if (v.takes.empty()) continue;
        ++taken;
        if (it != m.live.end()) {
            const std::vector<LoopTake> takes = std::move(v.takes);
            v.takes = std::move(it->v.takes);
            it->v = std::move(v);
            it->wanted = true;
            if (!it->sounding && it->v.begin >= 0) it->begin = unit(it->v.begin, 0.0f, 36000.0f, 0.0f);   // its file came late: it joins where it would be
            m.take_over(*it, takes);
            m.aim(*it);
            m.set_fade(*it);
            continue;
        }
        Impl::Live l;
        l.v = std::move(v);
        Impl::Memory& mine = m.memory_of(l);
        const int due = mine.due ? Impl::place_of(l.v.takes, std::exchange(mine.due, 0)) : -1;
        m.begin(l, due >= 0 ? due : m.pick(l));
        // Somewhere in the clip: a row of torches with one recording must not play in step.
        l.dull = unit(l.v.dull, 0.0f, 0.99f, 0.0f);
        l.thin = unit(l.v.thin, 0.0f, 0.99f, 0.0f);
        if (l.v.begin >= 0) l.begin = unit(l.v.begin, 0.0f, 36000.0f, 0.0f);
        else if (l.v.loop) l.join = m.between(0, 1);
        else if (!l.v.once) l.wait = m.pause(l.v) * m.between(0, 1);
        m.aim(l);
        m.set_fade(l);
        l.left = l.wantLeft;
        l.right = l.wantRight;
        l.around = l.wantAround;
        l.send = l.wantSend;
        m.live.push_back(std::move(l));
    }
    // What left fades out by its own time; what does not sound just now is gone.
    size_t fading = 0;
    for (Impl::Live& l : m.live) {
        if (l.wanted) continue;
        if (l.wait >= 1 || !l.pcm) {
            l.over = true;
            continue;
        }
        const float was = l.fadeStep;
        m.set_fade(l, ++fading > kMostFading ? 0.0f : longest_fade);
        if (was < 0) l.fadeStep = std::min(was, l.fadeStep);   // on its way already
    }
    m.sweep();
}

std::vector<uint32_t> LoopMix::needs() const {
    const Impl& m = *impl_;
    std::vector<uint32_t> out;
    const auto need = [&](const Impl::Live& l, int take) {
        const uint32_t id = take >= 0 ? l.v.takes[static_cast<size_t>(take)].id : 0;
        if (id && std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
    };
    const double lead = kLeadSeconds * m.rate;
    for (const Impl::Live& l : m.live) {
        if (!l.wanted) continue;
        if (l.wait < lead) need(l, l.take);
        if (l.wait >= 1 || !l.pcm || l.next == l.take) continue;
        const double played = static_cast<double>(l.frames()) * m.rate / (l.pitch * l.pcm->sampleRate);
        const double left = played * (1.0 - (l.join > 0 ? l.join : l.at / static_cast<double>(l.frames())));
        const double wait = l.v.loop ? 0.0 : unit(l.v.waitMin, 0.0f, 3600.0f, 0.0f) * m.rate - (l.v.waitFromStart ? played : 0.0);
        if (left + std::max(wait, 0.0) < lead) need(l, l.next);
    }
    return out;
}

void LoopMix::set_under_water(bool on, float seconds) {
    Impl& m = *impl_;
    const float to = on ? 1.0f : 0.0f;
    if (m.live.empty()) m.water = to;
    m.waterStep = m.water == to ? 0.0f : (on ? 1.0f : -1.0f) / (std::max(unit(seconds, 0.0f, 60.0f, 0.0f), 0.05f) * static_cast<float>(m.rate));
}

void LoopMix::set_reverb(const std::optional<castlemist::audio::ReverbNumbers>& reverb) {
    Impl& m = *impl_;
    m.wantLevel = reverb ? 1.0f : 0.0f;
    if (!reverb) return;
    if (!m.reverb) m.reverb = std::make_unique<Reverb>(static_cast<unsigned>(m.rate));
    m.reverb->set(*reverb);
}

void LoopMix::render(int16_t* stereo, size_t frames) {
    Impl& m = *impl_;
    m.sum.assign(frames * 2, 0.0f);
    if (m.reverb) m.sent.assign(frames, 0.0f);
    for (Impl::Live& l : m.live) m.mix(l, frames);
    if (m.reverb) {
        m.echo.assign(frames * 2, 0.0f);
        m.reverb->process(m.sent.data(), m.echo.data(), frames);
        for (size_t i = 0; i < frames; ++i) {
            m.level += (m.wantLevel - m.level) * m.glide;
            m.sum[i * 2] += m.echo[i * 2] * m.level;
            m.sum[i * 2 + 1] += m.echo[i * 2 + 1] * m.level;
        }
        if (m.wantLevel <= 0 && m.level < kSilent) {
            m.reverb.reset();
            m.level = 0;
        }
    }
    m.water = m.under(frames);
    if (m.water <= 0 || m.water >= 1) m.waterStep = 0;
    m.sweep();
    for (size_t i = 0; i < frames * 2; ++i)
        stereo[i] = static_cast<int16_t>(std::lround(soft_limit(m.sum[i]) * 32767.0f));
}

size_t LoopMix::voices() const { return impl_->live.size(); }

// ---- the player --------------------------------------------------------------

namespace {
constexpr unsigned kRate = 48000;
/// Six blocks of 20 ms: enough that a busy machine does not leave a gap, short enough that
/// the sound follows the camera.
constexpr size_t kBlocks = 6, kBlockFrames = kRate / 50;
constexpr DWORD kRetryMs = 2000;
} // namespace

struct LoopPlayer::Impl {
    std::mutex m;
    std::vector<LoopVoice> want;
    float longestFade = 3600;
    std::vector<uint32_t> needs;   ///< of the mix, after its last block
    bool water = false;
    float waterSeconds = 0;
    bool fresh = false;            ///< any of these but `needs` changed since the thread read it
    std::optional<castlemist::audio::ReverbNumbers> reverb;
    std::atomic<bool> quit{false};
    std::atomic<State> state{State::Stopped};
    HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);   ///< a block is free, or stop()
    std::thread thread;

    ~Impl() { if (wake) CloseHandle(wake); }

    /// What was asked for since the last block.
    void take(LoopMix& mix) {
        std::lock_guard<std::mutex> lock(m);
        if (fresh) {
            mix.set_under_water(water, waterSeconds);
            mix.set(want, longestFade);
            mix.set_reverb(reverb);
        }
        fresh = false;
        needs = mix.needs();
    }

    /// The same without a device, until stop().
    void play_to_nobody(LoopMix& mix) {
        state = State::Playing;
        std::vector<int16_t> pcm(kBlockFrames * 2);
        while (!quit) {
            take(mix);
            mix.render(pcm.data(), kBlockFrames);
            WaitForSingleObject(wake, 20);
        }
    }

    /// Plays until stop() or until the device fails.
    void play(HWAVEOUT out, LoopMix& mix) {
        std::array<std::vector<int16_t>, kBlocks> pcm;
        std::array<WAVEHDR, kBlocks> hdr{};
        bool ok = true;
        for (size_t i = 0; i < kBlocks; ++i) {
            pcm[i].resize(kBlockFrames * 2);
            hdr[i].lpData = reinterpret_cast<LPSTR>(pcm[i].data());
            hdr[i].dwBufferLength = static_cast<DWORD>(pcm[i].size() * sizeof(int16_t));
            ok = ok && waveOutPrepareHeader(out, &hdr[i], sizeof(WAVEHDR)) == MMSYSERR_NOERROR;
            hdr[i].dwFlags |= WHDR_DONE;   // free to fill
        }
        size_t next = 0;
        DWORD idle = GetTickCount();
        while (ok && !quit) {
            if (!(hdr[next].dwFlags & WHDR_DONE)) {
                WaitForSingleObject(wake, 100);
                // A device that was unplugged may keep its blocks for ever.
                if (GetTickCount() - idle > kRetryMs) ok = false;
                continue;
            }
            idle = GetTickCount();
            take(mix);
            mix.render(pcm[next].data(), kBlockFrames);
            hdr[next].dwFlags &= ~static_cast<DWORD>(WHDR_DONE);
            ok = waveOutWrite(out, &hdr[next], sizeof(WAVEHDR)) == MMSYSERR_NOERROR;
            next = (next + 1) % kBlocks;
        }
        waveOutReset(out);   // silence now: what is queued is dropped
        for (WAVEHDR& h : hdr)
            if (h.dwFlags & WHDR_PREPARED) waveOutUnprepareHeader(out, &h, sizeof h);
    }

    void run() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
        LoopMix mix(kRate, GetTickCount());
        WAVEFORMATEX wf{};
        wf.wFormatTag = WAVE_FORMAT_PCM;
        wf.nChannels = 2;
        wf.nSamplesPerSec = kRate;
        wf.wBitsPerSample = 16;
        wf.nBlockAlign = 4;
        wf.nAvgBytesPerSec = kRate * 4;
        if (silent()) play_to_nobody(mix);
        while (!quit) {
            HWAVEOUT out = nullptr;
            if (waveOutOpen(&out, WAVE_MAPPER, &wf, reinterpret_cast<DWORD_PTR>(wake), 0, CALLBACK_EVENT) == MMSYSERR_NOERROR) {
                state = State::Playing;
                play(out, mix);
                waveOutClose(out);
            }
            if (quit) break;
            state = State::NoDevice;
            for (DWORD t0 = GetTickCount(); !quit && GetTickCount() - t0 < kRetryMs;) WaitForSingleObject(wake, 100);
        }
        state = State::Stopped;
    }
};

LoopPlayer::LoopPlayer() : impl_(std::make_unique<Impl>()) {}
LoopPlayer::~LoopPlayer() { stop(); }

void LoopPlayer::start() {
    if (impl_->thread.joinable()) return;
    impl_->quit = false;
    impl_->state = State::Opening;
    impl_->fresh = true;
    impl_->thread = std::thread([i = impl_.get()] { i->run(); });
}

void LoopPlayer::set(std::vector<LoopVoice> voices, float longest_fade) {
    std::lock_guard<std::mutex> lock(impl_->m);
    impl_->want = std::move(voices);
    impl_->longestFade = longest_fade;
    impl_->fresh = true;
}

std::vector<uint32_t> LoopPlayer::needs() const {
    std::lock_guard<std::mutex> lock(impl_->m);
    return impl_->needs;
}

void LoopPlayer::set_under_water(bool on, float seconds) {
    std::lock_guard<std::mutex> lock(impl_->m);
    impl_->water = on;
    impl_->waterSeconds = seconds;
    impl_->fresh = true;
}

void LoopPlayer::set_reverb(const std::optional<castlemist::audio::ReverbNumbers>& reverb) {
    std::lock_guard<std::mutex> lock(impl_->m);
    impl_->reverb = reverb;
    impl_->fresh = true;
}

void LoopPlayer::stop() {
    if (impl_->thread.joinable()) {
        impl_->quit = true;
        SetEvent(impl_->wake);
        impl_->thread.join();
    }
    std::lock_guard<std::mutex> lock(impl_->m);
    impl_->want.clear();
    impl_->needs.clear();
    impl_->fresh = false;
}

LoopPlayer::State LoopPlayer::state() const { return impl_->state; }

} // namespace castlemist::snd
