/// @file
/// @brief castlemist/media/music_player.h.

#include "castlemist/media/music_player.h"

#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace castlemist::snd {

// ---------------------------------------------------------------- the feed --

MusicFeed::MusicFeed(std::shared_ptr<const Pcm> pcm, size_t frame, float volume) : pcm_(std::move(pcm)) {
    set_volume(volume);
    volume_ = target_;
    seek(frame);
}

size_t MusicFeed::frames() const { return pcm_ && pcm_->channels ? pcm_->samples.size() / pcm_->channels : 0; }

void MusicFeed::set_volume(float volume) { target_ = volume > 0 ? std::min(volume, 1.0f) : 0.0f; }

void MusicFeed::fade_in(double seconds) {
    if (!(seconds > 0) || !pcm_) return;
    fade_ = 0;
    fade_step_ = static_cast<float>(1.0 / (seconds * pcm_->sampleRate));
}

void MusicFeed::fade_out(double seconds) {
    if (pcm_) fade_step_ = static_cast<float>(-1.0 / (std::max(seconds, 0.05) * pcm_->sampleRate));
}

void MusicFeed::seek(size_t frame) { frame_ = std::min(frame, frames()); }

size_t MusicFeed::render(int16_t* out, size_t count) {
    const size_t channels = pcm_ ? pcm_->channels : 0;
    const size_t mine = std::min(count, frames() - frame_);
    const int16_t* in = mine ? pcm_->samples.data() + frame_ * channels : nullptr;
    const float step = count ? (target_ - volume_) / static_cast<float>(count) : 0.0f;
    for (size_t f = 0; f < mine; ++f) {
        fade_ = std::clamp(fade_ + fade_step_, 0.0f, 1.0f);
        const float gain = (volume_ + step * static_cast<float>(f + 1)) * fade_;
        for (size_t c = 0; c < channels; ++c) *out++ = static_cast<int16_t>(std::lround(static_cast<float>(*in++) * gain));
    }
    std::fill_n(out, (count - mine) * channels, int16_t(0));
    volume_ = target_;
    frame_ += mine;
    return mine;
}

// -------------------------------------------------------------- the player --

