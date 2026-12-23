// gw2_audio.hpp -- locate the embedded audio inside GW2 audio files.
//
// GW2 stores a sound effect / voice line as a PF packfile with container fourcc "ASND"
// (chunk ASND -> WaveformDataV0/V1/V2 in the struct template). The struct carries a
// small header (length in seconds, start offset, numSamples, flags, format, ...) and an
// `audioData` array_ptr that holds a complete, standard audio file -- in practice
// **MP3** (0xFF frame sync, usually with a Xing/Info VBR header), sometimes Ogg Vorbis.
// A second array, `otherData`, may follow the audio (in banks: a nested PF v1 MODL); it
// is not audio, so an ASND is read by struct and the clip is exactly `audioData`.
//
// An "ABNK" packfile (chunk BKCK -> BankFileDataV0/V1/V2) is a bank of such sounds:
// its `asndFile` array holds one AsndFileData per voice slot {voiceId, flags,
// reserved..., length, offset, [4 bytes in V2], audioData[]}, and a filled slot's
// audioData is a whole nested PF ASND. Empty slots (voiceId 0, no data) are common.
// Many nested ASNDs parse cleanly but their audioData carries no audio structure at
// all (long, high-entropy bytes); those are reported as likely encrypted rather than
// guessed at (classifyAudio). No field was found that marks them: the bank slot's flags are 0 on
// every encrypted slot (0x1 only on 482 playable ones) and the ASND `format` byte is 1
// on both kinds (EXT1 census, 2026-12-16; docs/research/gw2-audio-banks.md).
//
// When the struct walk cannot apply (not a packfile, no ASND/BKCK chunk, an unknown
// chunk version, a chunk that does not fit, or a bank whose slot table is out of range),
// the old signature scan proposes clips for the whole entry: the first valid MP3 frame
// (or ID3/OggS/RIFF/fLaC marker) is the audio start, and each run of chained MP3 frames
// is one candidate. A candidate becomes a clip only when it is a whole, valid file, as a
// struct-read span must be (recoverClips, review R46c M5a). Callers log that fallback
// (see BankWalk::error). A damaged slot in a bank whose table reads stays a damaged slot
// (walkBank).
#ifndef GW2_AUDIO_HPP
#define GW2_AUDIO_HPP

#include "castlemist/core/bytes.h"

