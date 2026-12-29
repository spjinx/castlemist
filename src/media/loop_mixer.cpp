/// @file
/// @brief LoopMix and LoopPlayer (castlemist/media/loop_mixer.h).

#include "castlemist/media/loop_mixer.h"

#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>
#include <random>
#include <thread>
#include <utility>

namespace castlemist::snd {

namespace {

constexpr float kGlideSeconds = 0.08f;   // the time constant of a volume change
constexpr float kSilent = 1.0f / 8192;   // a voice fading out ends here
constexpr float kHalfPi = 1.57079633f;
/// How far a sound beside the listener leaves the other ear: a hard left or right is unpleasant.
constexpr float kPanWidth = 0.8f;

float unit(float v, float lo, float hi, float bad) { return std::isfinite(v) ? std::clamp(v, lo, hi) : bad; }

bool usable(const LoopTake& t) {
    return t.pcm && t.pcm->channels >= 1 && t.pcm->channels <= 8 && t.pcm->sampleRate > 0 &&
           t.pcm->samples.size() >= t.pcm->channels;
}

/// Full scale is never passed: straight up to 0.8, then ever flatter towards 1.
float soft_limit(float x) {
    const float a = std::fabs(x);
    if (a <= 0.8f) return x;
    return std::copysign(0.8f + 0.2f * std::tanh((a - 0.8f) / 0.2f), x);
}

} // namespace

struct LoopMix::Impl {
    struct Live {
        LoopVoice v;
        size_t take = 0;
        double at = 0;       ///< the place in the clip, in its frames
        double step = 1;     ///< clip frames per output frame
        double wait = 0;     ///< output frames of silence still to go
        float left = 0, right = 0;               ///< the volume now
        float wantLeft = 0, wantRight = 0;
        bool wanted = true;
    };
    double rate;
    float glide;
    std::mt19937 rng;
    std::vector<Live> live;
    std::vector<float> sum;

    Impl(unsigned r, uint32_t seed)
        : rate(std::clamp(r, 8000u, 192000u)), glide(1.0f - std::exp(-1.0f / (kGlideSeconds * static_cast<float>(rate)))), rng(seed) {}

    float between(float lo, float hi) {
        if (!(hi > lo)) return lo;
        return std::uniform_real_distribution<float>(lo, hi)(rng);
    }

    void aim(Live& l) {
        const float g = unit(l.v.gain, 0.0f, 1.0f, 0.0f);
        if (l.v.flat) {
            l.wantLeft = l.wantRight = g;
            return;
        }
        // Equal power: the middle is 0.71 in both ears, a side 1 in one of them.
        const float a = (unit(l.v.pan, -1.0f, 1.0f, 0.0f) * kPanWidth + 1.0f) * 0.5f * kHalfPi;
        l.wantLeft = g * std::cos(a);
        l.wantRight = g * std::sin(a);
    }

    /// Picks the next clip and its pitch, from its start.
    void begin(Live& l) {
        float all = 0;
        for (const LoopTake& t : l.v.takes) all += unit(t.weight, 0.0f, 1e6f, 0.0f);
        l.take = 0;
        if (l.v.takes.size() > 1) {
            if (all > 0) {
                float r = between(0, all);
                for (size_t i = 0; i < l.v.takes.size(); ++i) {
                    const float w = unit(l.v.takes[i].weight, 0.0f, 1e6f, 0.0f);
                    if (w <= 0) continue;
                    l.take = i;
                    if ((r -= w) <= 0) break;
                }
            } else {
                l.take = rng() % l.v.takes.size();
            }
        }
        const float pitch = unit(between(l.v.pitchMin, l.v.pitchMax), 0.25f, 4.0f, 1.0f);
        l.step = pitch * l.v.takes[l.take].pcm->sampleRate / rate;
        l.at = 0;
    }

    double pause(const LoopVoice& v) {
        const float lo = unit(v.waitMin, 0.0f, 3600.0f, 0.0f), hi = unit(v.waitMax, lo, 3600.0f, lo);
        return between(lo, hi) * rate;
    }