namespace {

constexpr size_t kBlocks = 6;
constexpr unsigned kBlocksPerSecond = 40;   // 25 ms each: the volume follows at once
constexpr DWORD kStuckMs = 2000;            // a device that was unplugged may keep its blocks for ever

std::atomic<double> g_silent{0};            // the speed of the silent clock; 0: a real device

/// Where the blocks go: the sound device, or a clock that only pretends.
class Output {
public:
    virtual ~Output() = default;
    virtual bool open(const Pcm& format, HANDLE wake) = 0;
    virtual bool write(size_t block) = 0;
    virtual bool done(size_t block) = 0;
    virtual void hold(bool on) = 0;
    virtual void reset() = 0;   ///< drops what is queued
    int16_t* block(size_t i) { return pcm_[i].data(); }
    size_t block_frames() const { return frames_; }

protected:
    void size_blocks(const Pcm& format) {
        frames_ = std::max(1u, format.sampleRate / kBlocksPerSecond);
        for (auto& p : pcm_) p.resize(frames_ * format.channels);
    }
    std::array<std::vector<int16_t>, kBlocks> pcm_;
    size_t frames_ = 0;
};

class Device : public Output {
public:
    ~Device() override {
        if (!out_) return;
        waveOutReset(out_);
        for (WAVEHDR& h : hdr_)
            if (h.dwFlags & WHDR_PREPARED) waveOutUnprepareHeader(out_, &h, sizeof h);
        waveOutClose(out_);
    }
    bool open(const Pcm& format, HANDLE wake) override {
        WAVEFORMATEX wf{};
        wf.wFormatTag = WAVE_FORMAT_PCM;
        wf.nChannels = static_cast<WORD>(format.channels);
        wf.nSamplesPerSec = format.sampleRate;
        wf.wBitsPerSample = 16;
        wf.nBlockAlign = static_cast<WORD>(wf.nChannels * 2);
        wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;
        if (waveOutOpen(&out_, WAVE_MAPPER, &wf, reinterpret_cast<DWORD_PTR>(wake), 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
            out_ = nullptr;
            return false;
        }
        size_blocks(format);
        for (size_t i = 0; i < kBlocks; ++i) {
            hdr_[i].lpData = reinterpret_cast<LPSTR>(pcm_[i].data());
            hdr_[i].dwBufferLength = static_cast<DWORD>(pcm_[i].size() * sizeof(int16_t));
            if (waveOutPrepareHeader(out_, &hdr_[i], sizeof(WAVEHDR)) != MMSYSERR_NOERROR) return false;
            hdr_[i].dwFlags |= WHDR_DONE;   // free to fill
        }
        return true;
    }
    bool write(size_t i) override {
        hdr_[i].dwFlags &= ~static_cast<DWORD>(WHDR_DONE);
        return waveOutWrite(out_, &hdr_[i], sizeof(WAVEHDR)) == MMSYSERR_NOERROR;
    }
    bool done(size_t i) override { return (static_cast<const volatile DWORD&>(hdr_[i].dwFlags) & WHDR_DONE) != 0; }
    void hold(bool on) override { on ? waveOutPause(out_) : waveOutRestart(out_); }
    void reset() override { waveOutReset(out_); }

private:
    HWAVEOUT out_ = nullptr;
    std::array<WAVEHDR, kBlocks> hdr_{};
};

class SilentClock : public Output {
public:
    explicit SilentClock(double speed) : speed_(speed) {}
    bool open(const Pcm& format, HANDLE) override {
        size_blocks(format);
        length_ = static_cast<double>(frames_) / format.sampleRate / speed_;
        return true;
    }
    bool write(size_t i) override {
        until_ = std::max(until_, now()) + length_;
        ends_[i] = until_;
        return true;
    }
    bool done(size_t i) override { return !held_ && now() >= ends_[i]; }
    void hold(bool on) override {
        if (on) held_at_ = now();
        else
            for (double* t : {&until_, &ends_[0], &ends_[1], &ends_[2], &ends_[3], &ends_[4], &ends_[5]}) *t += now() - held_at_;
        held_ = on;
    }
    void reset() override {
        until_ = 0;
        ends_.fill(0);
    }

private:
    static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    double speed_, length_ = 0, until_ = 0, held_at_ = 0;
    std::array<double, kBlocks> ends_{};
    bool held_ = false;
};
static_assert(kBlocks == 6);   // SilentClock::hold

} // namespace

struct MusicPlayer::Impl {
    std::shared_ptr<const Pcm> pcm;
    HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);   ///< a block is free, or there is something to do
    std::thread thread;
    std::atomic<bool> quit{false};
    std::atomic<State> state{State::Empty};
    std::atomic<size_t> heard{0};   ///< the frame that sounds now
    std::mutex m;                   ///< guards the rest
    float volume = 1;
    bool paused = false;
    std::optional<size_t> go;       ///< a place to go to
    double fade_in = 0, fade_out = 0;   ///< seconds, 0 = none; asked for once

    ~Impl() {
        end();
        if (wake) CloseHandle(wake);
    }
    void end() {
        if (!thread.joinable()) return;
        quit = true;
        SetEvent(wake);
        thread.join();
    }
    void start(size_t frame, bool hold) {
        end();
        quit = false;
        go.reset();
        fade_out = 0;
        paused = hold;
        heard = frame;
        state = hold ? State::Paused : State::Playing;
        thread = std::thread([this, frame] { run(frame); });
    }