#include <cmath>
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::audio {

// CODEC_MP3 is MPEG audio Layer III; a whole stream of Layer II or Layer I frames is CODEC_MP2 /
// CODEC_MP1 (review R46c). The signature helpers (codecAt, findAudioStart, extractByFrameScan)
// call any MPEG frame MP3: only a validated stream (audioCodecOf) knows its layer.
enum Codec { CODEC_UNKNOWN = 0, CODEC_MP3, CODEC_OGG, CODEC_WAV, CODEC_FLAC, CODEC_MP2, CODEC_MP1 };

inline const char* codecName(Codec c) {
    switch (c) {
        case CODEC_MP3:  return "MP3";
        case CODEC_MP2:  return "MP2";
        case CODEC_MP1:  return "MP1";
        case CODEC_OGG:  return "Ogg Vorbis";
        case CODEC_WAV:  return "WAV";
        case CODEC_FLAC: return "FLAC";
        default:         return "unknown";
    }
}

// MPEG audio of any layer (dr_mp3 decodes all three).
inline bool isMpeg(Codec c) { return c == CODEC_MP3 || c == CODEC_MP2 || c == CODEC_MP1; }

// The file extension a clip of this codec is written with: ".mp3", ".mp2", ".mp1", ".ogg",
// ".wav", ".flac" (".bin" for CODEC_UNKNOWN).
inline const char* fileExtension(Codec c) {
    switch (c) {
        case CODEC_MP3:  return ".mp3";
        case CODEC_MP2:  return ".mp2";
        case CODEC_MP1:  return ".mp1";
        case CODEC_OGG:  return ".ogg";
        case CODEC_WAV:  return ".wav";
        case CODEC_FLAC: return ".flac";
        default:         return ".bin";
    }
}

struct Clip {
    std::string name;            // e.g. "sound", "sound 2" or "voice 22561"
    Codec       codec = CODEC_UNKNOWN;
    size_t      offset = 0;      // start of the audio bytes within the source
    std::vector<uint8_t> data;   // the audio file bytes (MP3/Ogg/WAV/FLAC)
    uint32_t    voiceId = 0;     // the bank slot's voiceId (ABNK entries only; 0 otherwise)
};

namespace detail {
// A valid MPEG-1/2/2.5 audio frame header (4 bytes) starting at b[i].
inline bool isMp3Frame(const uint8_t* b, size_t n, size_t i) {
    if (i + 4 > n) return false;
    if (b[i] != 0xFF || (b[i + 1] & 0xE0) != 0xE0) return false; // 11 sync bits
    uint8_t ver = (b[i + 1] >> 3) & 0x3; // 01 = reserved
    uint8_t lay = (b[i + 1] >> 1) & 0x3; // 00 = reserved
    uint8_t br  = (b[i + 2] >> 4) & 0xF; // 0000 free / 1111 bad
    uint8_t sr  = (b[i + 2] >> 2) & 0x3; // 11 = reserved
    return ver != 1 && lay != 0 && br != 0 && br != 0xF && sr != 3;
}
// Byte length of the MPEG audio frame at b[i], or 0 if not a valid frame header.
// Used to walk frame-by-frame and split a bank into individual sounds.
inline size_t mp3FrameLen(const uint8_t* b, size_t n, size_t i) {
    if (!isMp3Frame(b, n, i)) return 0;
    static const int SR1[]  = {44100, 48000, 32000};       // MPEG-1
    static const int SR2[]  = {22050, 24000, 16000};       // MPEG-2
    static const int SR25[] = {11025, 12000,  8000};       // MPEG-2.5
    static const int BR_L1_M1[]  = {0,32,64,96,128,160,192,224,256,288,320,352,384,416,448};
    static const int BR_L2_M1[]  = {0,32,48,56,64,80,96,112,128,160,192,224,256,320,384};
    static const int BR_L3_M1[]  = {0,32,40,48,56,64,80,96,112,128,160,192,224,256,320};
    static const int BR_L1_M2[]  = {0,32,48,56,64,80,96,112,128,144,160,176,192,224,256};
    static const int BR_L23_M2[] = {0,8,16,24,32,40,48,56,64,80,96,112,128,144,160};
    uint8_t verb = (b[i + 1] >> 3) & 0x3; // 3=MPEG1, 2=MPEG2, 0=MPEG2.5
    uint8_t lay  = (b[i + 1] >> 1) & 0x3; // 3=LayerI, 2=LayerII, 1=LayerIII
    uint8_t brix = (b[i + 2] >> 4) & 0xF;
    uint8_t srix = (b[i + 2] >> 2) & 0x3;
    uint8_t pad  = (b[i + 2] >> 1) & 0x1;
    bool m1 = (verb == 3);
    int sr = (verb == 3 ? SR1 : verb == 2 ? SR2 : SR25)[srix];
    int br;
    if (lay == 3)      br = (m1 ? BR_L1_M1 : BR_L1_M2)[brix];
    else if (lay == 2) br = (m1 ? BR_L2_M1 : BR_L23_M2)[brix];
    else               br = (m1 ? BR_L3_M1 : BR_L23_M2)[brix];
    if (br == 0 || sr == 0) return 0;
    br *= 1000;
    if (lay == 3) return (size_t)(12 * br / sr + pad) * 4;           // Layer I
    int coef = (m1 || lay == 2) ? 144 : 72;                          // Layer II/III
    return (size_t)(coef * br / sr + pad);
}
// The codec of the MPEG frame header at b[i] (isMp3Frame already true): its layer.
inline Codec mpegLayerCodec(const uint8_t* b, size_t i) {
    const uint8_t lay = (b[i + 1] >> 1) & 0x3;   // 3 = Layer I, 2 = Layer II, 1 = Layer III
    return lay == 3 ? CODEC_MP1 : lay == 2 ? CODEC_MP2 : CODEC_MP3;
}
inline bool match(const uint8_t* b, size_t n, size_t i, const char* sig, size_t len) {
    if (i + len > n) return false;
    for (size_t k = 0; k < len; ++k) if (b[i + k] != (uint8_t)sig[k]) return false;
    return true;
}
} // namespace detail

// Find where the audio file starts inside `b` (searching from `from`). Returns the
// codec + offset, or CODEC_UNKNOWN if nothing recognizable is found.
inline Codec findAudioStart(const uint8_t* b, size_t n, size_t from, size_t& outOff) {
    using namespace detail;
    for (size_t i = from; i + 4 <= n; ++i) {
        if (match(b, n, i, "OggS", 4)) { outOff = i; return CODEC_OGG; }
        if (match(b, n, i, "ID3",  3)) { outOff = i; return CODEC_MP3; }
        if (match(b, n, i, "fLaC", 4)) { outOff = i; return CODEC_FLAC; }
        if (match(b, n, i, "RIFF", 4) && match(b, n, i + 8, "WAVE", 4)) { outOff = i; return CODEC_WAV; }
        if (isMp3Frame(b, n, i)) { outOff = i; return CODEC_MP3; }
    }
    outOff = n;
    return CODEC_UNKNOWN;
}

// True if the bytes look like a GW2 audio packfile (or a raw audio file).
inline bool isAudio(const uint8_t* b, size_t n) {
    if (n >= 12 && b[0] == 'P' && b[1] == 'F') {
        const char* c = (const char*)b + 8;
        if (!std::memcmp(c, "ASND", 4) || !std::memcmp(c, "AMSP", 4) ||
            !std::memcmp(c, "ABNK", 4))
            return true;
    }
    // Raw audio entry (rare): starts directly with a known signature.
    size_t off = 0;
    return findAudioStart(b, n, 0, off) != CODEC_UNKNOWN && off < 64;
}

// Codec of an audio file that starts exactly at b[0] (an already-sliced clip, or a
// struct-exact audioData span), or CODEC_UNKNOWN when b[0] is not an audio signature.
inline Codec codecAt(const uint8_t* b, size_t n) {
    using namespace detail;
    if (!b) return CODEC_UNKNOWN;
    if (match(b, n, 0, "OggS", 4)) return CODEC_OGG;
    if (match(b, n, 0, "ID3",  3)) return CODEC_MP3;
    if (match(b, n, 0, "fLaC", 4)) return CODEC_FLAC;
    if (match(b, n, 0, "RIFF", 4) && match(b, n, 8, "WAVE", 4)) return CODEC_WAV;
    if (isMp3Frame(b, n, 0)) return CODEC_MP3;
    return CODEC_UNKNOWN;
}

// The old signature scan, kept as the fallback for files the struct walk cannot read
// (and for raw `asnd` blobs, which are not packfiles): each maximal run of >= 3 chained
// MP3 frames is one clip (a bank concatenates several, each preceded by a small header);
// an OggS/fLaC/RIFF marker before the first MP3 frame yields one blob to the end.
inline std::vector<Clip> extractByFrameScan(const uint8_t* b, size_t n) {
    using namespace detail;
    std::vector<Clip> clips;
    if (!b || n < 4) return clips;

    bool pf = (n >= 12 && b[0] == 'P' && b[1] == 'F');
    size_t searchFrom = pf ? 12 : 0; // past the PF header, if any

    // Non-MP3 containers: a single blob to EOF.
    {
        size_t off = 0;
        Codec c = CODEC_UNKNOWN;
        for (size_t i = searchFrom; i + 4 <= n; ++i) {
            if (match(b, n, i, "OggS", 4)) { c = CODEC_OGG; off = i; break; }
            if (match(b, n, i, "fLaC", 4)) { c = CODEC_FLAC; off = i; break; }
            if (match(b, n, i, "RIFF", 4) && match(b, n, i + 8, "WAVE", 4)) { c = CODEC_WAV; off = i; break; }
            if (isMp3Frame(b, n, i) || match(b, n, i, "ID3", 3)) break; // MP3 -> handled below
        }
        if (c != CODEC_UNKNOWN) {
            Clip clip; clip.name = "sound"; clip.codec = c; clip.offset = off;
            clip.data.assign(b + off, b + n);
            clips.push_back(std::move(clip));
            return clips;
        }
    }

    // MP3: walk frames. Each maximal run of >= kMinFrames contiguous frames is one sound.
    const int kMinFrames = 3;
    size_t i = searchFrom;
    while (i + 4 <= n) {
        size_t fl = mp3FrameLen(b, n, i);
        if (fl == 0) { ++i; continue; }
        size_t start = i;
        int frames = 0;
        while (i + 4 <= n) {
            size_t l = mp3FrameLen(b, n, i);
            if (l == 0) break;
            i += l; ++frames;
        }
        if (frames >= kMinFrames) {
            Clip clip;
            clip.name = "sound " + std::to_string(clips.size() + 1);
            clip.codec = CODEC_MP3;
            clip.offset = start;
            clip.data.assign(b + start, b + (i > n ? n : i));
            clips.push_back(std::move(clip));
        }
    }
    return clips;
}

// ---- what an audio span holds ---------------------------------------------------
// A struct-exact audioData span is classified before anything calls it audio: the bytes
// must be a whole, valid file of a known container from their first byte to their last,
// or they are reported as likely encrypted (long, high-entropy, no audio structure) or
// unsupported (anything else). A whole file is playable only in a codec the player
// decodes (MP3, Ogg Vorbis); a whole WAV or FLAC is export-only (review R46b M5a).
namespace detail {
// MPEG frames chained from b[from]: complete frames only (a frame whose length runs past
// n is not counted), and where the last complete one ends. `same` stops the chain at the
// first frame whose MPEG version, layer or sample rate differs from the first frame's.
struct FrameChain { int frames = 0; size_t end = 0; };
inline FrameChain mp3Chain(const uint8_t* b, size_t n, size_t from, int stopAfter, bool same = false) {
    FrameChain c; c.end = from;
    size_t i = from;
    uint8_t kind = 0;   // version, layer and sample-rate bits of the first frame
    while (c.frames < stopAfter && i <= n && n - i >= 4) {
        const size_t l = mp3FrameLen(b, n, i);
        if (!l || l > n - i) break;
        const uint8_t k = uint8_t(((b[i + 1] >> 1) & 0x0F) << 2 | ((b[i + 2] >> 2) & 0x3));
        if (same && c.frames && k != kind) break;
        if (!c.frames) kind = k;
        i += l; ++c.frames; c.end = i;
    }
    return c;
}
inline uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
// A whole APE tag occupying exactly b[from, end): an optional 32-byte header, items, then a
// 32-byte footer ("APETAGEX", version 1000 or 2000, size = items + footer, item count, flags,
// eight zero bytes) whose size reaches back exactly to `from`; each item {value size, flags,
// key of 2..255 printable ASCII bytes, 0, value} inside the tag, as many as the footer counts,
// filling it (review R46c M5a: the bare marker, or the marker and 300 arbitrary bytes, used to
// pass as a tag).
inline bool apeTag(const uint8_t* b, size_t from, size_t end) {
    if (end < from || end - from < 32) return false;
    const uint8_t* f = b + end - 32;
    if (std::memcmp(f, "APETAGEX", 8) != 0) return false;
    const uint32_t version = le32(f + 8), size = le32(f + 12), count = le32(f + 16), flags = le32(f + 20);
    if (version != 1000 && version != 2000) return false;
    for (int k = 24; k < 32; ++k) if (f[k]) return false;
    if (flags & 0x20000000u) return false;                       // the footer says it is a header
    const bool header = version == 2000 && (flags & 0x80000000u);
    if (size < 32 || size > end - from || (header && end - from - size != 32) || (!header && end - from != size)) return false;
    size_t pos = from;
    if (header) {
        const uint8_t* h = b + from;
        if (std::memcmp(h, "APETAGEX", 8) != 0 || le32(h + 8) != version || le32(h + 12) != size || le32(h + 16) != count ||
            !(le32(h + 20) & 0x20000000u))
            return false;
        pos += 32;
    }
    const size_t items = end - 32;
    for (uint32_t i = 0; i < count; ++i) {
        if (items - pos < 8) return false;
        const size_t value = le32(b + pos);
        pos += 8;
        size_t key = 0;
        while (pos + key < items && b[pos + key] != 0) {
            if (b[pos + key] < 0x20 || b[pos + key] > 0x7E) return false;
            ++key;
        }
        if (pos + key == items || key < 2 || key > 255) return false;
        pos += key + 1;
        if (value > items - pos) return false;
        pos += value;
    }
    return pos == items;
}
// What may follow the last MP3 frame at b[end..n): nothing, an ID3v1 tag ("TAG", the last 128
// bytes), a whole APE tag (apeTag), or an APE tag and then an ID3v1 tag.
inline bool mp3TailAt(const uint8_t* b, size_t n, size_t end) {
    if (end == n) return true;
    const bool id3v1 = n - end >= 128 && match(b, n, n - 128, "TAG", 3);
    if (id3v1 && n - end == 128) return true;
    return apeTag(b, end, id3v1 ? n - 128 : n);
}
// A whole MP3 stream from b[from] to n: complete frames of one MPEG version, layer and
// sample rate, chained to the end of the span or to whole trailing tags (mp3TailAt). A chain
// that stops short, or whose last frame is cut (review R46b M5a: a real voice with ten bytes
// cut from its end used to pass after its first three frames), is not a whole stream.
inline bool mp3StreamAt(const uint8_t* b, size_t n, size_t from) {
    const FrameChain c = mp3Chain(b, n, from, 1 << 30, true);
    return c.frames != 0 && mp3TailAt(b, n, c.end);
}
// Size including the header and optional v2.4 footer. A malformed tag cannot
// supply a trustworthy start for either an MPEG stream or a wrapped ASND.
inline size_t id3Size(const uint8_t* b, size_t n) {
    if (n < 10 || !match(b, n, 0, "ID3", 3) || b[3] < 2 || b[3] > 4 || b[4] == 0xFF) return 0;
    if ((b[6] | b[7] | b[8] | b[9]) & 0x80) return 0;
    size_t tag = 10 + ((size_t(b[6]) << 21) | (size_t(b[7]) << 14) | (size_t(b[8]) << 7) | size_t(b[9]));
    if (b[3] == 4 && (b[5] & 0x10)) tag += 10;
    return tag <= n ? tag : 0;
}

inline Codec id3Mp3(const uint8_t* b, size_t n) {
    const size_t tag = id3Size(b, n);
    return tag && tag < n && mp3StreamAt(b, n, tag) ? mpegLayerCodec(b, tag) : CODEC_UNKNOWN;
}
// The Ogg page checksum (CRC-32, polynomial 0x04C11DB7, not reflected, initial 0).
inline uint32_t oggCrc(const uint8_t* b, size_t n, size_t crcAt) {
    static const auto table = [] {
        struct T { uint32_t v[256]; } t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t r = i << 24;
            for (int k = 0; k < 8; ++k) r = (r & 0x80000000u) ? (r << 1) ^ 0x04C11DB7u : r << 1;
            t.v[i] = r;
        }
        return t;
    }();
    uint32_t crc = 0;
    for (size_t i = 0; i < n; ++i) {
        const uint8_t byte = (i >= crcAt && i < crcAt + 4) ? 0 : b[i];
        crc = (crc << 8) ^ table.v[((crc >> 24) ^ byte) & 0xFF];
    }
    return crc;
}
// A whole Ogg Vorbis stream from b[0] to n: one logical stream of pages that each fit,
// carry a valid checksum and follow in sequence, the first marked beginning-of-stream and
// holding only the identification header, the last marked end-of-stream and ending
// exactly at n; and, as packets, a real identification header (version 0, channels and
// rate nonzero, block sizes 64..8192 in order, framing bit set), a comment header whose
// vendor string and comments fit and end in the framing bit, a setup header that holds a
// codebook, and at least one audio packet (review R46b M5a: a 35-byte first page holding
// only "\x01vorbis" used to pass; R46c M5a: so did a comment header declaring a comment it
// lacked and a setup header that was only its signature). The codebooks themselves are not
// decoded. `why` says what failed.
inline bool oggVorbis(const uint8_t* b, size_t n, std::string* why = nullptr) {
    auto no = [&](const char* w) { if (why) *why = w; return false; };
    if (n < 28 || !match(b, n, 0, "OggS", 4)) return no("no Ogg page at the start");
    uint32_t serial = 0, seq = 0;
    size_t pos = 0, packets = 0, audio = 0;
    std::string packet;        // the packet being reassembled (headers only are kept)
    bool open = false;         // a packet continues onto the next page
    bool eos = false;
    for (uint32_t page = 0; pos < n; ++page) {
        if (eos) return no("data after the end-of-stream page");
        if (n - pos < 27 || !match(b, n, pos, "OggS", 4)) return no("the Ogg pages do not run to the end of the data");
        const uint8_t* p = b + pos;
        if (p[4] != 0 || (p[5] & ~0x07)) return no("an Ogg page has an unknown version or flags");
        const size_t segs = p[26];
        if (n - pos - 27 < segs) return no("an Ogg page's segment table runs past the end");
        size_t body = 0;
        for (size_t k = 0; k < segs; ++k) body += p[27 + k];
        const size_t len = 27 + segs + body;
        if (n - pos < len) return no("an Ogg page runs past the end of the data");
        if (oggCrc(p, len, 22) != le32(p + 22)) return no("an Ogg page fails its checksum");
        const bool cont = (p[5] & 0x01) != 0, bos = (p[5] & 0x02) != 0;
        eos = (p[5] & 0x04) != 0;
        if (page == 0) {
            if (!bos || cont) return no("the first Ogg page does not begin the stream");
            serial = le32(p + 14); seq = le32(p + 18);
        } else {
            if (bos) return no("a second Ogg stream begins inside the data");
            if (le32(p + 14) != serial) return no("Ogg pages of more than one stream");
            if (le32(p + 18) != ++seq) return no("an Ogg page is missing or out of order");
        }
        if (cont != open) return no("an Ogg packet's continuation does not match");
        size_t at = pos + 27 + segs;
        for (size_t k = 0; k < segs; ++k) {
            const size_t lace = p[27 + k];
            if (packets < 3) packet.append(reinterpret_cast<const char*>(b + at), lace);
            else if (!open && lace) audio += (b[at] & 1) == 0;   // the first byte of an audio packet
            at += lace;
            open = lace == 255;
            if (open) continue;
            if (packets < 3) {   // a header packet is complete
                const auto* h = reinterpret_cast<const uint8_t*>(packet.data());
                const size_t hl = packet.size();
                static const uint8_t kType[3] = {1, 3, 5};
                if (hl < 7 || h[0] != kType[packets] || std::memcmp(h + 1, "vorbis", 6) != 0)
                    return no(packets == 0 ? "no Vorbis identification header" : packets == 1 ? "no Vorbis comment header"
                                                                                               : "no Vorbis setup header");
                if (packets == 0) {
                    if (hl != 30) return no("the Vorbis identification header is not valid");
                    const unsigned bs0 = h[28] & 0x0F, bs1 = h[28] >> 4;
                    if (le32(h + 7) != 0 || h[11] == 0 || le32(h + 12) == 0 || bs0 < 6 || bs1 > 13 || bs0 > bs1 || !(h[29] & 1))
                        return no("the Vorbis identification header is not valid");
                    if (k + 1 != segs || at != pos + len) return no("the Vorbis identification header is not alone on the first page");
                } else if (packets == 1) {
                    // The vendor string, the comment count, each comment's length and bytes,
                    // then the framing bit (review R46c M5a: only the vendor used to be checked).
                    size_t at2 = 7;
                    auto take = [&](size_t& v) {
                        if (hl - at2 < 4) return false;
                        v = le32(h + at2); at2 += 4;
                        return true;
                    };
                    size_t vl = 0, count = 0;
                    if (!take(vl) || vl > hl - at2) return no("the Vorbis comment header is cut short");
                    at2 += vl;
                    if (!take(count)) return no("the Vorbis comment header is cut short");
                    for (size_t k2 = 0; k2 < count; ++k2) {
                        if (!take(vl) || vl > hl - at2) return no("the Vorbis comment header is cut short");
                        at2 += vl;
                    }
                    if (at2 == hl) return no("the Vorbis comment header is cut short");
                    if (!(h[at2] & 1)) return no("the Vorbis comment header has no framing bit");
                } else if (hl < 17 || std::memcmp(h + 8, "BCV", 3) != 0 || h[hl - 1] == 0) {
                    // The setup header: the codebook count, then the first codebook's sync
                    // ("BCV"), its dimensions (16 bits) and entries (24 bits), and more after
                    // them; it ends with the framing bit, so its last byte is never zero
                    // (review R46c M5a: the bare seven-byte signature used to pass; R46d: so
                    // did the sync with nothing after it).
                    return no("the Vorbis setup header is not valid");
                }
                packet.clear();
            }
            ++packets;
        }
        if (page == 0 && packets != 1) return no("the Vorbis identification header is not alone on the first page");
        pos += len;
    }
    if (open) return no("the last Ogg packet is cut short");
    if (!eos) return no("the last Ogg page does not end the stream");
    if (packets < 3) return no("the Vorbis headers are incomplete");
    if (!audio) return no("no Vorbis audio packets");
    return true;
}
// A whole RIFF/WAVE file from b[0] to n: chunks that fit, ending exactly at the RIFF size
// (which ends exactly at n), with a valid "fmt " chunk before a nonempty "data" chunk
// (review R46b M5a: a WAV holding only its fmt chunk used to pass). For uncompressed samples
// the block align is one sample per channel and the data holds whole blocks (review R46c
// M5a: one byte of 16-bit PCM used to pass).
inline bool riffWave(const uint8_t* b, size_t n, std::string* why = nullptr) {
    auto no = [&](const char* w) { if (why) *why = w; return false; };
    if (n < 12 || !match(b, n, 0, "RIFF", 4) || !match(b, n, 8, "WAVE", 4)) return no("no RIFF/WAVE header");
    if (size_t(le32(b + 4)) != n - 8) return no("the RIFF size does not match the data");
    bool fmt = false, data = false, pcm = false;
    size_t block = 0, pos = 12;
    while (pos < n) {
        if (n - pos < 8) return no("a RIFF chunk header is cut short");
        const size_t size = le32(b + pos + 4), padded = size + (size & 1);
        if (padded > n - pos - 8) return no("a RIFF chunk runs past the end of the data");
        if (match(b, n, pos, "fmt ", 4)) {
            const uint8_t* f = b + pos + 8;
            if (size < 16 || (f[0] | f[1]) == 0 || (f[2] | f[3]) == 0 || le32(f + 4) == 0 || (f[12] | f[13]) == 0)
                return no("the WAV fmt chunk is not valid");
            const unsigned tag = f[0] | f[1] << 8, channels = f[2] | f[3] << 8, bits = f[14] | f[15] << 8;
            block = f[12] | f[13] << 8;
            // Uncompressed samples (PCM, IEEE float, or extensible): a block is one sample per channel.
            pcm = tag == 1 || tag == 3 || tag == 0xFFFE;
            if (pcm && (bits == 0 || block != channels * ((bits + 7) / 8))) return no("the WAV fmt chunk is not valid");
            fmt = true;
        } else if (match(b, n, pos, "data", 4)) {
            if (!fmt) return no("the WAV data chunk comes before its fmt chunk");
            if (size == 0) return no("the WAV data chunk is empty");
            if (pcm && size % block != 0) return no("the WAV data chunk does not hold whole sample frames");
            data = true;
        }
        pos += 8 + padded;
    }
    if (!fmt) return no("no WAV fmt chunk");
    if (!data) return no("no WAV data chunk");
    return true;
}
// FLAC's frame-header CRC-8 (polynomial 0x07) and frame CRC-16 (polynomial 0x8005), both
// not reflected, initial 0.
inline uint8_t flacCrc8(const uint8_t* b, size_t n) {
    uint8_t crc = 0;
    for (size_t i = 0; i < n; ++i) {
        crc ^= b[i];
        for (int k = 0; k < 8; ++k) crc = uint8_t((crc & 0x80) ? (crc << 1) ^ 0x07 : crc << 1);
    }
    return crc;
}
inline uint16_t flacCrc16Step(uint16_t crc, uint8_t byte) {
    crc ^= uint16_t(byte << 8);
    for (int k = 0; k < 8; ++k) crc = uint16_t((crc & 0x8000) ? (crc << 1) ^ 0x8005 : crc << 1);
    return crc;
}
inline uint16_t flacCrc16(const uint8_t* b, size_t n) {
    uint16_t crc = 0;
    for (size_t i = 0; i < n; ++i) crc = flacCrc16Step(crc, b[i]);
    return crc;
}
// The length of a valid FLAC frame header at b[i] (sync 0xFFF8/0xFFF9, no reserved codes, the
// coded frame or sample number, the optional block size and sample rate, and a matching CRC-8),
// or 0. `block`, when given, receives the frame's block size in samples.
inline size_t flacFrameHeader(const uint8_t* b, size_t n, size_t i, uint32_t* block = nullptr) {
    if (n - i < 6 || b[i] != 0xFF || (b[i + 1] & 0xFE) != 0xF8) return 0;
    const unsigned bs = b[i + 2] >> 4, sr = b[i + 2] & 0x0F, ch = b[i + 3] >> 4, ss = (b[i + 3] >> 1) & 0x7;
    if (bs == 0 || sr == 15 || ch > 10 || ss == 3 || (b[i + 3] & 1)) return 0;
    size_t p = i + 4;
    // The UTF-8-style coded number: 1..7 bytes.
    const uint8_t lead = b[p];
    size_t extra = 0;
    if (lead < 0x80) extra = 0;
    else if ((lead & 0xE0) == 0xC0) extra = 1;
    else if ((lead & 0xF0) == 0xE0) extra = 2;
    else if ((lead & 0xF8) == 0xF0) extra = 3;
    else if ((lead & 0xFC) == 0xF8) extra = 4;
    else if ((lead & 0xFE) == 0xFC) extra = 5;
    else if (lead == 0xFE) extra = 6;
    else return 0;
    if (n - p < 1 + extra) return 0;
    for (size_t k = 1; k <= extra; ++k) if ((b[p + k] & 0xC0) != 0x80) return 0;
    p += 1 + extra;
    const size_t at = p;   // the optional 8- or 16-bit block size less one
    p += bs == 6 ? 1 : bs == 7 ? 2 : 0;
    p += sr == 12 ? 1 : (sr == 13 || sr == 14) ? 2 : 0;
    if (p >= n) return 0;
    if (flacCrc8(b + i, p - i) != b[p]) return 0;
    if (block)
        *block = bs == 1 ? 192u : bs <= 5 ? 576u << (bs - 2) : bs == 6 ? b[at] + 1u
               : bs == 7 ? (uint32_t(b[at]) << 8 | b[at + 1]) + 1u : 256u << (bs - 8);
    return p + 1 - i;
}
// Big-endian bit fields of b[0..end), never read past end.
struct FlacBits {
    const uint8_t* b;
    size_t end;
    uint64_t bit;   // from b[0]
    uint64_t left() const { return uint64_t(end) * 8 - bit; }
    bool skip(uint64_t k) {
        if (k > left()) return false;
        bit += k;
        return true;
    }
    bool read(unsigned k, uint32_t& v) {   // k <= 32
        if (k > left()) return false;
        v = 0;
        for (unsigned i = 0; i < k; ++i, ++bit) v = (v << 1) | ((b[bit >> 3] >> (7 - (bit & 7))) & 1u);
        return true;
    }
    bool unary() {   // zero bits up to and including a one
        for (;;) {
            if (!left()) return false;
            if ((bit & 7) == 0 && b[bit >> 3] == 0) { bit += 8; continue; }
            const bool one = (b[bit >> 3] >> (7 - (bit & 7))) & 1u;
            ++bit;
            if (one) return true;
        }
    }
};
// The end (just past its CRC-16) of the whole FLAC frame at b[i], or 0, with its block size in
// `samples`. The frame is parsed to the bit as encoded: the header (flacFrameHeader), then one
// subframe per channel (CONSTANT, VERBATIM, FIXED or LPC, wasted bits, the side channel's extra
// bit, Rice or Rice2 partitions, escaped partitions), the zero bits to the byte boundary, and the
// CRC-16 of all of it in the two bytes that follow. Samples are skipped, not reconstructed.
// `streamBps` is STREAMINFO's sample size, for a header that defers to it. (Review R46d: the end
// used to be the first place the running CRC came out zero, and a stored CRC whose low byte is
// zero is such a place one byte early.)
inline size_t flacFrameEnd(const uint8_t* b, size_t n, size_t i, unsigned streamBps, uint32_t* samples) {
    uint32_t block = 0;
    const size_t h = flacFrameHeader(b, n, i, &block);
    if (!h) return 0;
    const unsigned ch = b[i + 3] >> 4, ss = (b[i + 3] >> 1) & 0x7;
    static const unsigned kBps[8] = {0, 8, 12, 0, 16, 20, 24, 32};
    const unsigned bps = ss ? kBps[ss] : streamBps;
    const unsigned channels = ch < 8 ? ch + 1 : 2;
    const unsigned side = ch == 9 ? 0 : (ch == 8 || ch == 10) ? 1 : 99;   // the channel with one more bit
    FlacBits r{b, n, uint64_t(i + h) * 8};
    uint32_t v = 0;
    // Rice- or Rice2-coded residual of one subframe after `order` warm-up samples.
    auto residual = [&](uint32_t order) {
        uint32_t method = 0, po = 0;
        if (!r.read(2, method) || method > 1 || !r.read(4, po)) return false;
        const unsigned paramBits = method ? 5 : 4, escape = method ? 31 : 15;
        const uint32_t per = block >> po;
        if ((per << po) != block || per < order) return false;
        for (uint32_t part = 0; part < (1u << po); ++part) {
            const uint32_t count = part ? per : per - order;
            uint32_t param = 0;
            if (!r.read(paramBits, param)) return false;
            if (param == escape) {
                if (!r.read(5, v) || !r.skip(uint64_t(v) * count)) return false;
                continue;
            }
            for (uint32_t k = 0; k < count; ++k)
                if (!r.unary() || !r.skip(param)) return false;
        }
        return true;
    };
    for (unsigned c = 0; c < channels; ++c) {
        uint32_t type = 0, wasted = 0;
        if (!r.read(1, v) || v != 0 || !r.read(6, type) || !r.read(1, wasted)) return 0;
        unsigned bits = bps + (c == side ? 1 : 0);
        if (wasted) {
            const uint64_t at = r.bit;
            if (!r.unary()) return 0;
            const uint64_t k = r.bit - at;   // k - 1 zero bits, then a one
            if (k >= bits) return 0;
            bits -= unsigned(k);
        }
        if (type == 0) {                                  // CONSTANT
            if (!r.skip(bits)) return 0;
        } else if (type == 1) {                           // VERBATIM
            if (!r.skip(uint64_t(bits) * block)) return 0;
        } else if (type >= 8 && type <= 12) {             // FIXED, order 0..4
            const uint32_t order = type - 8;
            if (order > block || !r.skip(uint64_t(bits) * order) || !residual(order)) return 0;
        } else if (type >= 32) {                          // LPC, order 1..32
            const uint32_t order = (type & 31) + 1;
            uint32_t precision = 0;
            if (order > block || !r.skip(uint64_t(bits) * order) || !r.read(4, precision) || precision == 15 ||
                !r.skip(5) || !r.skip(uint64_t(precision + 1) * order) || !residual(order))
                return 0;
        } else {
            return 0;                                     // a reserved subframe type
        }
    }
    if (r.bit & 7) {
        const unsigned pad = 8 - unsigned(r.bit & 7);
        if (!r.read(pad, v) || v != 0) return 0;
    }
    const size_t end = size_t(r.bit >> 3);
    if (n - end < 2 || flacCrc16(b + i, end - i) != (uint16_t(b[end]) << 8 | b[end + 1])) return 0;
    if (samples) *samples = block;
    return end + 2;
}
// A whole FLAC file from b[0]: "fLaC", a valid STREAMINFO first, metadata blocks that fit
// up to the one marked last, then whole frames (flacFrameEnd) back to back exactly to n,
// holding as many samples as STREAMINFO's total when that is not 0 (unknown) (review R46b
// M5a: a FLAC holding only STREAMINFO used to pass; R46c M5a: so did metadata and six
// frame-header bytes, or a file cut inside its last frame; R46d: a file cut after a whole
// frame passed, and a valid last frame whose CRC ends in a zero byte did not). FLAC is
// export-only.
inline bool flacStream(const uint8_t* b, size_t n, std::string* why = nullptr) {
    auto no = [&](const char* w) { if (why) *why = w; return false; };
    if (n < 42 || !match(b, n, 0, "fLaC", 4)) return no("no FLAC STREAMINFO");
    if ((b[4] & 0x7F) != 0 || b[5] != 0 || b[6] != 0 || b[7] != 34) return no("the first FLAC block is not STREAMINFO");
    const uint8_t* si = b + 8;
    const uint32_t rate = (uint32_t(si[10]) << 12) | (uint32_t(si[11]) << 4) | (si[12] >> 4);
    const unsigned bps = (((si[12] & 1u) << 4) | (si[13] >> 4)) + 1;
    const uint64_t total = (uint64_t(si[13] & 0x0F) << 32) | (uint64_t(si[14]) << 24) | (uint64_t(si[15]) << 16) |
                           (uint64_t(si[16]) << 8) | si[17];
    if ((si[0] << 8 | si[1]) < 16 || rate == 0 || bps < 4) return no("the FLAC STREAMINFO is not valid");
    size_t pos = 4;
    for (;;) {
        if (n - pos < 4) return no("a FLAC metadata block is cut short");
        const bool last = (b[pos] & 0x80) != 0;
        if ((b[pos] & 0x7F) == 127) return no("a FLAC metadata block has an invalid type");
        const size_t len = (size_t(b[pos + 1]) << 16) | (size_t(b[pos + 2]) << 8) | b[pos + 3];
        if (len > n - pos - 4) return no("a FLAC metadata block runs past the end of the data");
        pos += 4 + len;
        if (last) break;
    }
    if (pos == n || !flacFrameHeader(b, n, pos)) return no("no FLAC audio frames");
    uint64_t counted = 0;
    while (pos < n) {
        uint32_t samples = 0;
        const size_t next = flacFrameEnd(b, n, pos, bps, &samples);
        if (!next) return no("the FLAC frames do not run whole to the end of the data");
        counted += samples;
        pos = next;
    }
    if (total && counted != total) return no("the FLAC frames do not hold the samples STREAMINFO declares");
    return true;
}
// Shannon entropy of b[0..min(n, 64 KiB)), bits per byte.
inline double entropy(const uint8_t* b, size_t n) {
    if (n > 65536) n = 65536;
    if (!n) return 0;
    size_t h[256] = {};
    for (size_t i = 0; i < n; ++i) ++h[b[i]];
    double e = 0;
    for (size_t k = 0; k < 256; ++k)
        if (h[k]) { const double p = double(h[k]) / double(n); e -= p * std::log2(p); }
    return e;
}
} // namespace detail