    void mix(Live& l, size_t frames) {
        float* out = sum.data();
        for (size_t i = 0; i < frames; ++i, out += 2) {
            l.left += (l.wantLeft - l.left) * glide;
            l.right += (l.wantRight - l.right) * glide;
            if (l.wait >= 1) { l.wait -= 1; continue; }
            const LoopTake* t = &l.v.takes[l.take];
            size_t n = t->pcm->samples.size() / t->pcm->channels;
            if (l.at >= static_cast<double>(n)) {
                const double over = l.at - static_cast<double>(n);
                begin(l);
                t = &l.v.takes[l.take];
                n = t->pcm->samples.size() / t->pcm->channels;
                if (!l.v.loop) {
                    l.wait = pause(l.v);
                    if (l.wait >= 1) continue;
                } else {
                    l.at = std::fmod(over, static_cast<double>(n));   // the seam keeps its time
                }
            }
            const size_t a = static_cast<size_t>(l.at);
            // The frame after the last one is the first again only where the same clip follows itself.
            const size_t b = a + 1 < n ? a + 1 : l.v.loop && l.v.takes.size() == 1 ? 0 : a;
            const float f = static_cast<float>(l.at - static_cast<double>(a));
            const unsigned ch = t->pcm->channels;
            const int16_t* sa = t->pcm->samples.data() + a * ch;
            const int16_t* sb = t->pcm->samples.data() + b * ch;
            const float volume = unit(t->volume, 0.0f, 4.0f, 1.0f) / 32768.0f;
            float x = (sa[0] + (sb[0] - sa[0]) * f) * volume;
            float y = ch > 1 ? (sa[1] + (sb[1] - sa[1]) * f) * volume : x;
            if (!l.v.flat) x = y = (x + y) * 0.5f;   // a sound at a place is one point: both sides together
            out[0] += x * l.left;
            out[1] += y * l.right;
            l.at += l.step;
        }
    }
};

LoopMix::LoopMix(unsigned sampleRate, uint32_t seed) : impl_(std::make_unique<Impl>(sampleRate, seed)) {}
LoopMix::~LoopMix() = default;
LoopMix::LoopMix(LoopMix&&) noexcept = default;
LoopMix& LoopMix::operator=(LoopMix&&) noexcept = default;

void LoopMix::set(const std::vector<LoopVoice>& voices) {
    Impl& m = *impl_;
    for (Impl::Live& l : m.live) l.wanted = false;
    size_t taken = 0;
    for (const LoopVoice& v : voices) {
        if (taken >= kMaxLoopVoices) break;
        const auto it = std::find_if(m.live.begin(), m.live.end(), [&](const Impl::Live& l) { return l.v.key == v.key; });
        if (it != m.live.end()) {
            if (it->wanted) continue;   // the same key twice in one list
            it->v.gain = v.gain;
            it->v.pan = v.pan;
            it->wanted = true;
            m.aim(*it);
            ++taken;
            continue;
        }
        Impl::Live l;
        l.v = v;
        std::erase_if(l.v.takes, [](const LoopTake& t) { return !usable(t); });
        if (l.v.takes.empty()) continue;
        m.begin(l);
        if (v.loop) {
            // Somewhere in the clip: a row of torches with one recording must not play in step.
            const LoopTake& t = l.v.takes[l.take];
            l.at = m.between(0, 1) * static_cast<double>(t.pcm->samples.size() / t.pcm->channels - 1);
        } else {
            l.wait = m.pause(l.v) * m.between(0, 1);
        }
        m.aim(l);
        m.live.push_back(std::move(l));
        ++taken;
    }
    for (Impl::Live& l : m.live)
        if (!l.wanted) l.wantLeft = l.wantRight = 0;
}

void LoopMix::render(int16_t* stereo, size_t frames) {
    Impl& m = *impl_;
    m.sum.assign(frames * 2, 0.0f);
    for (Impl::Live& l : m.live) m.mix(l, frames);
    std::erase_if(m.live, [](const Impl::Live& l) { return !l.wanted && l.left < kSilent && l.right < kSilent; });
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
    bool fresh = false;            ///< `want` changed since the thread read it
    std::atomic<bool> quit{false};
    std::atomic<State> state{State::Stopped};
    HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);   ///< a block is free, or stop()
    std::thread thread;

    ~Impl() { if (wake) CloseHandle(wake); }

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
            {
                std::lock_guard<std::mutex> lock(m);
                if (fresh) mix.set(want);
                fresh = false;
            }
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

void LoopPlayer::set(std::vector<LoopVoice> voices) {
    std::lock_guard<std::mutex> lock(impl_->m);
    impl_->want = std::move(voices);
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
    impl_->fresh = false;
}

LoopPlayer::State LoopPlayer::state() const { return impl_->state; }

} // namespace castlemist::snd