    void run(size_t frame) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
        const double silent = g_silent > 0 ? g_silent.load() : castlemist::snd::silent() ? 1.0 : 0.0;
        std::unique_ptr<Output> out;
        if (silent > 0) out = std::make_unique<SilentClock>(silent);
        else out = std::make_unique<Device>();
        if (out->open(*pcm, wake) && play(*out, frame, silent > 0 ? 5 : 100)) return;   // it ended, and said so
        state = quit ? State::Empty : State::NoDevice;
    }

    /// Until the end of the piece (true), or until told to quit or the device fails.
    bool play(Output& out, size_t frame, DWORD wait) {
        MusicFeed feed(pcm, frame, 0);   // from silence: a piece joined in its middle does not click
        std::array<size_t, kBlocks> starts{};   // the frame each queued block begins with
        feed.fade_in(std::exchange(fade_in, 0.0));
        size_t next = 0, queued = 0;            // blocks next - queued .. next - 1 are on their way
        bool held = false;
        DWORD idle = GetTickCount();
        while (!quit) {
            bool hold;
            {
                std::lock_guard lock(m);
                feed.set_volume(volume);
                if (fade_out > 0) feed.fade_out(std::exchange(fade_out, 0.0));
                hold = paused;
                if (go) {
                    out.reset();
                    feed.seek(*go);
                    heard = *go;
                    queued = 0;
                    go.reset();
                }
            }
            if (hold != held) {
                out.hold(hold);
                held = hold;
                idle = GetTickCount();
            }
            while (queued && out.done((next + kBlocks - queued) % kBlocks)) {
                --queued;
                idle = GetTickCount();
            }
            {
                std::lock_guard lock(m);
                if (go) continue;   // the place asked for a moment ago stands, not the old one
                heard = queued ? starts[(next + kBlocks - queued) % kBlocks] : feed.frame();
            }
            if (held) {
                WaitForSingleObject(wake, 50);
                continue;
            }
            const bool over = feed.frame() >= feed.frames() || feed.faded_out();
            if (over && !queued) {
                std::lock_guard lock(m);
                if (go) continue;   // sent back in the last moment
                state = State::Ended;
                return true;
            }
            if (!over && queued < kBlocks) {
                starts[next] = feed.frame();
                feed.render(out.block(next), out.block_frames());
                if (!out.write(next)) return false;
                next = (next + 1) % kBlocks;
                ++queued;
                continue;
            }
            if (GetTickCount() - idle > kStuckMs) return false;
            WaitForSingleObject(wake, wait);
        }
        return false;
    }
};

MusicPlayer::MusicPlayer() : impl_(std::make_unique<Impl>()) {}
MusicPlayer::~MusicPlayer() = default;

void MusicPlayer::set_silent(bool on, double speed) { g_silent = on ? std::max(0.01, speed) : 0.0; }

bool MusicPlayer::play(std::shared_ptr<const Pcm> pcm, double from, double fade_in) {
    stop();
    if (!pcm || pcm->channels < 1 || pcm->channels > 8 || pcm->sampleRate < 1 || pcm->samples.size() < pcm->channels) return false;
    impl_->pcm = std::move(pcm);
    impl_->fade_in = fade_in;
    impl_->start(from > 0 ? static_cast<size_t>(std::min(from, duration()) * impl_->pcm->sampleRate) : 0, false);
    return true;
}

void MusicPlayer::pause() {
    Impl& i = *impl_;
    std::lock_guard lock(i.m);
    if (i.state != State::Playing) return;
    i.paused = true;
    i.state = State::Paused;
    SetEvent(i.wake);
}

void MusicPlayer::fade_out(double seconds) {
    if (impl_->state != State::Playing) return stop();
    std::lock_guard lock(impl_->m);
    impl_->fade_out = std::max(seconds, 0.05);
    SetEvent(impl_->wake);
}

void MusicPlayer::resume() {
    Impl& i = *impl_;
    {
        std::lock_guard lock(i.m);
        if (i.state == State::Paused) {
            i.paused = false;
            i.state = State::Playing;
            SetEvent(i.wake);
            return;
        }
    }
    if (i.state == State::Ended) i.start(0, false);
    if (i.state == State::NoDevice) i.start(i.heard, false);
}

void MusicPlayer::seek(double seconds) {
    Impl& i = *impl_;
    if (!i.pcm) return;
    const auto frame = static_cast<size_t>(std::clamp(seconds, 0.0, duration()) * i.pcm->sampleRate);
    {
        std::lock_guard lock(i.m);
        if (i.state == State::Playing || i.state == State::Paused) {
            i.go = frame;
            i.heard = frame;
            SetEvent(i.wake);
            return;
        }
    }
    i.start(frame, false);
}

void MusicPlayer::stop() {
    impl_->end();
    impl_->pcm.reset();
    impl_->heard = 0;
    impl_->state = State::Empty;
}

void MusicPlayer::set_volume(float volume) {
    std::lock_guard lock(impl_->m);
    impl_->volume = volume;
}

MusicPlayer::State MusicPlayer::state() const { return impl_->state; }

double MusicPlayer::duration() const { return impl_->pcm ? impl_->pcm->seconds() : 0.0; }

double MusicPlayer::position() const {
    return impl_->pcm ? std::min(static_cast<double>(impl_->heard) / impl_->pcm->sampleRate, duration()) : 0.0;
}

} // namespace castlemist::snd