// The likely-encrypted rule (review R46b M5b): at least kHighEntropyMinBytes bytes, and at
// least kHighEntropyBits bits per byte over the first min(length, 64 KiB). Both are fixed
// against the observed data, not derived from a random-sample model: the 2026-12-16 dat's
// 165,880 filled bank slots that are not audio are 840..551,160 bytes with entropy at least
// 7.7421 (R46b's independent census), so all of them pass, while short or repetitive data
// (32 bytes of "ABCD", 2.0 bits) cannot. Uniform random bytes average about 7.64 bits at 512
// bytes, so a short random span is called unsupported rather than encrypted: the rule errs
// towards the label that claims less. High entropy alone cannot tell ciphertext from
// compressed or unknown data, so the label stays "likely".
inline constexpr size_t kHighEntropyMinBytes = 512;
inline constexpr double kHighEntropyBits = 7.7;

// The codec of a whole, valid audio file that starts exactly at b[0] and ends exactly at
// b[n], or CODEC_UNKNOWN (with `why`, when given, saying what failed for a recognised
// container). MP3 / MP2 / MP1 (by the first frame's layer): complete, consistent frames to
// the end, after an ID3v2 tag if there is one; Ogg Vorbis: oggVorbis; WAV: riffWave; FLAC: flacStream. A lone frame-sync pattern
// occurs by chance in about one random buffer in a few thousand, and the dat holds over a
// hundred thousand encrypted spans (EXT1 census, 2026-12-16), so a signature alone is
// never enough.
inline Codec audioCodecOf(const uint8_t* b, size_t n, std::string* why = nullptr) {
    using namespace detail;
    if (!b || n < 4) return CODEC_UNKNOWN;
    if (match(b, n, 0, "ID3", 3)) {
        if (const Codec c = id3Mp3(b, n)) return c;
        if (why) *why = "ID3 tag without a whole MP3 stream after it";
        return CODEC_UNKNOWN;
    }
    if (match(b, n, 0, "OggS", 4)) return oggVorbis(b, n, why) ? CODEC_OGG : CODEC_UNKNOWN;
    if (match(b, n, 0, "RIFF", 4)) return riffWave(b, n, why) ? CODEC_WAV : CODEC_UNKNOWN;
    if (match(b, n, 0, "fLaC", 4)) return flacStream(b, n, why) ? CODEC_FLAC : CODEC_UNKNOWN;
    if (mp3StreamAt(b, n, 0)) return mpegLayerCodec(b, 0);
    // Frames that chain from the start but do not reach the end: a cut or damaged MP3.
    if (mp3Chain(b, n, 0, 3).frames >= 3) {
        if (why) *why = "MP3 frames that stop before the end of the data";
        return CODEC_UNKNOWN;
    }
    return CODEC_UNKNOWN;
}

