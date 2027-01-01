// audio_player.cpp -- MP3 decode (dr_mp3) + waveOut playback. This is the single
// translation unit that instantiates dr_mp3.
#include "castlemist/media/audio_player.h"

#define DR_MP3_IMPLEMENTATION
#include "dr_mp3.h"

// Ogg Vorbis decoder (some GW2 sounds are Vorbis, e.g. AMSP music banks). stb_vorbis
// is compiled as a separate C unit (src/stb_vorbis_impl.c); declare its entry point.
// stb_vorbis's pull decoder behind a handle (src/media/stb_vorbis_impl.c).
extern "C" void* cm_vorbis_open(const unsigned char* mem, size_t len, int* channels, int* sample_rate);
extern "C" int cm_vorbis_read(void* h, short* buffer, int num_shorts);
extern "C" void cm_vorbis_close(void* h);

#include "castlemist/native/gw2_audio.hpp" // codec detection (shared with the parser)

#include <windows.h>
#include <mmsystem.h>
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <memory>
#include <vector>

namespace castlemist::snd {
namespace {

HWAVEOUT           g_hwo = nullptr;
WAVEHDR            g_hdr{};
std::vector<int16_t> g_pcm;      // decoded PCM, kept alive across playback + seeks
std::atomic<bool>  g_done{true}; // set by the waveOut callback at WOM_DONE
std::atomic<uint64_t> g_playbackGen{0}; // see playback_generation()
// Format of the clip currently held in g_pcm (survives stop() so a seek bar can
// still scrub / report duration after playback ends).
unsigned           g_channels = 0;
unsigned           g_sampleRate = 0;
size_t             g_totalFrames = 0;  // g_pcm.size() / g_channels
size_t             g_baseFrame = 0;    // frame offset the current waveOut buffer starts at

// waveOut calls this on its own thread; keep it to a flag set (no waveOut* calls here).
void CALLBACK wave_cb(HWAVEOUT, UINT msg, DWORD_PTR, DWORD_PTR, DWORD_PTR) {
    if (msg == WOM_DONE) g_done.store(true);
}

void close_device() {
    if (!g_hwo) return;
    waveOutReset(g_hwo); // stop + return buffers
    if (g_hdr.dwFlags & WHDR_PREPARED) waveOutUnprepareHeader(g_hwo, &g_hdr, sizeof(g_hdr));
    waveOutClose(g_hwo);
    g_hwo = nullptr;
    g_hdr = WAVEHDR{};
}

// Makes room for `needed` samples without ever asking for more than `limit`: the
// buffer doubles as vector growth would, but a doubling past the bound asks for the
// bound instead (growth by resize() alone may ask for twice the bound while the old
// block still lives). needed <= limit.
void grow_to(std::vector<int16_t>& pcm, size_t needed, size_t limit) {
    if (pcm.capacity() < needed) pcm.reserve(std::min(limit, std::max(needed, pcm.capacity() * 2)));
    pcm.resize(needed);
}

// The decoder's state, released however the decode ends.
struct Mp3Decoder {
    drmp3 d{};
    bool open = false;
    ~Mp3Decoder() { if (open) drmp3_uninit(&d); }
};

// Decode an MP3 buffer to interleaved s16 PCM, block by block, keeping at most
// `maxSamples` (whole frames): the frame count is never trusted for an allocation.
bool decode_mp3(const uint8_t* data, size_t size, std::vector<int16_t>& pcm,
                unsigned& channels, unsigned& sampleRate, double& seconds, size_t maxSamples) {
    Mp3Decoder mp3;
    if (!drmp3_init_memory(&mp3.d, data, size, nullptr)) return false;
    mp3.open = true;
    channels = mp3.d.channels;
    sampleRate = mp3.d.sampleRate;
    if (channels == 0 || sampleRate == 0) return false;
    const size_t maxFrames = maxSamples / channels;
    constexpr size_t kBlock = 4096;
    pcm.clear();
    size_t frames = 0;
    while (frames < maxFrames) {
        const size_t want = std::min(kBlock, maxFrames - frames);
        grow_to(pcm, (frames + want) * channels, maxFrames * channels);
        const drmp3_uint64 got = drmp3_read_pcm_frames_s16(&mp3.d, want, pcm.data() + frames * channels);
        frames += static_cast<size_t>(got);
        if (got < want) break;
    }
    pcm.resize(frames * channels);
    seconds = (double)frames / sampleRate;
    return frames > 0;
}

// The Vorbis decoder's state, released however the decode ends.
struct VorbisDecoder {
    void* h = nullptr;
    ~VorbisDecoder() { cm_vorbis_close(h); }
};

// Decode an Ogg Vorbis buffer to interleaved s16 PCM (stb_vorbis), block by block into
// `pcm` itself, keeping at most `maxSamples` (whole frames): one buffer, never a copy.
// A buffer past INT_MAX bytes is refused, not narrowed.
bool decode_ogg(const uint8_t* data, size_t size, std::vector<int16_t>& pcm,
                unsigned& channels, unsigned& sampleRate, double& seconds, size_t maxSamples) {
    int ch = 0, sr = 0;
    VorbisDecoder dec;
    dec.h = cm_vorbis_open(data, size, &ch, &sr);
    if (!dec.h || ch <= 0 || sr <= 0) return false;
    channels = (unsigned)ch;
    sampleRate = (unsigned)sr;
    const size_t maxFrames = maxSamples / channels;
    constexpr size_t kBlock = 4096;
    pcm.clear();
    size_t frames = 0;
    while (frames < maxFrames) {
        const size_t want = std::min(kBlock, maxFrames - frames);
        grow_to(pcm, (frames + want) * channels, maxFrames * channels);
        const int got = cm_vorbis_read(dec.h, pcm.data() + frames * channels, static_cast<int>(want * channels));
        if (got <= 0) break;
        frames += static_cast<size_t>(got);
        // stb_vorbis fills the whole request unless the stream ended.
        if (static_cast<size_t>(got) < want) break;
    }
    pcm.resize(frames * channels);
    seconds = (double)frames / sampleRate;
    return frames > 0;
}

// Decode any supported clip (MPEG audio of any layer, or Ogg Vorbis) to interleaved s16 PCM.
bool decode_clip(const uint8_t* data, size_t size, std::vector<int16_t>& pcm,
                 unsigned& channels, unsigned& sampleRate, double& seconds, size_t maxSamples = kMaxDecodedSamples) {
    auto clips = castlemist::audio::extract(data, size);
    if (clips.empty()) return false;
    const auto& c = clips.front();
    if (castlemist::audio::isMpeg(c.codec)) return decode_mp3(c.data.data(), c.data.size(), pcm, channels, sampleRate, seconds, maxSamples);
    if (c.codec == castlemist::audio::CODEC_OGG) return decode_ogg(c.data.data(), c.data.size(), pcm, channels, sampleRate, seconds, maxSamples);
    return false;
}

} // namespace

ClipInfo probe(const uint8_t* data, size_t size) {
    ClipInfo info;
    if (!data || size == 0) return info;
    auto clips = castlemist::audio::extract(data, size);
    if (!clips.empty()) info.codec = castlemist::audio::codecName(clips.front().codec);
    std::vector<int16_t> pcm;
    unsigned ch = 0, sr = 0; double secs = 0;
    if (decode_clip(data, size, pcm, ch, sr, secs)) {
        info.ok = true; info.channels = ch; info.sampleRate = sr; info.seconds = secs;
    }
    return info;
}

// Open the device and start streaming the already-decoded g_pcm from a given
// frame offset (used by both play() and seek()). Leaves g_pcm/format intact.
static bool start_at(size_t frameOffset) {
    close_device();
    if (g_pcm.empty() || g_channels == 0 || g_sampleRate == 0) return false;
    if (frameOffset >= g_totalFrames) frameOffset = 0;
    g_baseFrame = frameOffset;

    WAVEFORMATEX wf{};
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = (WORD)g_channels;
    wf.nSamplesPerSec = g_sampleRate;
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = (WORD)(wf.nChannels * wf.wBitsPerSample / 8);
    wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;

    if (silent() || waveOutOpen(&g_hwo, WAVE_MAPPER, &wf, (DWORD_PTR)wave_cb, 0, CALLBACK_FUNCTION) != MMSYSERR_NOERROR) {
        g_hwo = nullptr;
        return false;
    }
    size_t sampleOff = frameOffset * g_channels;
    // One waveOut buffer: its length is a DWORD, so a clip past that is not narrowed
    // into one (decode() keeps far less; fit_for_playback() says so).
    const uint64_t bytes = (uint64_t)(g_pcm.size() - sampleOff) * sizeof(int16_t);
    if (bytes == 0 || bytes > MAXDWORD) { close_device(); return false; }
    g_hdr = WAVEHDR{};
    g_hdr.lpData = (LPSTR)(g_pcm.data() + sampleOff);
    g_hdr.dwBufferLength = (DWORD)bytes;
    if (waveOutPrepareHeader(g_hwo, &g_hdr, sizeof(g_hdr)) != MMSYSERR_NOERROR) { close_device(); return false; }
    g_done.store(false);
    if (waveOutWrite(g_hwo, &g_hdr, sizeof(g_hdr)) != MMSYSERR_NOERROR) { g_done.store(true); close_device(); return false; }
    clip_starts();
    return true;
}

bool play(const uint8_t* data, size_t size) {
    // The current clip stops first, as the header says: not after a long decode, and
    // not never when the decode fails or throws.
    stop();
    g_pcm.clear();
    g_channels = g_sampleRate = 0; g_totalFrames = 0; g_baseFrame = 0;
    Pcm pcm;
    if (!decode(data, size, pcm)) return false;
    return play_decoded(std::move(pcm));
}

bool decode(const uint8_t* data, size_t size, Pcm& out, size_t maxSamples) {
    return detail::decode_with_ceiling(data, size, out, maxSamples, kMaxDecodedSamples);
}

bool detail::decode_with_ceiling(const uint8_t* data, size_t size, Pcm& out, size_t maxSamples, size_t ceiling) {
    out = Pcm{};
    if (!data || size == 0) return false;
    // A caller may ask for less, never for more than the ceiling.
    maxSamples = std::min({maxSamples, ceiling, kMaxDecodedSamples});
    double seconds = 0;
    if (!decode_clip(data, size, out.samples, out.channels, out.sampleRate, seconds, maxSamples) || !fit_for_playback(out)) {
        out = Pcm{};
        return false;
    }
    return true;
}

bool fit_for_playback(Pcm& pcm) {
    if (pcm.channels < 1 || pcm.channels > 8 || pcm.sampleRate < 1 || pcm.sampleRate > 384000) return false;
    if (pcm.samples.size() > kMaxDecodedSamples) pcm.samples.resize(kMaxDecodedSamples);
    pcm.samples.resize(pcm.samples.size() - pcm.samples.size() % pcm.channels);
    return !pcm.samples.empty();
}

bool play_decoded(Pcm&& pcm) {
    stop();
    g_pcm.clear();
    g_channels = g_sampleRate = 0; g_totalFrames = 0; g_baseFrame = 0;
    if (!fit_for_playback(pcm)) return false;
    g_pcm = std::move(pcm.samples);
    g_channels = pcm.channels;
    g_sampleRate = pcm.sampleRate;
    g_totalFrames = g_pcm.size() / g_channels;
    return start_at(0);
}

double duration_seconds() {
    return g_sampleRate ? (double)g_totalFrames / g_sampleRate : 0.0;
}

double position_seconds() {
    if (!g_hwo || g_sampleRate == 0) return 0.0;
    MMTIME mt{}; mt.wType = TIME_SAMPLES;
    double base = (double)g_baseFrame / g_sampleRate;
    if (waveOutGetPosition(g_hwo, &mt, sizeof mt) != MMSYSERR_NOERROR || mt.wType != TIME_SAMPLES)
        return base;
    double s = base + (double)mt.u.sample / g_sampleRate;
    double dur = duration_seconds();
    return (dur > 0 && s > dur) ? dur : s;
}

bool seek(double seconds) {
    if (g_pcm.empty() || g_sampleRate == 0) return false;
    if (seconds < 0) seconds = 0;
    size_t frame = (size_t)(seconds * g_sampleRate);
    if (frame >= g_totalFrames && g_totalFrames > 0) frame = g_totalFrames - 1;
    return start_at(frame);
}

void stop() {
    close_device();
    g_done.store(true);
}

void unload() {
    stop();
    std::vector<int16_t>().swap(g_pcm);
    g_channels = g_sampleRate = 0;
    g_totalFrames = 0;
    g_baseFrame = 0;
}

uint64_t playback_generation() { return g_playbackGen.load(); }

void next_playback_generation() { ++g_playbackGen; }

namespace { std::function<void()> g_on_clip_start; }
void on_clip_start(std::function<void()> heard) { g_on_clip_start = std::move(heard); }
void clip_starts() {
    if (g_on_clip_start) g_on_clip_start();
}

bool is_playing() {
    return g_hwo != nullptr && !g_done.load();
}

// ---- voices ----------------------------------------------------------------

namespace {

/// A sound on its own device. It never moves: the callback and waveOut hold its address.
struct Voice {
    HWAVEOUT out = nullptr;
    WAVEHDR hdr{};
    std::vector<int16_t> pcm;
    std::atomic<bool> done{false};
    ~Voice() {
        if (!out) return;
        waveOutReset(out);
        if (hdr.dwFlags & WHDR_PREPARED) waveOutUnprepareHeader(out, &hdr, sizeof hdr);
        waveOutClose(out);
    }
};
std::vector<std::unique_ptr<Voice>> g_voices;   // oldest first

void CALLBACK voice_cb(HWAVEOUT, UINT msg, DWORD_PTR voice, DWORD_PTR, DWORD_PTR) {
    if (msg == WOM_DONE) reinterpret_cast<Voice*>(voice)->done.store(true);
}

void drop_finished_voices() {
    std::erase_if(g_voices, [](const std::unique_ptr<Voice>& v) { return v->done.load(); });
}

} // namespace

bool play_voice(Pcm&& pcm) {
    drop_finished_voices();
    if (!fit_for_playback(pcm)) return false;
    const uint64_t bytes = static_cast<uint64_t>(pcm.samples.size()) * sizeof(int16_t);
    if (bytes > MAXDWORD) return false;
    if (g_voices.size() >= kMaxVoices) g_voices.erase(g_voices.begin());
    auto v = std::make_unique<Voice>();
    v->pcm = std::move(pcm.samples);
    WAVEFORMATEX wf{};
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = static_cast<WORD>(pcm.channels);
    wf.nSamplesPerSec = pcm.sampleRate;
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = static_cast<WORD>(wf.nChannels * 2);
    wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;
    if (silent() || waveOutOpen(&v->out, WAVE_MAPPER, &wf, reinterpret_cast<DWORD_PTR>(voice_cb), reinterpret_cast<DWORD_PTR>(v.get()),
                    CALLBACK_FUNCTION) != MMSYSERR_NOERROR) {
        v->out = nullptr;
        return false;
    }
    v->hdr.lpData = reinterpret_cast<LPSTR>(v->pcm.data());
    v->hdr.dwBufferLength = static_cast<DWORD>(bytes);
    if (waveOutPrepareHeader(v->out, &v->hdr, sizeof v->hdr) != MMSYSERR_NOERROR ||
        waveOutWrite(v->out, &v->hdr, sizeof v->hdr) != MMSYSERR_NOERROR)
        return false;
    g_voices.push_back(std::move(v));
    return true;
}

size_t voices_playing() {
    drop_finished_voices();
    return g_voices.size();
}

void stop_voices() { g_voices.clear(); }

void shutdown() {
    stop();
    stop_voices();
}

bool silent() {
    static const bool on = [] {
        wchar_t v[8] = {};
        return GetEnvironmentVariableW(L"CASTLEMIST_SILENT", v, 8) == 1 && v[0] == L'1';
    }();
    return on;
}

} // namespace castlemist::snd