// Whether castlemist's player decodes this codec (castlemist::snd: dr_mp3, all three MPEG
// layers; stb_vorbis).
inline bool playableCodec(Codec c) { return isMpeg(c) || c == CODEC_OGG; }
// The codecs playableCodec accepts, by codecName, for the words that tell a user why a sound is
// not played (review R46d: they still said "MP3 and Ogg Vorbis" after MP1 and MP2 played).
inline constexpr char kPlayerCodecs[] = "MP1, MP2, MP3 and Ogg Vorbis";

// "" for a codec the player decodes, else why a whole file of it is only exported:
// "export only: WAV (the player decodes MP1, MP2, MP3 and Ogg Vorbis)".
inline std::string exportOnlyStatus(Codec c) {
    if (playableCodec(c)) return {};
    return std::string("export only: ") + codecName(c) + " (the player decodes " + kPlayerCodecs + ")";
}

namespace detail {
// Where a container that records its own end stops inside b[0..n): an Ogg stream after its
// first end-of-stream page, a RIFF file at its declared size. n when it does not say, or says
// something past n (the validation that follows then refuses it).
inline size_t declaredEnd(Codec c, const uint8_t* b, size_t n) {
    if (c == CODEC_WAV && n >= 8) {
        const uint64_t end = uint64_t(le32(b + 4)) + 8;
        return end <= n ? size_t(end) : n;
    }
    if (c == CODEC_OGG) {
        for (size_t pos = 0; n - pos >= 27 && match(b, n, pos, "OggS", 4);) {
            const size_t segs = b[pos + 26];
            if (n - pos - 27 < segs) break;
            size_t len = 27 + segs;
            for (size_t k = 0; k < segs; ++k) len += b[pos + 27 + k];
            if (n - pos < len) break;
            const bool eos = (b[pos + 5] & 0x04) != 0;
            pos += len;
            if (eos) return pos;
        }
    }
    return n;
}
} // namespace detail

// The fallback for an entry the struct walk cannot read (review R46c M5a): the signature scan
// (extractByFrameScan) only proposes candidates, and each is kept only when it is a whole, valid
// file (audioCodecOf), cut first at the end its container records (an Ogg stream at its
// end-of-stream page, a RIFF at its size), since the scan runs those to the end of the entry. A
// frame run whose last frame is cut, a damaged page, a bare first page or a fmt-only WAV is
// dropped, never offered as a clip. extractByFrameScan itself is unchanged, for the census to
// compare against.
inline std::vector<Clip> recoverClips(const uint8_t* b, size_t n) {
    std::vector<Clip> out;
    for (Clip& c : extractByFrameScan(b, n)) {
        const size_t len = detail::declaredEnd(c.codec, c.data.data(), c.data.size());
        const Codec k = audioCodecOf(c.data.data(), len);
        if (k == CODEC_UNKNOWN) continue;
        c.data.resize(len);
        c.codec = k;
        if (c.name != "sound") c.name = "sound " + std::to_string(out.size() + 1);   // MP3 runs, renumbered
        out.push_back(std::move(c));
    }
    return out;
}

// What an audioData span holds.
struct AudioCheck {
    enum Kind { Audio, Encrypted, Unsupported };
    Kind        kind = Unsupported;
    Codec       codec = CODEC_UNKNOWN;   // Audio only
    size_t      pad = 0;                 // Audio: leading zero bytes before the file (skipped)
    std::string note;                    // Unsupported: why
    bool playable() const { return kind == Audio && playableCodec(codec); }
};

// Classify an audioData span:
//  - Audio: after any leading zero bytes, a whole, valid file to the end (audioCodecOf).
//    Playable when the player decodes its codec (playableCodec), else export-only;
//  - Encrypted ("likely encrypted"): no audio structure, at least kHighEntropyMinBytes
//    long and at least kHighEntropyBits bits per byte. That is what ciphertext looks like;
//    it is not proof of encryption;
//  - Unsupported: anything else (empty, all zero, a container that does not validate, or
//    bytes that are neither audio nor long and high-entropy). Never played or exported.
inline AudioCheck classifyAudio(const uint8_t* b, size_t n) {
    using namespace detail;
    AudioCheck r;
    if (!b || n == 0) { r.note = "no audio data"; return r; }
    size_t z = 0;
    while (z < n && b[z] == 0) ++z;
    if (z == n) { r.note = "audio data is all zero"; return r; }
    std::string why;
    const Codec c = audioCodecOf(b + z, n - z, &why);
    if (c != CODEC_UNKNOWN) { r.kind = AudioCheck::Audio; r.codec = c; r.pad = z; return r; }
    // A container that is recognised but does not validate is a damaged or unknown file,
    // not ciphertext.
    if (!why.empty()) { r.note = why; return r; }
    if (n >= kHighEntropyMinBytes && entropy(b, n) >= kHighEntropyBits) { r.kind = AudioCheck::Encrypted; return r; }
    r.note = n < kHighEntropyMinBytes ? "no supported audio stream (too short to judge)" : "no supported audio stream";
    return r;
}

// ---- struct walk ------------------------------------------------------------
// Both walkers read the packfile directly (tightly packed structs, self-relative
// pointers whose width is (pfVersion & 4) ? 8 : 4; see castlemist/core/packfile.h).
// Every struct must fit in its chunk, and every array it points at must lie inside that
// chunk too; pointer arithmetic is checked before it is done, so a corrupt file is
// reported, never read past its chunk.
namespace detail {
struct PfView {
    const uint8_t* b = nullptr;
    size_t n = 0;
    int ps = 4;          // pointer width
    size_t lo = 0, hi = 0;   // the owning chunk's struct data [root, chunk end)
    uint32_t u8 (size_t o) const { return o < n ? b[o] : 0; }
    uint32_t u16(size_t o) const { return o < n && n - o >= 2 ? (uint32_t)(b[o] | (b[o + 1] << 8)) : 0; }
    uint32_t u32(size_t o) const {
        return o < n && n - o >= 4 ? (uint32_t)(b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | ((uint32_t)b[o + 3] << 24)) : 0;
    }
    float f32(size_t o) const { uint32_t v = u32(o); float f; std::memcpy(&f, &v, 4); return f; }
    int64_t sptr(size_t o) const {
        if (ps == 8) {
            if (o >= n || n - o < 8) return 0;
            int64_t v; std::memcpy(&v, b + o, 8); return v;
        }
        return (int64_t)(int32_t)u32(o);
    }
    size_t aps() const { return 4 + (size_t)ps; }   // sizeof(array_ptr)
    // Self-relative pointer at `field` -> its target, when that lies in [lo, hi]. The
    // displacement is compared with the room on its side before it is applied, so no
    // value of `rel` (INT64_MIN and INT64_MAX included) can overflow.
    bool target(size_t field, int64_t rel, size_t& out) const {
        if (field < lo || field > hi) return false;
        if (rel >= 0) {
            if ((uint64_t)rel > (uint64_t)(hi - field)) return false;
            out = field + (size_t)rel;
        } else {
            const uint64_t back = (uint64_t)(-(rel + 1)) + 1;   // |rel|, also for INT64_MIN
            if (back > (uint64_t)(field - lo)) return false;
            out = field - (size_t)back;
        }
        return true;
    }
    // array_ptr at o -> {count, first}; false when the field or the span
    // [first, first + count*stride) is not inside the chunk (an empty array is fine
    // wherever its pointer points).
    bool array(size_t o, size_t stride, uint32_t& count, size_t& first) const {
        if (o < lo || o > hi || hi - o < aps()) return false;
        count = u32(o);
        if (count == 0) { first = 0; return true; }
        const int64_t rel = sptr(o + 4);
        size_t f = 0;
        if (rel == 0 || !target(o + 4, rel, f)) return false;
        if (stride && (uint64_t)count > (uint64_t)(hi - f) / stride) return false;
        first = f;
        return true;
    }
};
// Open packfile `container` and find chunk `chunk`: its version, and a view whose
// [lo, hi) is the chunk's data from the struct root to the chunk's end. A chunk whose
// declared size runs past the file, or is too small for the 8-byte chunk header plus
// `minRoot` bytes of root struct (minRoot is per version, so it is checked by the caller
// through rootFits), is refused; so is any earlier chunk too short for its own header.
inline bool openChunk(const uint8_t* b, size_t n, const char* container, const char* chunk,
                      PfView& v, uint32_t& version, std::string& why) {
    if (!b || n < 12 || b[0] != 'P' || b[1] != 'F') { why = "not a packfile"; return false; }
    if (std::memcmp(b + 8, container, 4) != 0) { why = std::string("not a ") + container + " packfile"; return false; }
    v.b = b; v.n = n; v.ps = (v.u16(2) & 4) ? 8 : 4;
    size_t pos = v.u16(6);
    if (pos < 12) { why = "packfile header size " + std::to_string(pos) + " is too small"; return false; }
    for (int guard = 0; guard < 4096 && pos <= n && n - pos >= 8; ++guard) {
        const size_t size = v.u32(pos + 4);
        const bool want = std::memcmp(b + pos, chunk, 4) == 0;
        if (size > n - pos - 8) {
            if (want) { why = std::string(chunk) + " chunk runs past the end of the file"; return false; }
            break;
        }
        // Every chunk, not only the wanted one, must hold its 8-byte header: stepping over a
        // shorter one lands inside it (review R46b, M1 follow-up; core::chunks stops there too).
        if (size < 8) {
            why = want ? std::string(chunk) + " chunk is too short for its header"
                       : std::string("a chunk before ") + chunk + " is too short for its header";
            return false;
        }
        const size_t end = pos + 8 + size;
        if (want) {
            version = v.u16(pos + 8);
            v.lo = pos + 16;
            v.hi = end;
            return true;
        }
        pos = end;
    }
    why = std::string("no ") + chunk + " chunk";
    return false;
}
// Whether the root struct of `rootSize` bytes fits in the chunk.
inline bool rootFits(const PfView& v, size_t rootSize) { return v.hi - v.lo >= rootSize; }
} // namespace detail

// One ASND (WaveformData) read by struct. Offsets are within the ASND's own bytes.
struct AsndInfo {
    uint32_t version = 0;      // ASND chunk version (WaveformDataV<n>)
    float    length = 0;       // seconds
    float    offset = 0;       // seconds (start offset; 0 for most sounds)
    uint32_t numSamples = 0;   // V1/V2 (at the engine rate, 48 kHz in the census)
    uint32_t flags = 0;
    uint32_t format = 0;       // V1/V2 `format` byte (1 on every bank entry in the census)
    uint32_t channels = 0;     // V0/V1/V2 numChannels byte
    size_t   dataOff = 0, dataLen = 0;     // the `audioData` (V0: `data`) span, exactly as stored
    size_t   audioOff = 0, audioLen = 0;   // whole(): the audio file (dataOff/dataLen less `check.pad`);
                                           // otherwise the same as dataOff/dataLen
    size_t   otherOff = 0, otherLen = 0;   // V1/V2 `otherData` span (not audio)
    AudioCheck check;                      // classifyAudio(audioData)
    Codec    codec = CODEC_UNKNOWN;        // check.codec: CODEC_UNKNOWN unless whole()
    bool whole() const { return check.kind == AudioCheck::Audio; }   // a whole, valid audio file
    bool playable() const { return check.playable(); }               // ... in a codec the player decodes
};

// Read a PF ASND by struct. False (with `why`) when it is not one, its chunk or root
// struct does not fit, or a span is outside its chunk.
inline bool parseAsnd(const uint8_t* b, size_t n, AsndInfo& out, std::string* why = nullptr) {
    using namespace detail;
    PfView v; uint32_t ver = 0; std::string err;
    if (!openChunk(b, n, "ASND", "ASND", v, ver, err)) { if (why) *why = err; return false; }
    const size_t root = v.lo;
    AsndInfo a; a.version = ver;
    size_t audioField = 0, otherField = 0, rootSize = 0;
    if (ver == 0) {          // {data[], flags, length, noteBase, noteHigh, noteLow, numChannels, numSamples, type}
        rootSize = v.aps() + 17;
        audioField = root;
    } else if (ver == 1) {   // {length, offset, crc, numSamples, loopStart, loopEnd, flags, format, 4 bytes, 3 reserved, audioData[], otherData[]}
        rootSize = 36 + 2 * v.aps();
        audioField = root + 36; otherField = audioField + v.aps();
    } else if (ver == 2) {   // {length, offset, reservedData*, 2 reserved, crc, numSamples, loopStart, loopEnd, flags, format, 3 reserved, numChannels, 3 reserved, audioData[], otherData[]}
        rootSize = 8 + (size_t)v.ps + 36 + 2 * v.aps();
        audioField = root + 8 + (size_t)v.ps + 36; otherField = audioField + v.aps();
    } else {
        if (why) *why = "unknown ASND chunk version " + std::to_string(ver);
        return false;
    }
    if (!rootFits(v, rootSize)) {
        if (why) *why = "ASND chunk too short for WaveformDataV" + std::to_string(ver);
        return false;
    }
    if (ver == 0) {
        a.flags = v.u32(root + v.aps());
        a.length = v.f32(root + v.aps() + 4);
        a.channels = v.u8(root + v.aps() + 11);
        a.numSamples = v.u32(root + v.aps() + 12);
    } else if (ver == 1) {
        a.length = v.f32(root); a.offset = v.f32(root + 4);
        a.numSamples = v.u32(root + 12); a.flags = v.u32(root + 24);
        a.format = v.u8(root + 28); a.channels = v.u8(root + 32);
    } else {
        const size_t p = root + 8 + (size_t)v.ps;
        a.length = v.f32(root); a.offset = v.f32(root + 4);
        a.numSamples = v.u32(p + 12); a.flags = v.u32(p + 24);
        a.format = v.u8(p + 28); a.channels = v.u8(p + 32);
    }
    uint32_t cnt = 0; size_t first = 0;
    if (!v.array(audioField, 1, cnt, first)) { if (why) *why = "audioData outside the ASND chunk"; return false; }
    a.dataOff = first; a.dataLen = cnt;
    if (otherField) {
        if (!v.array(otherField, 1, cnt, first)) { if (why) *why = "otherData outside the ASND chunk"; return false; }
        a.otherOff = first; a.otherLen = cnt;
    }
    a.check = classifyAudio(a.dataLen ? b + a.dataOff : nullptr, a.dataLen);
    a.codec = a.check.codec;
    a.audioOff = a.dataOff + a.check.pad;
    a.audioLen = a.dataLen - a.check.pad;
    out = a;
    return true;
}

// One bank slot (AsndFileData). Offsets are within the bank's bytes.
struct BankEntry {
    // Values are stable (Unsupported was added last).
    enum State { Empty, Audio, Encrypted, Unreadable, Unsupported };
    uint32_t slot = 0;         // index in the bank's asndFile array
    uint32_t voiceId = 0;
    uint32_t flags = 0;
    float    length = 0;       // seconds (as stored in the bank; equals the ASND's)
    float    offset = 0;       // seconds
    size_t   dataOff = 0, dataLen = 0;     // the slot's audioData span = the nested ASND
    State    state = Empty;
    Codec    codec = CODEC_UNKNOWN;        // Audio only (playable when playableCodec, else export-only)
    size_t   audioOff = 0, audioLen = 0;   // Audio: the audio file; Encrypted / Unsupported: the
                                           // nested audioData span (see AsndInfo)
    std::string note;                      // Unreadable / Unsupported: why; Audio: how it was found when
                                           // not from a nested ASND
};

inline const char* bankEntryStateName(BankEntry::State s) {
    switch (s) {
        case BankEntry::Empty:       return "empty";
        case BankEntry::Audio:       return "audio";
        case BankEntry::Encrypted:   return "encrypted";
        case BankEntry::Unsupported: return "unsupported";
        default:                     return "unreadable";
    }
}

// "likely encrypted": what the browser and voice-export call an Encrypted slot (classifyAudio:
// long, high-entropy bytes with no audio structure; not proof of encryption).
inline constexpr const char* kLikelyEncrypted = "likely encrypted";

// Why a classified span (a standalone ASND's audioData) is not playable, in bankEntryStatus's words.
inline std::string audioCheckStatus(const AudioCheck& c) {
    switch (c.kind) {
        case AudioCheck::Audio:     return exportOnlyStatus(c.codec);
        case AudioCheck::Encrypted: return kLikelyEncrypted;
        default:                    return "unsupported: " + c.note;
    }
}

// Why a filled slot is not playable, in the words the browser and voice-export both use:
// "" when it plays, else "export only: <codec> (...)" (a whole file the player does not
// decode; voice-export still writes it), "likely encrypted", "unsupported: <why>" or
// "unreadable: <why>".
inline std::string bankEntryStatus(const BankEntry& e) {
    switch (e.state) {
        case BankEntry::Audio:       return exportOnlyStatus(e.codec);
        case BankEntry::Encrypted:   return kLikelyEncrypted;
        case BankEntry::Unsupported: return "unsupported: " + e.note;
        case BankEntry::Empty:       return "empty";
        default:                     return "unreadable: " + e.note;
    }
}

struct BankWalk {
    bool        ok = false;    // the bank's slot table was read; false -> `error` says why
    uint32_t    version = 0;   // BKCK chunk version (BankFileDataV<n>)
    int         pointerSize = 4;
    std::vector<BankEntry> entries;
    std::string error;
};

// Most slots a bank may declare. Every bank in the census holds 10 (one per voice of a
// ten-voice group); a table far beyond this is damage, not a bank.
inline constexpr uint32_t kMaxBankSlots = 65536;

// Walk an ABNK bank by struct (BankFileDataV0/V1/V2 -> AsndFileDataV0/V1/V2).
//
// The walk fails (ok false) only when the slot table itself cannot be read. After that
// every failure is local to its slot, which is kept and says why:
//  - a slot whose audioData pointer leaves the BKCK chunk is Unreadable;
//  - a slot whose audioData overlaps an earlier slot's is Unreadable. Slots therefore own
//    disjoint byte ranges, so all the audio a bank yields together is at most its size,
//    and no bank can make a caller copy the same bytes once per slot;
//  - a nested PF ASND is read by struct and its audioData classified (classifyAudio):
//    Audio, Encrypted or Unsupported; a nested packfile that does not read is Unreadable;
//  - bytes that are not a packfile at all are classified the same way from their first
//    byte: a whole audio file there is Audio (note "raw audio, not an ASND"), anything
//    else Unreadable. Nothing inside a slot is scanned for a signature.
// Every caller (castlemist::audio::extract, the browser's bank list, voice-export) reads
// the slots from here, so they agree on what each voice holds.
inline BankWalk walkBank(const uint8_t* b, size_t n) {
    using namespace detail;
    BankWalk w;
    PfView v; uint32_t ver = 0;
    if (!openChunk(b, n, "ABNK", "BKCK", v, ver, w.error)) return w;
    w.version = ver; w.pointerSize = v.ps;
    if (ver > 2) { w.error = "unknown BKCK chunk version " + std::to_string(ver); return w; }
    // Bank head: V0/V1 two reserved dwords, V2 four, then asndFile[] (V2: and reservedData*).
    // Entry: V0/V1 {voiceId, flags, 2 reserved, length, offset, audioData[]};
    //        V2 {voiceId, flags, 4 reserved, length, offset, 4 bytes, audioData[]}.
    const size_t root   = v.lo;
    const size_t head   = ver >= 2 ? 16 : 8;
    const size_t fixed  = ver >= 2 ? 36 : 24;
    const size_t stride = fixed + v.aps();
    const size_t lenAt  = ver >= 2 ? 24 : 16;
    if (!rootFits(v, head + v.aps() + (ver >= 2 ? (size_t)v.ps : 0))) {
        w.error = "BKCK chunk too short for BankFileDataV" + std::to_string(ver);
        return w;
    }
    uint32_t count = 0; size_t first = 0;
    if (!v.array(root + head, stride, count, first)) { w.error = "asndFile array outside the BKCK chunk"; return w; }
    if (count > kMaxBankSlots) {
        w.error = "asndFile declares " + std::to_string(count) + " slots (at most " + std::to_string(kMaxBankSlots) + ")";
        return w;
    }
    w.entries.reserve(count);
    std::map<size_t, std::pair<size_t, uint32_t>> owned;   // start -> {end, slot} of each accepted slot
    for (uint32_t i = 0; i < count; ++i) {
        const size_t e = first + (size_t)i * stride;   // in the chunk: v.array checked count * stride
        BankEntry be;
        be.slot = i;
        be.voiceId = v.u32(e);
        be.flags = v.u32(e + 4);
        be.length = v.f32(e + lenAt);
        be.offset = v.f32(e + lenAt + 4);
        uint32_t len = 0; size_t data = 0;
        if (!v.array(e + fixed, 1, len, data)) {
            be.state = BankEntry::Unreadable;
            be.note = "audioData outside the BKCK chunk";
            w.entries.push_back(std::move(be));
            continue;
        }
        be.dataOff = data; be.dataLen = len;
        if (len == 0) { be.state = BankEntry::Empty; w.entries.push_back(std::move(be)); continue; }
        // Disjoint from every slot accepted so far: compare with the neighbours by start.
        const size_t end = data + len;   // <= the chunk end: v.array checked it
        auto it = owned.lower_bound(data);
        const uint32_t* clash = (it != owned.end() && it->first < end) ? &it->second.second
                              : (it != owned.begin() && std::prev(it)->second.first > data) ? &std::prev(it)->second.second
                              : nullptr;
        if (clash) {
            be.state = BankEntry::Unreadable;
            be.note = "audioData overlaps slot " + std::to_string(*clash) + "'s";
            w.entries.push_back(std::move(be));
            continue;
        }
        owned.emplace_hint(it, data, std::make_pair(end, i));
        AsndInfo a; std::string why;
        if (parseAsnd(b + data, len, a, &why)) {
            be.audioOff = data + a.audioOff; be.audioLen = a.audioLen;
            be.codec = a.codec;
            be.state = a.check.kind == AudioCheck::Audio ? BankEntry::Audio
                     : a.check.kind == AudioCheck::Encrypted ? BankEntry::Encrypted : BankEntry::Unsupported;
            be.note = a.check.note;
        } else if (len < 2 || b[data] != 'P' || b[data + 1] != 'F') {
            const AudioCheck c = classifyAudio(b + data, len);
            if (c.kind == AudioCheck::Audio) {
                be.state = BankEntry::Audio; be.codec = c.codec;
                be.audioOff = data + c.pad; be.audioLen = len - c.pad;
                be.note = "raw audio, not an ASND";
            } else {
                be.state = BankEntry::Unreadable;
                be.note = "not a packfile";
            }
        } else {
            be.state = BankEntry::Unreadable;
            be.note = why;
        }
        w.entries.push_back(std::move(be));
    }
    w.ok = true;
    return w;
}

// One voice of a bank, as voice-export asks for it.
struct VoiceLookup {
    enum Result { Found, NotInBank, BankUnreadable };
    Result      result = NotInBank;
    BankEntry   entry;          // Found: the first filled slot with that voiceId (any state but Empty)
    std::string error;          // BankUnreadable: why the slot table could not be read
};

inline VoiceLookup findVoice(const uint8_t* b, size_t n, uint32_t voiceId) {
    VoiceLookup r;
    const BankWalk w = walkBank(b, n);
    if (!w.ok) { r.result = VoiceLookup::BankUnreadable; r.error = w.error; return r; }
    if (voiceId == 0) return r;
    for (const BankEntry& e : w.entries)
        if (e.voiceId == voiceId && e.state != BankEntry::Empty) { r.result = VoiceLookup::Found; r.entry = e; return r; }
    return r;
}

// ---- the voice bank index (ABIX, chunk BIDX -> BankIndexDataV0) -----------------------
// {languages[] of BankLanguageDataV0 {bankFileName[] of one filename pointer each, to a
// {u16 lo, u16 hi} fileref}}: per language, entry voiceId / 10 names the bank of those ten
// voices. Every level -- the language array, a bank list, a fileref -- must lie inside the
// BIDX chunk, never just inside the entry (review R46b). voice-export and the browser's
// summary both read it through these (review R46c), so they agree on what is outside.
struct BankIndex {
    detail::PfView v;           // the BIDX chunk
    uint32_t languages = 0;     // language slots
    size_t   langs = 0;         // where the language array starts
};

// Open the bank index: false (with why) when it is not one or its language array leaves the chunk.
inline bool openBankIndex(const uint8_t* b, size_t n, BankIndex& out, std::string& why) {
    out = BankIndex{};
    uint32_t version = 0;
    if (!detail::openChunk(b, n, "ABIX", "BIDX", out.v, version, why)) return false;
    if (!out.v.array(out.v.lo, out.v.aps(), out.languages, out.langs)) {
        why = "the bank index's language array is outside its BIDX chunk";
        return false;
    }
    return true;
}

// The bank list of @p language: its entry count and where it starts; false (with why) when the
// language does not exist or its list leaves the chunk.
inline bool bankIndexList(const BankIndex& ix, uint32_t language, uint32_t& banks, size_t& names, std::string& why) {
    if (language >= ix.languages) { why = "no such language in the bank index"; return false; }
    if (!ix.v.array(ix.langs + size_t(language) * ix.v.aps(), size_t(ix.v.ps), banks, names)) {
        why = "the bank index's bank list is outside its BIDX chunk";
        return false;
    }
    return true;
}

// Entry @p i of the bank list at @p names (i below its count): the bank's fileId, 0 when the
// entry names none. False when its pointer leads outside the chunk.
inline bool bankIndexFileId(const BankIndex& ix, size_t names, uint32_t i, uint32_t& fileId) {
    fileId = 0;
    const size_t field = names + size_t(i) * size_t(ix.v.ps);
    const int64_t rel = ix.v.sptr(field);
    if (rel == 0) return true;
    size_t at = 0;
    if (!ix.v.target(field, rel, at) || ix.v.hi - at < 4) return false;
    fileId = castlemist::core::decode_fileref(ix.v.u16(at), ix.v.u16(at + 2));
    return true;
}

// Extract the audio clip(s) from a decompressed entry, each a whole, valid audio file
// (playable when playableCodec(clip.codec); a WAV or FLAC clip is export-only):
//  - a PF ASND -> its audioData, read by struct (nothing unless classifyAudio finds a whole file);
//  - a PF ABNK -> one clip per slot walkBank marks Audio, named "voice <id>" and carrying
//    its voiceId; the other slots yield nothing (walkBank lists them, with why);
//  - a buffer that is already a whole audio file (a sliced clip) -> itself;
//  - anything else (a raw `asnd`, or a packfile the struct walk cannot read) -> the
//    signature scan's candidates that are whole files, recoverClips. For a packfile that
//    fallback is logged to stderr.
// Returns an empty list if no audio is present (e.g. an AMSP metadata pool). A
// bank's clips never total more bytes than the bank (walkBank: slots are disjoint).
inline std::vector<Clip> extract(const uint8_t* b, size_t n) {
    std::vector<Clip> clips;
    if (!b || n < 4) return clips;
    const bool pf = n >= 12 && b[0] == 'P' && b[1] == 'F';
    if (pf && std::memcmp(b + 8, "ABNK", 4) == 0) {
        BankWalk w = walkBank(b, n);
        if (w.ok) {
            size_t skipped = 0;
            for (const BankEntry& e : w.entries) {
                if (e.state == BankEntry::Unreadable || e.state == BankEntry::Unsupported) {
                    if (++skipped <= 8)    // a damaged bank can have tens of thousands of slots
                        std::fprintf(stderr, "[audio] ABNK slot %u (voiceId %u): %s; skipped\n", e.slot, e.voiceId,
                                     bankEntryStatus(e).c_str());
                }
                if (e.state != BankEntry::Audio) continue;
                Clip c;
                c.name = "voice " + std::to_string(e.voiceId);
                c.codec = e.codec;
                c.offset = e.audioOff;
                c.voiceId = e.voiceId;
                c.data.assign(b + e.audioOff, b + e.audioOff + e.audioLen);
                clips.push_back(std::move(c));
            }
            if (skipped > 8) std::fprintf(stderr, "[audio] ABNK: %zu more slots skipped\n", skipped - 8);
            return clips;
        }
        std::fprintf(stderr, "[audio] ABNK struct walk failed (%s); falling back to the signature scan\n", w.error.c_str());
        return recoverClips(b, n);
    }
    // Some entries tag the packfile itself. Keep the offset relative to the
    // original entry and exclude any non-audio bytes following the ASND span.
    const size_t tag = detail::id3Size(b, n);
    if (n - tag >= 12 && !std::memcmp(b + tag, "PF", 2) && !std::memcmp(b + tag + 8, "ASND", 4)) {
        AsndInfo a; std::string why;
        if (parseAsnd(b + tag, n - tag, a, &why)) {
            if (a.whole()) {
                Clip c;
                c.name = "sound";
                c.codec = a.codec;
                c.offset = tag + a.audioOff;
                c.data.assign(b + c.offset, b + c.offset + a.audioLen);
                clips.push_back(std::move(c));
            }
            return clips;   // empty: encrypted, unsupported or no audioData
        }
        std::fprintf(stderr, "[audio] ASND struct read failed (%s); falling back to the signature scan\n", why.c_str());
        return recoverClips(b, n);
    }
    if (!pf) {
        const AudioCheck c = classifyAudio(b, n);
        if (c.kind == AudioCheck::Audio) {
            Clip clip; clip.name = "sound"; clip.codec = c.codec; clip.offset = c.pad;
            clip.data.assign(b + c.pad, b + n);
            clips.push_back(std::move(clip));
            return clips;
        }
    }
    return recoverClips(b, n);
}

} // namespace castlemist::audio
#endif // GW2_AUDIO_HPP
