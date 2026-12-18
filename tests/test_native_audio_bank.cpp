/// @file
/// @brief ABNK voice banks and ASND sounds read by struct (castlemist/native/gw2_audio.hpp).
///
/// The banks here are built by hand from the struct template's layouts
/// (BankFileDataV0..V2 -> AsndFileDataV0..V2, each slot's audioData a nested PF
/// ASND -> WaveformDataV0..V2), in both pointer widths. They check that a clip is
/// exactly its `audioData` span (never the `otherData` after it, never a frame-scan
/// guess), that each clip keeps its slot's voiceId, that Ogg comes out as well as
/// MP3, that encrypted audio is listed as encrypted instead of split, and that only
/// a bank the walk cannot read falls back to the old MP3 frame scan.
///
/// The cases after "review R46" are hostile inputs: slots that alias one another (which
/// used to multiply a bank's bytes once per slot), structs and spans that leave their
/// chunk, relative pointers at the limits of their width, a damaged slot among good ones,
/// and spans that look like audio without being a whole stream.

#include "test_framework.h"

#include "castlemist/native/gw2_audio.hpp"

#include <cstdint>
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace au = castlemist::audio;

namespace {

/// @brief A packfile under construction: one chunk, its root struct, then the data the root points at.
///
/// Pointers are self-relative (stored value + the field's own offset = the target),
/// patched once the target is placed.
struct PfBuilder {
    std::vector<uint8_t> b;
    int ps = 8;
    size_t chunk = 0;

    PfBuilder(const char* container, const char* chunkName, uint16_t version, int pointerSize) : ps(pointerSize) {
        b = {'P', 'F'};
        u16(ps == 8 ? 5 : 1); u16(0); u16(12);              // pfVersion, reserved, headerSize
        b.insert(b.end(), container, container + 4);
        chunk = b.size();
        b.insert(b.end(), chunkName, chunkName + 4);
        u32(0);                                              // chunk size, set by finish()
        u16(version); u16(16); u32(0);                       // version, headerSize, descriptorOffset
    }
    size_t root() const { return chunk + 16; }
    void u8(uint8_t v) { b.push_back(v); }
    void u16(uint16_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); }
    void u32(uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k))); }
    void f32(float f) { uint32_t v; std::memcpy(&v, &f, 4); u32(v); }
    void zeros(size_t n) { b.insert(b.end(), n, 0); }
    /// An array_ptr field: count now, pointer patched by point(). Returns the field's offset.
    size_t array_ptr(uint32_t count) { size_t at = b.size(); u32(count); zeros(size_t(ps)); return at; }
    void ptr_null() { zeros(size_t(ps)); }
    /// Point the array_ptr at @p field at @p target.
    void point(size_t field, size_t target) {
        const int64_t rel = int64_t(target) - int64_t(field + 4);
        for (int k = 0; k < ps; ++k) b[field + 4 + size_t(k)] = uint8_t(uint64_t(rel) >> (8 * k));
    }
    /// Append @p data and point the array_ptr at @p field at it.
    void place(size_t field, const std::vector<uint8_t>& data) {
        point(field, b.size());
        b.insert(b.end(), data.begin(), data.end());
    }
    std::vector<uint8_t> finish() {
        const uint32_t size = uint32_t(b.size() - chunk - 8);
        for (int k = 0; k < 4; ++k) b[chunk + 4 + size_t(k)] = uint8_t(size >> (8 * k));
        return b;
    }
};

/// @brief @p frames MPEG-1 Layer III frames (128 kbps, 44.1 kHz, 417 bytes each): a valid frame chain.
std::vector<uint8_t> mp3(size_t frames) {
    std::vector<uint8_t> out;
    for (size_t i = 0; i < frames; ++i) {
        const uint8_t hdr[4] = {0xFF, 0xFB, 0x90, 0x00};
        out.insert(out.end(), hdr, hdr + 4);
        out.insert(out.end(), 417 - 4, uint8_t(i + 1));
    }
    return out;
}

/// @brief One Ogg page of stream 0x1234 holding @p packets (each under 255 bytes), checksummed.
std::vector<uint8_t> ogg_page(uint8_t flags, uint32_t seq, uint64_t granule, const std::vector<std::vector<uint8_t>>& packets) {
    std::vector<uint8_t> p = {'O', 'g', 'g', 'S', 0, flags};
    for (int k = 0; k < 8; ++k) p.push_back(uint8_t(granule >> (8 * k)));
    for (uint32_t v : {0x1234u, seq, 0u}) for (int k = 0; k < 4; ++k) p.push_back(uint8_t(v >> (8 * k)));
    p.push_back(uint8_t(packets.size()));
    for (const auto& pk : packets) p.push_back(uint8_t(pk.size()));
    for (const auto& pk : packets) p.insert(p.end(), pk.begin(), pk.end());
    const uint32_t crc = au::detail::oggCrc(p.data(), p.size(), 22);
    for (int k = 0; k < 4; ++k) p[22 + size_t(k)] = uint8_t(crc >> (8 * k));
    return p;
}

/// @brief A Vorbis comment header: vendor "test", then @p comments, then the framing bit.
std::vector<uint8_t> vorbis_comment(const std::vector<std::string>& comments = {}) {
    std::vector<uint8_t> c = {3, 'v', 'o', 'r', 'b', 'i', 's', 4, 0, 0, 0, 't', 'e', 's', 't'};
    for (int k = 0; k < 4; ++k) c.push_back(uint8_t(comments.size() >> (8 * k)));
    for (const std::string& s : comments) {
        for (int k = 0; k < 4; ++k) c.push_back(uint8_t(s.size() >> (8 * k)));
        c.insert(c.end(), s.begin(), s.end());
    }
    c.push_back(1);
    return c;
}

/// @brief A Vorbis setup header: one codebook (its sync "BCV" after the count byte), then filler.
std::vector<uint8_t> vorbis_setup() {
    std::vector<uint8_t> s = {5, 'v', 'o', 'r', 'b', 'i', 's', 0, 'B', 'C', 'V'};
    s.resize(40, 0x42);
    return s;
}

/// @brief A small but structurally whole Ogg Vorbis stream: the identification header alone on
/// a beginning-of-stream page, the comment and setup headers, then audio packets ending on an
/// end-of-stream page. (The setup header's codebooks are filler: it validates, it does not decode.)
std::vector<uint8_t> ogg(const std::vector<uint8_t>& comment = vorbis_comment(), const std::vector<uint8_t>& setup = vorbis_setup()) {
    std::vector<uint8_t> id = {1, 'v', 'o', 'r', 'b', 'i', 's', 0, 0, 0, 0, 1, 0x44, 0xAC, 0, 0};
    id.resize(28, 0);
    id.push_back(0xB8);   // block sizes 256 and 2048
    id.push_back(1);      // framing bit
    std::vector<uint8_t> out = ogg_page(2, 0, 0, {id});
    const std::vector<uint8_t> headers = ogg_page(0, 1, 0, {comment, setup});
    const std::vector<uint8_t> audio = ogg_page(4, 2, 4096, {std::vector<uint8_t>(60, 0x20), std::vector<uint8_t>(60, 0x24)});
    out.insert(out.end(), headers.begin(), headers.end());
    out.insert(out.end(), audio.begin(), audio.end());
    return out;
}

/// @brief High-entropy bytes standing in for an encrypted stream (never starting with a frame sync).
std::vector<uint8_t> cipher(size_t n, uint32_t seed) {
    std::mt19937 rng(seed);
    std::vector<uint8_t> out(n);
    for (uint8_t& v : out) v = uint8_t(rng());
    out[0] = 0x8F;
    return out;
}

/// @brief A PF ASND (WaveformData V0/V1/V2) holding @p audio, with @p other as otherData (V1/V2).
std::vector<uint8_t> asnd(const std::vector<uint8_t>& audio, uint16_t version = 2, int ps = 8,
                          const std::vector<uint8_t>& other = {}, float length = 1.5f, float offset = 0.0f) {
    PfBuilder p("ASND", "ASND", version, ps);
    size_t audioField = 0, otherField = 0;
    if (version == 0) {
        audioField = p.array_ptr(uint32_t(audio.size()));
        p.u32(0); p.f32(length);                                   // flags, length
        p.u8(0); p.u8(0); p.u8(0); p.u8(1);                        // noteBase/High/Low, numChannels
        p.u32(72000); p.u8(0);                                     // numSamples, type
    } else if (version == 1) {
        p.f32(length); p.f32(offset);
        p.u32(0xC0FFEE); p.u32(72000); p.u32(0); p.u32(0); p.u32(0);   // crc, numSamples, loops, flags
        p.u8(1); p.u8(0); p.u8(0); p.u8(0); p.u8(1); p.zeros(3);       // format, notes, numChannels, reserved
        audioField = p.array_ptr(uint32_t(audio.size()));
        otherField = p.array_ptr(uint32_t(other.size()));
    } else {
        p.f32(length); p.f32(offset); p.ptr_null();                    // reservedData
        p.u32(0); p.u32(0); p.u32(0xC0FFEE); p.u32(72000); p.u32(0); p.u32(0); p.u32(0);
        p.u8(1); p.zeros(3); p.u8(1); p.zeros(3);                      // format, reserved, numChannels, reserved
        audioField = p.array_ptr(uint32_t(audio.size()));
        otherField = p.array_ptr(uint32_t(other.size()));
    }
    p.place(audioField, audio);
    if (otherField && !other.empty()) p.place(otherField, other);
    return p.finish();
}

struct Slot {
    uint32_t voiceId = 0;
    std::vector<uint8_t> data;   // the nested ASND (empty = an empty slot)
    float length = 0;
};

/// @brief An ABNK bank (BankFileData V0/V1/V2) of @p slots, in pointer width @p ps.
std::vector<uint8_t> bank(const std::vector<Slot>& slots, uint16_t version = 2, int ps = 8) {
    PfBuilder p("ABNK", "BKCK", version, ps);
    p.zeros(version >= 2 ? 16 : 8);                                 // reserved dwords
    const size_t arr = p.array_ptr(uint32_t(slots.size()));
    if (version >= 2) p.ptr_null();                                 // reservedData
    p.point(arr, p.b.size());
    std::vector<size_t> fields;
    for (const Slot& s : slots) {
        p.u32(s.voiceId); p.u32(0);                                 // voiceId, flags
        p.zeros(version >= 2 ? 16 : 8);                             // reserved
        p.f32(s.length); p.f32(0);                                  // length, offset
        if (version >= 2) p.zeros(4);
        fields.push_back(p.array_ptr(uint32_t(s.data.size())));
    }
    for (size_t i = 0; i < slots.size(); ++i)
        if (slots[i].data.empty()) p.point(fields[i], fields[i]);   // as the game does: a stray, in-range pointer
        else p.place(fields[i], slots[i].data);
    return p.finish();
}

std::vector<uint8_t> slice(const std::vector<uint8_t>& b, size_t off, size_t len) {
    return std::vector<uint8_t>(b.begin() + std::ptrdiff_t(off), b.begin() + std::ptrdiff_t(off + len));
}

} // namespace

CM_TEST(audio_bank, walks_a_v2_bank_slot_by_slot_in_64_bit) {
    const std::vector<uint8_t> a = mp3(5), o = ogg(), z = cipher(3000, 7), m = mp3(4);
    const std::vector<uint8_t> lipsync = asnd(mp3(3), 1, 4);        // otherData: a nested PF, mostly frame-shaped
    const std::vector<uint8_t> bk = bank({{22560, asnd(a), 1.0f}, {}, {22562, asnd(o), 2.0f},
                                          {22563, asnd(z), 3.0f}, {22564, asnd(m, 2, 8, lipsync), 4.0f}});
    const au::BankWalk w = au::walkBank(bk.data(), bk.size());
    CHECK(w.ok);
    if (!w.ok) return;
    CHECK_EQ(w.version, 2u);
    CHECK_EQ(w.pointerSize, 8);
    CHECK_EQ(w.entries.size(), size_t{5});
    if (w.entries.size() != 5) return;
    CHECK(w.entries[0].state == au::BankEntry::Audio);
    CHECK(w.entries[1].state == au::BankEntry::Empty);
    CHECK(w.entries[2].state == au::BankEntry::Audio);
    CHECK(w.entries[3].state == au::BankEntry::Encrypted);
    CHECK(w.entries[4].state == au::BankEntry::Audio);
    CHECK_EQ(w.entries[2].codec, au::CODEC_OGG);
    CHECK_EQ(w.entries[3].voiceId, 22563u);
    CHECK_NEAR(w.entries[3].length, 3.0, 1e-6);
    // Each span is exactly the nested ASND's audioData.
    CHECK(slice(bk, w.entries[0].audioOff, w.entries[0].audioLen) == a);
    CHECK(slice(bk, w.entries[2].audioOff, w.entries[2].audioLen) == o);
    CHECK(slice(bk, w.entries[3].audioOff, w.entries[3].audioLen) == z);
    CHECK(slice(bk, w.entries[4].audioOff, w.entries[4].audioLen) == m);
}

CM_TEST(audio_bank, extract_gives_one_exact_clip_per_playable_voice) {
    const std::vector<uint8_t> a = mp3(5), o = ogg(), m = mp3(4);
    const std::vector<uint8_t> bk = bank({{3400, asnd(a)}, {}, {3402, asnd(o)}, {3403, asnd(cipher(4000, 3))},
                                          {3404, asnd(m, 2, 8, asnd(mp3(6), 1, 4))}});
    const std::vector<au::Clip> clips = au::extract(bk.data(), bk.size());
    CHECK_EQ(clips.size(), size_t{3});
    if (clips.size() != 3) return;
    CHECK_EQ(clips[0].voiceId, 3400u);
    CHECK_EQ(clips[0].name, std::string("voice 3400"));
    CHECK(clips[0].data == a);
    CHECK_EQ(clips[1].codec, au::CODEC_OGG);
    CHECK_EQ(clips[1].voiceId, 3402u);
    CHECK(clips[1].data == o);
    // The trailing otherData (here a whole PF with MP3 frames in it) is not part of the clip.
    CHECK_EQ(clips[2].voiceId, 3404u);
    CHECK(clips[2].data == m);
    // The old scan, for contrast, does not know which slot is which.
    for (const au::Clip& k : au::extractByFrameScan(bk.data(), bk.size())) CHECK_EQ(k.voiceId, 0u);
}

CM_TEST(audio_bank, reads_v0_and_v1_banks_with_32_bit_pointers) {
    for (uint16_t ver : {uint16_t{0}, uint16_t{1}}) {
        const std::vector<uint8_t> a = mp3(3), b = mp3(7);
        const std::vector<uint8_t> bk = bank({{10, asnd(a, 1, 4)}, {11, asnd(b, 0, 4)}, {}}, ver, 4);
        const au::BankWalk w = au::walkBank(bk.data(), bk.size());
        CHECK(w.ok);
        CHECK_EQ(w.version, uint32_t(ver));
        CHECK_EQ(w.pointerSize, 4);
        const std::vector<au::Clip> clips = au::extract(bk.data(), bk.size());
        CHECK_EQ(clips.size(), size_t{2});
        if (clips.size() != 2) continue;
        CHECK(clips[0].data == a);
        CHECK(clips[1].data == b);
        CHECK_EQ(clips[1].voiceId, 11u);
    }
}

CM_TEST(audio_bank, an_all_encrypted_bank_is_walked_not_frame_scanned) {
    // Ciphertext that happens to contain a chain of frame headers must not become a "clip".
    // (Only the 4-byte headers are planted, 417 bytes apart; the bytes between stay random.)
    std::vector<uint8_t> z = cipher(5000, 11);
    const uint8_t hdr[4] = {0xFF, 0xFB, 0x90, 0x00};
    for (size_t k = 0; k < 4; ++k) std::copy(hdr, hdr + 4, z.begin() + std::ptrdiff_t(1000 + 417 * k));
    const std::vector<uint8_t> bk = bank({{50, asnd(z)}, {51, asnd(cipher(2000, 12))}});
    const au::BankWalk w = au::walkBank(bk.data(), bk.size());
    CHECK(w.ok);
    for (const au::BankEntry& e : w.entries) CHECK(e.state == au::BankEntry::Encrypted);
    CHECK(au::extract(bk.data(), bk.size()).empty());
    CHECK_FALSE(au::extractByFrameScan(bk.data(), bk.size()).empty());   // what the old split made of it
}

CM_TEST(audio_bank, a_lone_frame_sync_at_the_start_is_not_mp3) {
    std::vector<uint8_t> z = cipher(3000, 21);
    z[0] = 0xFF; z[1] = 0xFB; z[2] = 0x90; z[3] = 0x00;   // one valid header, then noise
    z[417] = 0x12;                                        // and no second frame where it would be
    CHECK_EQ(au::codecAt(z.data(), z.size()), au::CODEC_MP3);
    CHECK_EQ(au::audioCodecOf(z.data(), z.size()), au::CODEC_UNKNOWN);
    const std::vector<uint8_t> bk = bank({{7, asnd(z)}});
    const au::BankWalk w = au::walkBank(bk.data(), bk.size());
    CHECK(w.ok && w.entries.size() == 1 && w.entries[0].state == au::BankEntry::Encrypted);
    // A genuine one-frame clip still counts: its chain reaches the end of the buffer.
    const std::vector<uint8_t> one = mp3(1);
    CHECK_EQ(au::audioCodecOf(one.data(), one.size()), au::CODEC_MP3);
}

CM_TEST(audio_bank, a_slot_that_is_not_an_asnd_is_unreadable_and_the_rest_still_reads) {
    const std::vector<uint8_t> a = mp3(3);
    const std::vector<uint8_t> bk = bank({{1, std::vector<uint8_t>(64, 0x33)}, {2, asnd(a)}});
    const au::BankWalk w = au::walkBank(bk.data(), bk.size());
    CHECK(w.ok);
    if (w.entries.size() != 2) { CHECK_EQ(w.entries.size(), size_t{2}); return; }
    CHECK(w.entries[0].state == au::BankEntry::Unreadable);
    CHECK_EQ(w.entries[0].note, std::string("not a packfile"));
    const std::vector<au::Clip> clips = au::extract(bk.data(), bk.size());
    CHECK_EQ(clips.size(), size_t{1});
    if (!clips.empty()) CHECK(clips[0].data == a);
}

CM_TEST(audio_bank, falls_back_to_the_frame_scan_only_when_the_bank_cannot_be_walked) {
    const std::vector<uint8_t> a = mp3(5);
    // Unknown chunk version.
    std::vector<uint8_t> v3 = bank({{1, asnd(a)}}, 2, 8);
    v3[12 + 8] = 3;
    au::BankWalk w = au::walkBank(v3.data(), v3.size());
    CHECK_FALSE(w.ok);
    CHECK_EQ(w.error, std::string("unknown BKCK chunk version 3"));
    std::vector<au::Clip> clips = au::extract(v3.data(), v3.size());
    CHECK_EQ(clips.size(), size_t{1});                     // the old scan still finds the frames
    if (!clips.empty()) { CHECK(clips[0].data == a); CHECK_EQ(clips[0].voiceId, 0u); }

    // The asndFile pointer runs off the end.
    std::vector<uint8_t> bad = bank({{1, asnd(a)}}, 2, 8);
    const size_t arr = 12 + 16 + 16;                       // PF header, chunk header, 4 reserved dwords
    bad[arr + 4] = 0xF0; bad[arr + 5] = 0xFF; bad[arr + 6] = 0x0F;
    w = au::walkBank(bad.data(), bad.size());
    CHECK_FALSE(w.ok);
    CHECK_EQ(w.error, std::string("asndFile array outside the BKCK chunk"));

    // A count far beyond the bytes there are.
    std::vector<uint8_t> huge = bank({{1, asnd(a)}}, 2, 8);
    huge[arr] = 0xFF; huge[arr + 1] = 0xFF; huge[arr + 2] = 0xFF; huge[arr + 3] = 0x7F;
    CHECK_FALSE(au::walkBank(huge.data(), huge.size()).ok);

    // A slot's audioData pointer past the end: that slot is unreadable, the bank still reads.
    std::vector<uint8_t> slot = bank({{1, asnd(a)}}, 2, 8);
    const size_t field = arr + 12 + 8 + 36;                // aptr + reservedData, then the slot's fixed fields
    slot[field] = 0xFF; slot[field + 1] = 0xFF; slot[field + 2] = 0xFF;
    w = au::walkBank(slot.data(), slot.size());
    CHECK(w.ok);
    CHECK(w.entries.size() == 1 && w.entries[0].state == au::BankEntry::Unreadable);
    if (!w.entries.empty()) CHECK_EQ(w.entries[0].note, std::string("audioData outside the BKCK chunk"));

    // Not a bank at all, or truncated.
    CHECK_EQ(au::walkBank(a.data(), a.size()).error, std::string("not a packfile"));
    const std::vector<uint8_t> s = asnd(a);
    CHECK_EQ(au::walkBank(s.data(), s.size()).error, std::string("not a ABNK packfile"));
    const std::vector<uint8_t> full = bank({{1, asnd(a)}});
    const std::vector<uint8_t> cut(full.begin(), full.begin() + 40);
    CHECK_FALSE(au::walkBank(cut.data(), cut.size()).ok);
}

CM_TEST(audio_bank, an_asnd_is_read_by_struct) {
    const std::vector<uint8_t> a = mp3(6);
    for (uint16_t ver : {uint16_t{0}, uint16_t{1}, uint16_t{2}})
        for (int ps : {4, 8}) {
            const std::vector<uint8_t> f = asnd(a, ver, ps, ver ? mp3(2) : std::vector<uint8_t>{}, 2.25f, ver ? 0.5f : 0.0f);
            au::AsndInfo ai;
            std::string why;
            CHECK(au::parseAsnd(f.data(), f.size(), ai, &why));
            CHECK_EQ(ai.version, uint32_t(ver));
            CHECK_EQ(ai.codec, au::CODEC_MP3);
            CHECK(slice(f, ai.audioOff, ai.audioLen) == a);
            CHECK_NEAR(ai.length, 2.25, 1e-6);
            CHECK_EQ(ai.numSamples, 72000u);
            if (ver) { CHECK_NEAR(ai.offset, 0.5, 1e-6); CHECK_EQ(ai.format, 1u); CHECK_EQ(ai.otherLen, size_t{834}); }
            const std::vector<au::Clip> clips = au::extract(f.data(), f.size());
            CHECK_EQ(clips.size(), size_t{1});
            if (!clips.empty()) CHECK(clips[0].data == a);   // otherData's frames are not appended
        }
    // An ASND whose audio is ciphertext has no playable clip (and is not frame-scanned).
    const std::vector<uint8_t> enc = asnd(cipher(5000, 5));
    au::AsndInfo ai;
    CHECK(au::parseAsnd(enc.data(), enc.size(), ai));
    CHECK_EQ(ai.codec, au::CODEC_UNKNOWN);
    CHECK(au::extract(enc.data(), enc.size()).empty());
    // Unknown ASND version: reported, and extract falls back to the scan.
    std::vector<uint8_t> v9 = asnd(a);
    v9[12 + 8] = 9;
    std::string why;
    CHECK_FALSE(au::parseAsnd(v9.data(), v9.size(), ai, &why));
    CHECK_EQ(why, std::string("unknown ASND chunk version 9"));
    CHECK_EQ(au::extract(v9.data(), v9.size()).size(), size_t{1});
}

CM_TEST(audio_bank, an_already_sliced_clip_comes_back_whole) {
    // What the player hands back to extract(): the clip bytes themselves.
    const std::vector<uint8_t> whole = mp3(5);
    std::vector<au::Clip> clips = au::extract(whole.data(), whole.size());
    CHECK_EQ(clips.size(), size_t{1});
    if (!clips.empty()) CHECK(clips[0].data == whole);
    // Bytes past the last frame make it not a whole stream (R46b M5a); the frame scan, the
    // fallback for a non-packfile, keeps the frames and drops them.
    std::vector<uint8_t> a = whole;
    a.insert(a.end(), {0x00, 0x11, 0x22});
    CHECK_EQ(au::audioCodecOf(a.data(), a.size()), au::CODEC_UNKNOWN);
    clips = au::extract(a.data(), a.size());
    CHECK_EQ(clips.size(), size_t{1});
    if (!clips.empty()) CHECK(clips[0].data == whole);
    const std::vector<uint8_t> o = ogg();
    clips = au::extract(o.data(), o.size());
    CHECK_EQ(clips.size(), size_t{1});
    if (!clips.empty()) CHECK_EQ(clips[0].codec, au::CODEC_OGG);
    // A buffer that only opens like a frame (the media test's stub, a stray binary) is not taken whole.
    std::vector<uint8_t> stub{0xFF, 0xFB, 0x90, 0x00};
    stub.resize(64, 0);
    CHECK_EQ(au::audioCodecOf(stub.data(), stub.size()), au::CODEC_UNKNOWN);
    CHECK(au::extract(stub.data(), stub.size()).empty());
    // A raw `asnd` blob (not a packfile) still goes through the signature scan.
    std::vector<uint8_t> raw = {'a', 's', 'n', 'd'};
    raw.resize(36, 0);
    const std::vector<uint8_t> body = mp3(4);
    raw.insert(raw.end(), body.begin(), body.end());
    clips = au::extract(raw.data(), raw.size());
    CHECK_EQ(clips.size(), size_t{1});
    if (!clips.empty()) { CHECK_EQ(clips[0].offset, size_t{36}); CHECK(clips[0].data == body); }
}

// ---- review R46: hostile banks, chunk limits, pointer edges, classification ----------------

namespace {

void put_u32(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    for (int k = 0; k < 4; ++k) b[at + size_t(k)] = uint8_t(v >> (8 * k));
}
void put_i64(std::vector<uint8_t>& b, size_t at, int64_t v) {
    for (int k = 0; k < 8; ++k) b[at + size_t(k)] = uint8_t(uint64_t(v) >> (8 * k));
}

/// @brief A V2 64-bit bank of @p count slots whose audioData all point at the one copy of @p data.
std::vector<uint8_t> aliased_bank(size_t count, const std::vector<uint8_t>& data) {
    PfBuilder p("ABNK", "BKCK", 2, 8);
    p.zeros(16);
    const size_t arr = p.array_ptr(uint32_t(count));
    p.ptr_null();
    p.point(arr, p.b.size());
    std::vector<size_t> fields;
    for (size_t i = 0; i < count; ++i) {
        p.u32(uint32_t(1000 + i)); p.u32(0); p.zeros(16); p.f32(1); p.f32(0); p.zeros(4);
        fields.push_back(p.array_ptr(uint32_t(data.size())));
    }
    const size_t at = p.b.size();
    for (size_t f : fields) p.point(f, at);
    p.b.insert(p.b.end(), data.begin(), data.end());
    return p.finish();
}

/// @brief Offsets in a V2 ASND built by asnd(): its root and its audioData array_ptr.
constexpr size_t kAsndRoot = 12 + 16;
size_t asnd_audio_field(int ps) { return kAsndRoot + 8 + size_t(ps) + 36; }
size_t asnd_root_size(int ps) { return 8 + size_t(ps) + 36 + 2 * (4 + size_t(ps)); }

/// @brief Parse a V2 ASND (pointer width @p ps) whose audioData pointer field holds @p rel.
bool parse_with_rel(int ps, int64_t rel, uint32_t count, std::string& why) {
    std::vector<uint8_t> f = asnd(mp3(3), 2, ps);
    const size_t field = asnd_audio_field(ps);
    put_u32(f, field, count);
    if (ps == 8) put_i64(f, field + 4, rel);
    else put_u32(f, field + 4, uint32_t(int32_t(rel)));
    au::AsndInfo ai;
    why.clear();
    return au::parseAsnd(f.data(), f.size(), ai, &why);
}

au::BankEntry::State state_of(const std::vector<uint8_t>& audio) {
    const std::vector<uint8_t> bk = bank({{40, asnd(audio)}});
    const au::BankWalk w = au::walkBank(bk.data(), bk.size());
    return (w.ok && w.entries.size() == 1) ? w.entries[0].state : au::BankEntry::Empty;
}

} // namespace

// H1: a bank whose slots all name the same bytes. At 18d9f05 every slot was a separate copy of
// the 64 KiB clip: 20,000 slots made 1.33 GB of clips out of a 1 MB file. The walk is checked
// first, so a regression fails here instead of exhausting memory in extract().
CM_TEST(audio_bank, aliased_slots_cannot_multiply_a_bank) {
    const std::vector<uint8_t> clip = mp3(160);                    // 66,720 bytes
    const std::vector<uint8_t> bk = aliased_bank(20000, asnd(clip));
    const au::BankWalk w = au::walkBank(bk.data(), bk.size());
    CHECK(w.ok);
    CHECK_EQ(w.entries.size(), size_t{20000});
    unsigned long long handed_out = 0;
    size_t audio = 0, overlapping = 0;
    for (const au::BankEntry& e : w.entries) {
        if (e.state == au::BankEntry::Audio) { handed_out += e.audioLen; ++audio; }
        if (e.state == au::BankEntry::Unreadable && e.note == "audioData overlaps slot 0's") ++overlapping;
    }
    CHECK_EQ(audio, size_t{1});
    CHECK_EQ(overlapping, size_t{19999});
    CHECK(handed_out <= bk.size());
    if (handed_out > bk.size()) return;                            // do not let extract() try it
    const std::vector<au::Clip> clips = au::extract(bk.data(), bk.size());
    CHECK_EQ(clips.size(), size_t{1});
    if (!clips.empty()) CHECK(clips[0].data == clip);
}

CM_TEST(audio_bank, a_slot_inside_another_is_unreadable_and_touching_slots_are_fine) {
    // Then slot 1 is pointed into the middle of slot 0's ASND.
    const std::vector<uint8_t> a = asnd(mp3(4)), b = asnd(mp3(5));
    std::vector<uint8_t> bk = bank({{1, a}, {2, b}, {3, b}});
    au::BankWalk w = au::walkBank(bk.data(), bk.size());
    CHECK(w.ok && w.entries.size() == 3);
    if (w.entries.size() != 3) return;
    // As built, each slot's ASND starts where the previous one ends: touching is not overlapping.
    for (const au::BankEntry& e : w.entries) CHECK(e.state == au::BankEntry::Audio);
    CHECK_EQ(w.entries[1].dataOff, w.entries[0].dataOff + w.entries[0].dataLen);
    CHECK_EQ(w.entries[2].dataOff, w.entries[1].dataOff + w.entries[1].dataLen);
    const size_t start0 = w.entries[0].dataOff, field1 = [&] {
        // slot 1's audioData array_ptr: the table starts after 4 reserved dwords, the
        // asndFile array_ptr and reservedData; each slot is 36 fixed bytes plus its array_ptr.
        return size_t(12 + 16 + 16 + 12 + 8) + 48 + 36;
    }();
    put_u32(bk, field1, 100);
    put_i64(bk, field1 + 4, int64_t(start0 + 50) - int64_t(field1 + 4));
    w = au::walkBank(bk.data(), bk.size());
    CHECK(w.ok && w.entries.size() == 3);
    if (w.entries.size() != 3) return;
    CHECK(w.entries[0].state == au::BankEntry::Audio);
    CHECK(w.entries[1].state == au::BankEntry::Unreadable);
    CHECK_EQ(w.entries[1].note, std::string("audioData overlaps slot 0's"));
    CHECK(w.entries[2].state == au::BankEntry::Audio);
}

CM_TEST(audio_bank, a_slot_table_far_beyond_any_bank_is_refused) {
    std::vector<Slot> slots(70000);                                // all empty: 3.4 MB of table
    const std::vector<uint8_t> bk = bank(slots);
    const au::BankWalk w = au::walkBank(bk.data(), bk.size());
    CHECK_FALSE(w.ok);
    CHECK_EQ(w.error, std::string("asndFile declares 70000 slots (at most 65536)"));
    CHECK(w.entries.empty());
}

// M3: once the slot table reads, a damaged slot stays a damaged slot.
CM_TEST(audio_bank, a_bad_slot_pointer_only_loses_that_slot) {
    const std::vector<uint8_t> a = mp3(4), b = mp3(5);
    std::vector<uint8_t> bk = bank({{10, asnd(a)}, {11, asnd(b)}, {12, asnd(mp3(6))}});
    const size_t field2 = size_t(12 + 16 + 16 + 12 + 8) + 2 * 48 + 36;
    put_i64(bk, field2 + 4, int64_t(0x7FFFFFF0));
    const au::BankWalk w = au::walkBank(bk.data(), bk.size());
    CHECK(w.ok);
    CHECK_EQ(w.entries.size(), size_t{3});
    if (w.entries.size() != 3) return;
    CHECK(w.entries[0].state == au::BankEntry::Audio);
    CHECK(w.entries[1].state == au::BankEntry::Audio);
    CHECK(w.entries[2].state == au::BankEntry::Unreadable);
    CHECK_EQ(au::bankEntryStatus(w.entries[2]), std::string("unreadable: audioData outside the BKCK chunk"));
    // voice-export's lookup reads the same walk.
    au::VoiceLookup v = au::findVoice(bk.data(), bk.size(), 11);
    CHECK(v.result == au::VoiceLookup::Found);
    CHECK(slice(bk, v.entry.audioOff, v.entry.audioLen) == b);
    v = au::findVoice(bk.data(), bk.size(), 12);
    CHECK(v.result == au::VoiceLookup::Found && v.entry.state == au::BankEntry::Unreadable);
    CHECK(au::findVoice(bk.data(), bk.size(), 13).result == au::VoiceLookup::NotInBank);
    CHECK(au::findVoice(bk.data(), bk.size(), 0).result == au::VoiceLookup::NotInBank);
    // A bank whose table does not read is not "voice missing".
    std::vector<uint8_t> v3 = bk;
    v3[12 + 8] = 3;
    v = au::findVoice(v3.data(), v3.size(), 11);
    CHECK(v.result == au::VoiceLookup::BankUnreadable);
    CHECK_EQ(v.error, std::string("unknown BKCK chunk version 3"));
}

CM_TEST(audio_bank, raw_audio_in_a_slot_is_read_from_its_first_byte_only) {
    const std::vector<uint8_t> raw = mp3(5);
    std::vector<uint8_t> junk(200, 0x41);                          // "AAAA..." and then frames: not scanned for
    const std::vector<uint8_t> tail = mp3(4);
    junk.insert(junk.end(), tail.begin(), tail.end());
    const std::vector<uint8_t> bk = bank({{20, raw}, {21, junk}});
    const au::BankWalk w = au::walkBank(bk.data(), bk.size());
    CHECK(w.ok && w.entries.size() == 2);
    if (w.entries.size() != 2) return;
    CHECK(w.entries[0].state == au::BankEntry::Audio);
    CHECK_EQ(w.entries[0].note, std::string("raw audio, not an ASND"));
    CHECK(slice(bk, w.entries[0].audioOff, w.entries[0].audioLen) == raw);
    CHECK(w.entries[1].state == au::BankEntry::Unreadable);
    CHECK_EQ(w.entries[1].note, std::string("not a packfile"));
}

// M1: every struct and span must fit in its own chunk.
CM_TEST(audio_bank, an_asnd_must_fit_in_its_chunk) {
    const std::vector<uint8_t> good = asnd(mp3(5));
    au::AsndInfo ai;
    std::string why;
    CHECK(au::parseAsnd(good.data(), good.size(), ai, &why));
    const uint32_t rootSize = uint32_t(asnd_root_size(8));
    // The chunk ends with its root: the audio after it belongs to whatever follows.
    std::vector<uint8_t> f = good;
    put_u32(f, 12 + 4, 8 + rootSize);
    CHECK_FALSE(au::parseAsnd(f.data(), f.size(), ai, &why));
    CHECK_EQ(why, std::string("audioData outside the ASND chunk"));
    // A chunk too small for its root struct (the root would be read from the next chunk).
    put_u32(f, 12 + 4, 8 + rootSize - 1);
    CHECK_FALSE(au::parseAsnd(f.data(), f.size(), ai, &why));
    CHECK_EQ(why, std::string("ASND chunk too short for WaveformDataV2"));
    put_u32(f, 12 + 4, 8);
    CHECK_FALSE(au::parseAsnd(f.data(), f.size(), ai, &why));
    CHECK_EQ(why, std::string("ASND chunk too short for WaveformDataV2"));
    put_u32(f, 12 + 4, 4);
    CHECK_FALSE(au::parseAsnd(f.data(), f.size(), ai, &why));
    CHECK_EQ(why, std::string("ASND chunk is too short for its header"));
    // A chunk that claims more bytes than the file has.
    put_u32(f, 12 + 4, uint32_t(f.size()));
    CHECK_FALSE(au::parseAsnd(f.data(), f.size(), ai, &why));
    CHECK_EQ(why, std::string("ASND chunk runs past the end of the file"));
    put_u32(f, 12 + 4, 0xFFFFFFFFu);
    CHECK_FALSE(au::parseAsnd(f.data(), f.size(), ai, &why));
    // V0 with its trailing metadata cut off by the chunk.
    std::vector<uint8_t> v0 = asnd(mp3(3), 0, 4);
    put_u32(v0, 12 + 4, uint32_t(8 + (4 + 4) + 17 - 1));
    CHECK_FALSE(au::parseAsnd(v0.data(), v0.size(), ai, &why));
    CHECK_EQ(why, std::string("ASND chunk too short for WaveformDataV0"));
    // A packfile header size that points into the header.
    std::vector<uint8_t> h = good;
    h[6] = 4;
    CHECK_FALSE(au::parseAsnd(h.data(), h.size(), ai, &why));
}

CM_TEST(audio_bank, a_bank_slot_must_lie_in_the_bkck_chunk) {
    const std::vector<uint8_t> a = asnd(mp3(4));
    std::vector<uint8_t> bk = bank({{1, a}, {2, asnd(mp3(5))}});
    // Shrink the chunk so slot 1's ASND (the last bytes) falls outside it.
    put_u32(bk, 12 + 4, uint32_t(bk.size() - 12 - 8 - 10));
    au::BankWalk w = au::walkBank(bk.data(), bk.size());
    CHECK(w.ok && w.entries.size() == 2);
    if (w.entries.size() == 2) {
        CHECK(w.entries[0].state == au::BankEntry::Audio);
        CHECK(w.entries[1].state == au::BankEntry::Unreadable);
    }
    // A BKCK chunk too short for BankFileDataV2.
    std::vector<uint8_t> tiny = bk;
    put_u32(tiny, 12 + 4, 8 + 16);
    w = au::walkBank(tiny.data(), tiny.size());
    CHECK_FALSE(w.ok);
    CHECK_EQ(w.error, std::string("BKCK chunk too short for BankFileDataV2"));
}

// M2: relative pointers are checked against the room on their side before they are applied.
CM_TEST(audio_bank, relative_pointers_at_their_limits) {
    std::string why;
    const size_t field = asnd_audio_field(8) + 4;                  // the pointer half of audioData
    for (int64_t rel : {INT64_MAX, INT64_MAX - 8, INT64_MIN, INT64_MIN + 1, int64_t(-1) - int64_t(field)}) {
        CHECK_FALSE(parse_with_rel(8, rel, 16, why));
        CHECK_EQ(why, std::string("audioData outside the ASND chunk"));
    }
    // Back to the root's first byte: inside the chunk, so it reads (as bytes, not audio).
    CHECK(parse_with_rel(8, -int64_t(field - kAsndRoot), 4, why));
    // One byte before the root: outside.
    CHECK_FALSE(parse_with_rel(8, -int64_t(field - kAsndRoot) - 1, 4, why));
    // Exactly the bytes to the chunk end fit; one more does not.
    const std::vector<uint8_t> f = asnd(mp3(3), 2, 8);
    const size_t audioAt = kAsndRoot + asnd_root_size(8);
    const uint32_t room = uint32_t(f.size() - audioAt);
    CHECK(parse_with_rel(8, int64_t(audioAt - field), room, why));
    CHECK_FALSE(parse_with_rel(8, int64_t(audioAt - field), room + 1, why));
    // A pointer to the chunk end with nothing behind it: fine when the array is empty.
    CHECK(parse_with_rel(8, int64_t(f.size() - field), 0, why));
    CHECK_FALSE(parse_with_rel(8, int64_t(f.size() - field), 1, why));
    CHECK_FALSE(parse_with_rel(8, 0, 4, why));                      // null with a count
    // 32-bit pointers at their limits.
    for (int64_t rel : {int64_t(INT32_MAX), int64_t(INT32_MIN)}) CHECK_FALSE(parse_with_rel(4, rel, 4, why));
}

// M5: a span is audio only when it is a whole supported stream; long, high-entropy bytes are
// "likely encrypted"; anything else is "unsupported".
CM_TEST(audio_bank, audio_data_is_classified_not_guessed) {
    // Empty audioData, all-zero audioData, low-entropy bytes: unsupported, not encrypted.
    CHECK(state_of({}) == au::BankEntry::Unsupported);
    CHECK(state_of(std::vector<uint8_t>(500, 0)) == au::BankEntry::Unsupported);
    CHECK(state_of(std::vector<uint8_t>(5000, 0x5A)) == au::BankEntry::Unsupported);
    // A signature with nothing valid behind it.
    std::vector<uint8_t> id3 = {'I', 'D', '3', 3, 0, 0, 0, 0, 0x02, 0x00};   // a 256-byte tag, no audio after
    id3.resize(10 + 256, 0x20);
    CHECK(state_of(id3) == au::BankEntry::Unsupported);
    std::vector<uint8_t> oggs = {'O', 'g', 'g', 'S'};
    for (int i = 0; i < 600; ++i) oggs.push_back(uint8_t(i * 37 + 11));
    CHECK(state_of(oggs) == au::BankEntry::Unsupported);
    std::vector<uint8_t> riff = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'd', 'a', 't', 'a'};
    riff.resize(300, 1);
    CHECK(state_of(riff) == au::BankEntry::Unsupported);
    // Two complete frames and a third header whose frame runs past the span.
    std::vector<uint8_t> cut = mp3(3);
    cut.resize(417 * 2 + 10);
    CHECK_EQ(au::audioCodecOf(cut.data(), cut.size()), au::CODEC_UNKNOWN);
    CHECK(state_of(cut) == au::BankEntry::Unsupported);
    // Random bytes: likely encrypted, with or without a chance frame sync or zero first byte.
    CHECK(state_of(cipher(3000, 31)) == au::BankEntry::Encrypted);
    std::vector<uint8_t> z = cipher(3000, 32);
    z[0] = 0;
    CHECK(state_of(z) == au::BankEntry::Encrypted);
    // Audio 18d9f05 called encrypted: a one-frame clip with an ID3v1 tag after it, and a clip
    // behind zero padding (the padding is not part of the clip).
    std::vector<uint8_t> tagged = mp3(1);
    std::vector<uint8_t> tag(128, ' ');
    tag[0] = 'T'; tag[1] = 'A'; tag[2] = 'G';
    tagged.insert(tagged.end(), tag.begin(), tag.end());
    CHECK(state_of(tagged) == au::BankEntry::Audio);
    std::vector<uint8_t> padded(16, 0);
    const std::vector<uint8_t> m = mp3(5);
    padded.insert(padded.end(), m.begin(), m.end());
    const std::vector<uint8_t> bk = bank({{60, asnd(padded)}});
    const au::BankWalk w = au::walkBank(bk.data(), bk.size());
    CHECK(w.ok && w.entries.size() == 1 && w.entries[0].state == au::BankEntry::Audio);
    if (w.entries.size() == 1) CHECK(slice(bk, w.entries[0].audioOff, w.entries[0].audioLen) == m);
    // An ID3v2 tag in front of real frames is MP3.
    std::vector<uint8_t> id3mp3 = {'I', 'D', '3', 4, 0, 0, 0, 0, 0, 20};
    id3mp3.resize(30, 0);
    id3mp3.insert(id3mp3.end(), m.begin(), m.end());
    CHECK_EQ(au::audioCodecOf(id3mp3.data(), id3mp3.size()), au::CODEC_MP3);
    // The Ogg pages must fit: cut the fixture inside its first page.
    const std::vector<uint8_t> o = ogg();
    CHECK_EQ(au::audioCodecOf(o.data(), o.size()), au::CODEC_OGG);
    CHECK_EQ(au::audioCodecOf(o.data(), 40), au::CODEC_UNKNOWN);
    // The words both the browser and voice-export use.
    au::BankEntry e;
    e.state = au::BankEntry::Unsupported; e.note = "no audio data";
    CHECK_EQ(au::bankEntryStatus(e), std::string("unsupported: no audio data"));
    e.state = au::BankEntry::Encrypted;
    CHECK_EQ(au::bankEntryStatus(e), std::string("likely encrypted"));
    e.state = au::BankEntry::Audio; e.codec = au::CODEC_MP3;
    CHECK(au::bankEntryStatus(e).empty());
    e.codec = au::CODEC_WAV;
    CHECK_EQ(au::bankEntryStatus(e), std::string("export only: WAV (the player decodes MP1, MP2, MP3 and Ogg Vorbis)"));
}

namespace {

/// @brief A whole PCM WAV: fmt (mono, 8 kHz, 16-bit) then @p samples bytes of data.
std::vector<uint8_t> wav(size_t samples) {
    std::vector<uint8_t> w = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E',
                              'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0, 0x40, 0x1F, 0, 0, 0x80, 0x3E, 0, 0, 2, 0, 16, 0,
                              'd', 'a', 't', 'a'};
    for (int k = 0; k < 4; ++k) w.push_back(uint8_t(samples >> (8 * k)));
    w.resize(w.size() + samples, 0x10);
    if (samples & 1) w.push_back(0);
    put_u32(w, 4, uint32_t(w.size() - 8));
    return w;
}

/// @brief One FLAC frame of a mono 16-bit 8 kHz stream: header (192-sample block, frame number
/// @p number, CRC-8), a CONSTANT subframe holding @p value, then the frame's CRC-16.
std::vector<uint8_t> flac_frame(uint8_t number, uint16_t value) {
    std::vector<uint8_t> f = {0xFF, 0xF8, 0x14, 0x08, number};   // block 192, 8 kHz; mono, 16-bit; frame number
    f.push_back(au::detail::flacCrc8(f.data(), f.size()));
    f.push_back(0x00);                                        // CONSTANT subframe, no wasted bits
    f.push_back(uint8_t(value >> 8)); f.push_back(uint8_t(value));
    const uint16_t crc = au::detail::flacCrc16(f.data(), f.size());
    f.push_back(uint8_t(crc >> 8)); f.push_back(uint8_t(crc));
    return f;
}

/// @brief fLaC, STREAMINFO declaring @p total samples (0: not known; last metadata block when
/// there are no frames), a last PADDING block, then @p frames as given.
std::vector<uint8_t> flac_of(const std::vector<std::vector<uint8_t>>& frames, uint64_t total = 0) {
    std::vector<uint8_t> f = {'f', 'L', 'a', 'C', uint8_t(frames.empty() ? 0x80 : 0x00), 0, 0, 34,
                              0x10, 0, 0x10, 0, 0, 0, 0, 0, 0, 0, 0x01, 0xF4, 0x00, 0xF0};   // block 4096, 8 kHz, mono, 16-bit
    f.back() |= uint8_t(total >> 32);
    for (int k = 3; k >= 0; --k) f.push_back(uint8_t(total >> (8 * k)));
    f.resize(8 + 34, 0);
    if (!frames.empty()) {
        const uint8_t pad[4] = {0x81, 0, 0, 4};   // a last PADDING block of 4 bytes
        f.insert(f.end(), pad, pad + 4);
        f.insert(f.end(), 4, 0);
        for (const std::vector<uint8_t>& fr : frames) f.insert(f.end(), fr.begin(), fr.end());
    }
    return f;
}

/// @brief fLaC, STREAMINFO (last metadata block when @p frames is 0), then @p frames whole frames.
std::vector<uint8_t> flac(size_t frames) {
    std::vector<std::vector<uint8_t>> fr;
    for (size_t i = 0; i < frames; ++i) fr.push_back(flac_frame(uint8_t(i), uint16_t(0x1234 + i)));
    return flac_of(fr);
}

/// @brief Big-endian bit fields, as FLAC frames are written.
struct BitWriter {
    std::vector<uint8_t> out;
    unsigned used = 0;   // bits used in the last byte
    void put(uint64_t v, unsigned k) {
        for (unsigned i = k; i-- > 0;) {
            if (!used) out.push_back(0);
            out.back() |= uint8_t(((v >> i) & 1) << (7 - used));
            used = (used + 1) & 7;
        }
    }
    void unary(unsigned zeros) { for (unsigned i = 0; i < zeros; ++i) put(0, 1); put(1, 1); }
    void rice(int32_t v, unsigned param) {
        const uint32_t u = v >= 0 ? uint32_t(v) << 1 : (uint32_t(-v) << 1) - 1;
        unary(u >> param);
        put(u, param);
    }
    /// Zero bits to the byte boundary, then the CRC-16 of everything written.
    std::vector<uint8_t> frame() {
        used = 0;
        const uint16_t crc = au::detail::flacCrc16(out.data(), out.size());
        out.push_back(uint8_t(crc >> 8)); out.push_back(uint8_t(crc));
        return out;
    }
};

/// @brief A 16-sample FLAC frame header (block-size code 6, 8 kHz) with channel code @p ch and
/// sample-size code @p ss, frame number @p number, and its CRC-8.
void flac_header16(BitWriter& w, unsigned ch, unsigned ss, uint8_t number) {
    w.put(0xFFF8, 16); w.put(0x64, 8); w.put(ch << 4 | ss << 1, 8); w.put(number, 8); w.put(15, 8);
    w.put(au::detail::flacCrc8(w.out.data(), w.out.size()), 8);
}

/// @brief Two encoded FLAC frames of 16 samples each, between them every subframe kind and
/// residual coding: (1) mid/side stereo, 16-bit: a FIXED order-2 mid channel whose residual has
/// two Rice partitions, the second escaped to 5-bit raw samples, and a 17-bit side channel with
/// two wasted bits, coded as LPC order 2 with a Rice2 residual; (2) mono 8-bit VERBATIM.
std::vector<std::vector<uint8_t>> flac_coded_frames() {
    BitWriter a;
    flac_header16(a, 10, 4, 0);
    a.put(0, 1); a.put(8 + 2, 6); a.put(0, 1);                    // FIXED, order 2, no wasted bits
    a.put(1000, 16); a.put(1010, 16);                             // warm-up
    a.put(0, 2); a.put(1, 4);                                     // Rice, partition order 1
    a.put(3, 4);                                                  // partition 0: 8 - 2 samples, parameter 3
    for (int v : {1, -2, 30, -40, 0, 7}) a.rice(v, 3);
    a.put(15, 4); a.put(5, 5);                                    // partition 1: escaped, 5-bit raw samples
    for (int k = 0; k < 8; ++k) a.put(uint64_t(k * 3), 5);
    a.put(0, 1); a.put(32 + 1, 6); a.put(1, 1); a.unary(1);       // LPC, order 2; wasted bits: 2 (17 - 2 = 15)
    a.put(300, 15); a.put(310, 15);                               // warm-up
    a.put(11, 4); a.put(9, 5);                                    // 12-bit coefficients, shift 9
    a.put(1024, 12); a.put(4096 - 512, 12);
    a.put(1, 2); a.put(0, 4); a.put(4, 5);                        // Rice2, one partition, parameter 4
    for (int k = 0; k < 14; ++k) a.rice(k % 2 ? -k : k * 5, 4);
    BitWriter b;
    flac_header16(b, 0, 1, 1);
    b.put(0, 1); b.put(1, 6); b.put(0, 1);                        // VERBATIM
    for (int k = 0; k < 16; ++k) b.put(uint64_t(k * 9), 8);
    return {a.frame(), b.frame()};
}

} // namespace

// Review R46b M5a: "audio" means a whole file of a known container, every page, chunk and frame of
// it, from the first byte to the last. At a956e3e each of these passed as playable and the CLI
// wrote it: a 35-byte Ogg first page holding only "\x01vorbis", a WAV with only its fmt chunk, a
// FLAC with only STREAMINFO, and a real voice with ten bytes cut from its end.
CM_TEST(audio_bank, only_a_whole_file_is_audio_and_only_mp3_and_vorbis_play) {
    std::string why;
    // The bare beginning-of-stream page the review built.
    std::vector<uint8_t> bos = {'O', 'g', 'g', 'S', 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 7,
                                1, 'v', 'o', 'r', 'b', 'i', 's'};
    CHECK_EQ(bos.size(), size_t{35});
    CHECK_EQ(au::audioCodecOf(bos.data(), bos.size()), au::CODEC_UNKNOWN);
    CHECK(state_of(bos) == au::BankEntry::Unsupported);
    // The same page with its checksum right: still no real identification header.
    const std::vector<uint8_t> bosOk = ogg_page(2, 0, 0, {{1, 'v', 'o', 'r', 'b', 'i', 's'}});
    CHECK_EQ(au::audioCodecOf(bosOk.data(), bosOk.size(), &why), au::CODEC_UNKNOWN);
    CHECK_EQ(why, std::string("the Vorbis identification header is not valid"));
    // A whole stream, then each way it can fall short.
    const std::vector<uint8_t> o = ogg();
    CHECK_EQ(au::audioCodecOf(o.data(), o.size()), au::CODEC_OGG);
    CHECK(state_of(o) == au::BankEntry::Audio);
    std::vector<uint8_t> f = o;
    f.resize(f.size() - 1);                                         // the last page cut
    CHECK_EQ(au::audioCodecOf(f.data(), f.size(), &why), au::CODEC_UNKNOWN);
    CHECK_EQ(why, std::string("an Ogg page runs past the end of the data"));
    f = o;
    f.push_back(0);                                                 // a byte after the end-of-stream page
    CHECK_EQ(au::audioCodecOf(f.data(), f.size(), &why), au::CODEC_UNKNOWN);
    f = o;
    f[f.size() - 1] ^= 1;                                           // a damaged byte: the checksum fails
    CHECK_EQ(au::audioCodecOf(f.data(), f.size(), &why), au::CODEC_UNKNOWN);
    CHECK_EQ(why, std::string("an Ogg page fails its checksum"));
    {   // headers only: no audio packet, and a stream that never ends
        const std::vector<uint8_t> p0 = ogg_page(2, 0, 0, {std::vector<uint8_t>(o.begin() + 28, o.begin() + 58)});
        const std::vector<uint8_t> comment = {3, 'v', 'o', 'r', 'b', 'i', 's', 0, 0, 0, 0, 0, 0, 0, 0, 1};
        const std::vector<uint8_t> setup = vorbis_setup();
        std::vector<uint8_t> h = p0;
        const std::vector<uint8_t> p1 = ogg_page(4, 1, 0, {comment, setup});
        h.insert(h.end(), p1.begin(), p1.end());
        CHECK_EQ(au::audioCodecOf(h.data(), h.size(), &why), au::CODEC_UNKNOWN);
        CHECK_EQ(why, std::string("no Vorbis audio packets"));
        h = p0;
        const std::vector<uint8_t> p2 = ogg_page(0, 1, 0, {comment, setup, std::vector<uint8_t>(20, 0)});
        h.insert(h.end(), p2.begin(), p2.end());
        CHECK_EQ(au::audioCodecOf(h.data(), h.size(), &why), au::CODEC_UNKNOWN);
        CHECK_EQ(why, std::string("the last Ogg page does not end the stream"));
    }

    // WAV: whole, export-only. fmt alone (the review's 36 bytes) is not a WAV file.
    const std::vector<uint8_t> w = wav(100);
    CHECK_EQ(au::audioCodecOf(w.data(), w.size()), au::CODEC_WAV);
    std::vector<uint8_t> fmtOnly(w.begin(), w.begin() + 36);
    put_u32(fmtOnly, 4, 28);
    CHECK_EQ(au::audioCodecOf(fmtOnly.data(), fmtOnly.size(), &why), au::CODEC_UNKNOWN);
    CHECK_EQ(why, std::string("no WAV data chunk"));
    std::vector<uint8_t> wcut = w;
    wcut.resize(wcut.size() - 10);
    CHECK_EQ(au::audioCodecOf(wcut.data(), wcut.size()), au::CODEC_UNKNOWN);
    // FLAC: STREAMINFO alone (the review's 42 bytes) is not a FLAC file.
    const std::vector<uint8_t> fl = flac(1), siOnly = flac(0);
    CHECK_EQ(au::audioCodecOf(fl.data(), fl.size()), au::CODEC_FLAC);
    CHECK_EQ(siOnly.size(), size_t{42});
    CHECK_EQ(au::audioCodecOf(siOnly.data(), siOnly.size(), &why), au::CODEC_UNKNOWN);
    CHECK_EQ(why, std::string("no FLAC audio frames"));

    // MP3: the chain must reach the end. Ten bytes cut from the last frame, as R46b did to voice 3572.
    std::vector<uint8_t> m = mp3(6);
    m.resize(m.size() - 10);
    CHECK_EQ(au::audioCodecOf(m.data(), m.size(), &why), au::CODEC_UNKNOWN);
    CHECK_EQ(why, std::string("MP3 frames that stop before the end of the data"));
    CHECK(state_of(m) == au::BankEntry::Unsupported);
    // ... and keep one MPEG version, layer and sample rate (a 48 kHz frame inside a 44.1 kHz chain).
    // The 48 kHz frame is 384 bytes, so the frames still chain exactly to the end.
    std::vector<uint8_t> mixed = mp3(1);
    const uint8_t at48k[4] = {0xFF, 0xFB, 0x94, 0x00};
    mixed.insert(mixed.end(), at48k, at48k + 4);
    mixed.insert(mixed.end(), 384 - 4, uint8_t(0x22));
    const std::vector<uint8_t> tail = mp3(1);
    mixed.insert(mixed.end(), tail.begin(), tail.end());
    CHECK_EQ(au::detail::mp3Chain(mixed.data(), mixed.size(), 0, 10).end, mixed.size());
    CHECK_EQ(au::audioCodecOf(mixed.data(), mixed.size()), au::CODEC_UNKNOWN);

    // R46d (low): the export-only status names every codec the player decodes, and only those
    // (at 7d32147 it still said "MP3 and Ogg Vorbis" though MP1 and MP2 play).
    for (au::Codec k : {au::CODEC_MP3, au::CODEC_MP2, au::CODEC_MP1, au::CODEC_OGG, au::CODEC_WAV, au::CODEC_FLAC}) {
        const bool named = std::string(au::kPlayerCodecs).find(au::codecName(k)) != std::string::npos;
        CHECK_EQ(named, au::playableCodec(k));
        CHECK_EQ(au::exportOnlyStatus(k).empty(), au::playableCodec(k));
    }
    // Whole files: MPEG audio and Ogg Vorbis play; WAV and FLAC are listed, exported, not played.
    const std::vector<uint8_t> bk = bank({{70, asnd(mp3(3))}, {71, asnd(o)}, {72, asnd(w)}, {73, asnd(fl)}, {74, asnd(fmtOnly)}});
    const au::BankWalk bw = au::walkBank(bk.data(), bk.size());
    CHECK(bw.ok && bw.entries.size() == 5);
    if (bw.entries.size() != 5) return;
    for (size_t i = 0; i < 4; ++i) CHECK(bw.entries[i].state == au::BankEntry::Audio);
    CHECK(au::bankEntryStatus(bw.entries[0]).empty());
    CHECK(au::bankEntryStatus(bw.entries[1]).empty());
    CHECK_EQ(au::bankEntryStatus(bw.entries[2]), std::string("export only: WAV (the player decodes MP1, MP2, MP3 and Ogg Vorbis)"));
    CHECK_EQ(au::bankEntryStatus(bw.entries[3]), std::string("export only: FLAC (the player decodes MP1, MP2, MP3 and Ogg Vorbis)"));
    CHECK_EQ(au::bankEntryStatus(bw.entries[4]), std::string("unsupported: no WAV data chunk"));
    CHECK(au::playableCodec(au::CODEC_MP3) && au::playableCodec(au::CODEC_OGG));
    CHECK_FALSE(au::playableCodec(au::CODEC_WAV) || au::playableCodec(au::CODEC_FLAC));
}

// Review R46b M5b: "likely encrypted" needs at least 512 bytes of at least 7.7 bits per byte. At
// a956e3e 32 bytes of "ABCD" (2.0 bits) passed the length-scaled threshold (1.95) and was labelled
// encrypted by the browser and the CLI.
CM_TEST(audio_bank, likely_encrypted_needs_long_high_entropy_bytes) {
    std::vector<uint8_t> abcd;
    for (int i = 0; i < 8; ++i) abcd.insert(abcd.end(), {'A', 'B', 'C', 'D'});
    CHECK(au::classifyAudio(abcd.data(), abcd.size()).kind == au::AudioCheck::Unsupported);
    CHECK(state_of(abcd) == au::BankEntry::Unsupported);
    // Random bytes shorter than the floor: too short to judge.
    const std::vector<uint8_t> shortRandom = cipher(511, 41);
    const au::AudioCheck s = au::classifyAudio(shortRandom.data(), shortRandom.size());
    CHECK(s.kind == au::AudioCheck::Unsupported);
    CHECK_EQ(s.note, std::string("no supported audio stream (too short to judge)"));
    // At the floor and above, random bytes (about 7.6 at 512, 7.9 at 4096): 512 bytes of them can
    // fall below 7.7, which errs towards "unsupported"; 4096 cannot.
    const std::vector<uint8_t> longRandom = cipher(4096, 42);
    CHECK(au::classifyAudio(longRandom.data(), longRandom.size()).kind == au::AudioCheck::Encrypted);
    // Long but repetitive: unsupported.
    std::vector<uint8_t> text;
    while (text.size() < 4096) for (char ch : std::string("hello world ")) text.push_back(uint8_t(ch));
    CHECK(au::classifyAudio(text.data(), text.size()).kind == au::AudioCheck::Unsupported);
    // The rule's two constants, as documented.
    CHECK_EQ(au::kHighEntropyMinBytes, size_t{512});
    CHECK_NEAR(au::kHighEntropyBits, 7.7, 1e-12);
}

// Review R46b, M1 follow-up: a chunk before BKCK whose size cannot hold its own 8-byte header.
// At a956e3e the walk stepped past it (into the space that header needs) and read the bank.
CM_TEST(audio_bank, a_malformed_chunk_before_the_bank_is_refused) {
    const std::vector<uint8_t> good = bank({{80, asnd(mp3(3))}});
    CHECK(au::walkBank(good.data(), good.size()).ok);
    for (uint32_t size : {0u, 7u}) {
        std::vector<uint8_t> bk = good;
        const uint8_t junk[8] = {'J', 'U', 'N', 'K', uint8_t(size), 0, 0, 0};
        bk.insert(bk.begin() + 12, junk, junk + 8);   // chunk pointers are self-relative: the bank still reads past it
        const au::BankWalk w = au::walkBank(bk.data(), bk.size());
        CHECK_FALSE(w.ok);
        CHECK_EQ(w.error, std::string("a chunk before BKCK is too short for its header"));
    }
    // A well-formed chunk before it is stepped over as before.
    std::vector<uint8_t> bk = good;
    const uint8_t pad[16] = {'J', 'U', 'N', 'K', 8, 0, 0, 0, 0, 0, 16, 0, 0, 0, 0, 0};
    bk.insert(bk.begin() + 12, pad, pad + 16);
    CHECK(au::walkBank(bk.data(), bk.size()).ok);
}

// ---- review R46c ----------------------------------------------------------------------------

// R46c M5a (fallback): when the struct read fails, the signature scan only proposes candidates; each
// is exposed only when it is a whole, valid file. At 01044f9 the scan's own output was the clip, so
// an ASND or ABNK cut ten bytes short (the struct read fails), the bare cut stream, a loose Ogg
// with one damaged bit, the 35-byte Ogg page and the 36-byte fmt-only WAV all came out playable or
// exportable. The raw scan stays as it was, for the census to compare against.
CM_TEST(audio_bank, a_recovered_candidate_must_be_a_whole_file) {
    const std::vector<uint8_t> m = mp3(6);
    // Physically truncated ASND: the chunk runs past the end, the struct read fails.
    std::vector<uint8_t> cutAsnd = asnd(m);
    cutAsnd.resize(cutAsnd.size() - 10);
    au::AsndInfo ai;
    CHECK_FALSE(au::parseAsnd(cutAsnd.data(), cutAsnd.size(), ai));
    CHECK_FALSE(au::extractByFrameScan(cutAsnd.data(), cutAsnd.size()).empty());   // the raw scan, unchanged
    CHECK(au::recoverClips(cutAsnd.data(), cutAsnd.size()).empty());
    CHECK(au::extract(cutAsnd.data(), cutAsnd.size()).empty());
    // A shorter declared payload in an ASND that reads: refused by the struct path, as before.
    std::vector<uint8_t> shortDecl = asnd(m);
    put_u32(shortDecl, asnd_audio_field(8), uint32_t(m.size() - 10));
    CHECK(au::parseAsnd(shortDecl.data(), shortDecl.size(), ai));
    CHECK_FALSE(ai.whole());
    CHECK(au::extract(shortDecl.data(), shortDecl.size()).empty());
    // Physically truncated ABNK: the slot table cannot be read, the scan finds the cut stream.
    std::vector<uint8_t> cutBank = bank({{3572, asnd(m)}});
    cutBank.resize(cutBank.size() - 10);
    CHECK_FALSE(au::walkBank(cutBank.data(), cutBank.size()).ok);
    CHECK_FALSE(au::extractByFrameScan(cutBank.data(), cutBank.size()).empty());
    CHECK(au::extract(cutBank.data(), cutBank.size()).empty());
    // The bare stream cut inside its last frame.
    const std::vector<uint8_t> bare(m.begin(), m.end() - 10);
    CHECK(au::extract(bare.data(), bare.size()).empty());
    // A loose Ogg with one bit flipped: its checksum fails.
    std::vector<uint8_t> crc = ogg();
    crc[crc.size() - 1] ^= 1;
    CHECK(au::extract(crc.data(), crc.size()).empty());
    // The 35-byte first page alone and the 36-byte fmt-only WAV.
    const std::vector<uint8_t> bos = {'O', 'g', 'g', 'S', 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 7,
                                      1, 'v', 'o', 'r', 'b', 'i', 's'};
    CHECK(au::extract(bos.data(), bos.size()).empty());
    std::vector<uint8_t> fmtOnly = {'R', 'I', 'F', 'F', 28, 0, 0, 0, 'W', 'A', 'V', 'E',
                                    'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0, 0x40, 0x1F, 0, 0, 0x80, 0x3E, 0, 0, 2, 0, 16, 0};
    CHECK_EQ(fmtOnly.size(), size_t{36});
    CHECK(au::extract(fmtOnly.data(), fmtOnly.size()).empty());

    // What the fallback still recovers: whole files. A legacy (unknown-version) ASND holding a
    // whole MP3, and one holding a whole Ogg with otherData after it -- the scan runs the Ogg to
    // the end of the entry; the recovered clip stops at its end-of-stream page.
    std::vector<uint8_t> v9 = asnd(m);
    v9[12 + 8] = 9;
    std::vector<au::Clip> clips = au::extract(v9.data(), v9.size());
    CHECK_EQ(clips.size(), size_t{1});
    if (!clips.empty()) { CHECK(clips[0].data == m); CHECK_EQ(clips[0].codec, au::CODEC_MP3); }
    const std::vector<uint8_t> o = ogg();
    std::vector<uint8_t> v9o = asnd(o, 2, 8, std::vector<uint8_t>(40, 0x5A));
    v9o[12 + 8] = 9;
    CHECK_FALSE(au::extractByFrameScan(v9o.data(), v9o.size()).empty());
    clips = au::extract(v9o.data(), v9o.size());
    CHECK_EQ(clips.size(), size_t{1});
    if (!clips.empty()) { CHECK(clips[0].data == o); CHECK_EQ(clips[0].codec, au::CODEC_OGG); }
    // A legacy bank of several MP3 clips, each behind a small header: every whole run is kept.
    std::vector<uint8_t> legacy = {'P', 'F', 1, 0, 0, 0, 12, 0, 'A', 'B', 'N', 'K'};
    const std::vector<uint8_t> a = mp3(3), b = mp3(4);
    legacy.insert(legacy.end(), 20, 0x01);
    legacy.insert(legacy.end(), a.begin(), a.end());
    legacy.insert(legacy.end(), 20, 0x02);
    legacy.insert(legacy.end(), b.begin(), b.end());
    clips = au::extract(legacy.data(), legacy.size());
    CHECK_EQ(clips.size(), size_t{2});
    if (clips.size() == 2) { CHECK(clips[0].data == a); CHECK(clips[1].data == b); }
}

namespace {

/// @brief An APE tag: optional header, @p items as {key, value}, footer. @p version 2000 (APEv2) or 1000.
std::vector<uint8_t> ape_tag(const std::vector<std::pair<std::string, std::string>>& items, bool header = true,
                             uint32_t version = 2000) {
    std::vector<uint8_t> body;
    for (const auto& [k, v] : items) {
        for (int i = 0; i < 4; ++i) body.push_back(uint8_t(v.size() >> (8 * i)));
        body.insert(body.end(), 4, 0);                        // item flags
        body.insert(body.end(), k.begin(), k.end());
        body.push_back(0);
        body.insert(body.end(), v.begin(), v.end());
    }
    auto block = [&](bool isHeader) {
        std::vector<uint8_t> b = {'A', 'P', 'E', 'T', 'A', 'G', 'E', 'X'};
        const uint32_t flags = (header ? 0x80000000u : 0) | (isHeader ? 0x20000000u : 0);
        for (uint32_t v : {version, uint32_t(body.size() + 32), uint32_t(items.size()), flags})
            for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i)));
        b.insert(b.end(), 8, 0);
        return b;
    };
    std::vector<uint8_t> out;
    if (header) out = block(true);
    out.insert(out.end(), body.begin(), body.end());
    const std::vector<uint8_t> footer = block(false);
    out.insert(out.end(), footer.begin(), footer.end());
    return out;
}

std::vector<uint8_t> cat(std::vector<uint8_t> a, const std::vector<uint8_t>& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

} // namespace

// R46c M5a (validator): a tag after the frames must be a whole tag. At 01044f9 voice 3572 followed by
// just "APETAGEX" (8 bytes), or that marker and 300 arbitrary bytes, was a playable MP3.
CM_TEST(audio_bank, an_ape_tag_after_the_frames_must_be_whole) {
    const std::vector<uint8_t> m = mp3(5);
    const std::vector<uint8_t> marker = {'A', 'P', 'E', 'T', 'A', 'G', 'E', 'X'};
    std::string why;
    CHECK_EQ(au::audioCodecOf(cat(m, marker).data(), m.size() + 8, &why), au::CODEC_UNKNOWN);
    std::vector<uint8_t> junk = cat(m, marker);
    for (int i = 0; i < 300; ++i) junk.push_back(uint8_t(i * 7 + 3));
    CHECK_EQ(au::audioCodecOf(junk.data(), junk.size()), au::CODEC_UNKNOWN);
    CHECK(state_of(junk) == au::BankEntry::Unsupported);
    // Whole tags: APEv2 with and without a header, APEv1, and APEv2 followed by an ID3v1 tag.
    const std::vector<uint8_t> v2 = cat(m, ape_tag({{"Title", "voice"}, {"Artist", "test"}}));
    CHECK_EQ(au::audioCodecOf(v2.data(), v2.size()), au::CODEC_MP3);
    CHECK(state_of(v2) == au::BankEntry::Audio);
    const std::vector<uint8_t> v2nh = cat(m, ape_tag({{"Title", "voice"}}, false));
    CHECK_EQ(au::audioCodecOf(v2nh.data(), v2nh.size()), au::CODEC_MP3);
    const std::vector<uint8_t> v1 = cat(m, ape_tag({{"Title", "voice"}}, false, 1000));
    CHECK_EQ(au::audioCodecOf(v1.data(), v1.size()), au::CODEC_MP3);
    std::vector<uint8_t> id3v1(128, ' ');
    id3v1[0] = 'T'; id3v1[1] = 'A'; id3v1[2] = 'G';
    const std::vector<uint8_t> both = cat(v2, id3v1);
    CHECK_EQ(au::audioCodecOf(both.data(), both.size()), au::CODEC_MP3);
    // Each way a tag can be wrong: one item fewer than it declares, a size that does not
    // reach back to the frames, a bad key, the footer cut, bytes after it.
    std::vector<uint8_t> t = ape_tag({{"Title", "voice"}, {"Artist", "test"}});
    put_u32(t, t.size() - 16, 3);                                 // footer item count
    CHECK_EQ(au::audioCodecOf(cat(m, t).data(), m.size() + t.size()), au::CODEC_UNKNOWN);
    t = ape_tag({{"Title", "voice"}}, false);
    const std::vector<uint8_t> shortSize = cat(cat(m, {0x11, 0x22}), t);   // two stray bytes before the tag
    CHECK_EQ(au::audioCodecOf(shortSize.data(), shortSize.size()), au::CODEC_UNKNOWN);
    t = ape_tag({{"T\x01tle", "voice"}}, false);
    CHECK_EQ(au::audioCodecOf(cat(m, t).data(), m.size() + t.size()), au::CODEC_UNKNOWN);
    std::vector<uint8_t> cut = v2;
    cut.resize(cut.size() - 1);
    CHECK_EQ(au::audioCodecOf(cut.data(), cut.size()), au::CODEC_UNKNOWN);
    const std::vector<uint8_t> after = cat(v2, {0});
    CHECK_EQ(au::audioCodecOf(after.data(), after.size()), au::CODEC_UNKNOWN);
}

// R46c M5a (validator): the Vorbis comment header is walked to its framing bit and the setup header
// must hold a codebook. At 01044f9 a 197-byte stream whose comment header declared one absent comment
// and lacked its framing byte, and whose setup header was only its seven-byte signature, was
// playable and exported (it does not decode).
CM_TEST(audio_bank, vorbis_comment_and_setup_headers_are_checked) {
    std::string why;
    CHECK_EQ(au::audioCodecOf(ogg().data(), ogg().size()), au::CODEC_OGG);
    const std::vector<uint8_t> two = ogg(vorbis_comment({"TITLE=voice", "ARTIST=test"}));
    CHECK_EQ(au::audioCodecOf(two.data(), two.size()), au::CODEC_OGG);
    // The review's stream: one comment declared, none stored, no framing byte; a marker-only setup.
    const std::vector<uint8_t> absent = {3, 'v', 'o', 'r', 'b', 'i', 's', 4, 0, 0, 0, 't', 'e', 's', 't', 1, 0, 0, 0};
    const std::vector<uint8_t> marker = {5, 'v', 'o', 'r', 'b', 'i', 's'};
    std::vector<uint8_t> r = ogg(absent, marker);
    CHECK_EQ(au::audioCodecOf(r.data(), r.size(), &why), au::CODEC_UNKNOWN);
    CHECK_EQ(why, std::string("the Vorbis comment header is cut short"));
    CHECK(state_of(r) == au::BankEntry::Unsupported);
    // Each fault alone.
    r = ogg(absent);
    CHECK_EQ(au::audioCodecOf(r.data(), r.size(), &why), au::CODEC_UNKNOWN);
    CHECK_EQ(why, std::string("the Vorbis comment header is cut short"));
    std::vector<uint8_t> noFraming = vorbis_comment({"TITLE=voice"});
    noFraming.back() = 0;
    r = ogg(noFraming);
    CHECK_EQ(au::audioCodecOf(r.data(), r.size(), &why), au::CODEC_UNKNOWN);
    CHECK_EQ(why, std::string("the Vorbis comment header has no framing bit"));
    std::vector<uint8_t> longComment = vorbis_comment({"TITLE=voice"});
    put_u32(longComment, 19, 200);                                // the comment's length runs past the packet
    r = ogg(longComment);
    CHECK_EQ(au::audioCodecOf(r.data(), r.size(), &why), au::CODEC_UNKNOWN);
    CHECK_EQ(why, std::string("the Vorbis comment header is cut short"));
    r = ogg(vorbis_comment(), marker);
    CHECK_EQ(au::audioCodecOf(r.data(), r.size(), &why), au::CODEC_UNKNOWN);
    CHECK_EQ(why, std::string("the Vorbis setup header is not valid"));
    // R46d (low): the codebook sync with nothing after it (no dimensions, entries or framing bit).
    const std::vector<uint8_t> bareSync = {5, 'v', 'o', 'r', 'b', 'i', 's', 0, 'B', 'C', 'V'};
    r = ogg(vorbis_comment(), bareSync);
    CHECK_EQ(au::audioCodecOf(r.data(), r.size(), &why), au::CODEC_UNKNOWN);
    CHECK_EQ(why, std::string("the Vorbis setup header is not valid"));
    std::vector<uint8_t> fields = bareSync;
    fields.insert(fields.end(), {1, 0, 8, 0, 0});                 // dimensions 1, entries 8
    r = ogg(vorbis_comment(), fields);
    CHECK_EQ(au::audioCodecOf(r.data(), r.size()), au::CODEC_UNKNOWN);   // still no framing byte after them
    fields.push_back(1);
    r = ogg(vorbis_comment(), fields);
    CHECK_EQ(au::audioCodecOf(r.data(), r.size()), au::CODEC_OGG);
    std::vector<uint8_t> noSync = vorbis_setup();
    noSync[9] = 'X';
    r = ogg(vorbis_comment(), noSync);
    CHECK_EQ(au::audioCodecOf(r.data(), r.size(), &why), au::CODEC_UNKNOWN);
    CHECK_EQ(why, std::string("the Vorbis setup header is not valid"));
    std::vector<uint8_t> zeroEnd = vorbis_setup();
    zeroEnd.back() = 0;                                           // the framing bit is in the last byte
    r = ogg(vorbis_comment(), zeroEnd);
    CHECK_EQ(au::audioCodecOf(r.data(), r.size(), &why), au::CODEC_UNKNOWN);
}

// R46c M5a (validator): a FLAC is whole only when its frames are, to the last byte; a WAV's PCM data
// holds whole sample frames. At 01044f9 a real FLAC cut to its metadata and six frame-header bytes,
// or cut eight bytes from its end, and a 16-bit WAV holding one data byte, were exported as whole.
CM_TEST(audio_bank, flac_frames_and_wav_sample_frames_must_be_whole) {
    std::string why;
    const std::vector<uint8_t> f1 = flac(1), f3 = flac(3);
    CHECK_EQ(au::audioCodecOf(f1.data(), f1.size()), au::CODEC_FLAC);
    CHECK_EQ(au::audioCodecOf(f3.data(), f3.size()), au::CODEC_FLAC);
    CHECK(state_of(f3) == au::BankEntry::Audio);
    // Metadata and six frame-header bytes.
    std::vector<uint8_t> hdr = flac(1);
    hdr.resize(hdr.size() - 5);
    CHECK_EQ(hdr.size(), flac(0).size() + 8 + 6);
    CHECK_EQ(au::audioCodecOf(hdr.data(), hdr.size(), &why), au::CODEC_UNKNOWN);
    CHECK(state_of(hdr) == au::BankEntry::Unsupported);
    // Cut eight bytes from the end (inside the last frame).
    std::vector<uint8_t> cut = f3;
    cut.resize(cut.size() - 8);
    CHECK_EQ(au::audioCodecOf(cut.data(), cut.size(), &why), au::CODEC_UNKNOWN);
    CHECK_EQ(why, std::string("the FLAC frames do not run whole to the end of the data"));
    // A damaged byte in a frame, a damaged frame header, bytes after the last frame.
    std::vector<uint8_t> bad = f3;
    bad[bad.size() - 4] ^= 0x40;
    CHECK_EQ(au::audioCodecOf(bad.data(), bad.size()), au::CODEC_UNKNOWN);
    bad = f3;
    bad[flac(0).size() + 8 + 2] ^= 0x01;                          // first frame's sample-rate code: CRC-8 fails
    CHECK_EQ(au::audioCodecOf(bad.data(), bad.size()), au::CODEC_UNKNOWN);
    const std::vector<uint8_t> tail = cat(f3, {0x00, 0x00});
    CHECK_EQ(au::audioCodecOf(tail.data(), tail.size()), au::CODEC_UNKNOWN);

    // WAV: one data byte of 16-bit mono PCM (plus its RIFF pad byte) is half a sample.
    const std::vector<uint8_t> w = wav(100);
    CHECK_EQ(au::audioCodecOf(w.data(), w.size()), au::CODEC_WAV);
    const std::vector<uint8_t> one = wav(1);
    CHECK_EQ(one.size(), size_t{46});
    CHECK_EQ(au::audioCodecOf(one.data(), one.size(), &why), au::CODEC_UNKNOWN);
    CHECK_EQ(why, std::string("the WAV data chunk does not hold whole sample frames"));
    CHECK(state_of(one) == au::BankEntry::Unsupported);
    const std::vector<uint8_t> odd = wav(101);
    CHECK_EQ(au::audioCodecOf(odd.data(), odd.size()), au::CODEC_UNKNOWN);
    // A PCM fmt whose block align disagrees with its channels and sample size.
    std::vector<uint8_t> align = wav(100);
    align[32] = 4;
    CHECK_EQ(au::audioCodecOf(align.data(), align.size(), &why), au::CODEC_UNKNOWN);
    CHECK_EQ(why, std::string("the WAV fmt chunk is not valid"));
}

// R46d (medium): a FLAC frame ends where its coded subframes do, not where a CRC-16 first comes
// out zero. At 7d32147 a valid frame ending in the CRC bytes `eb 00` (a CONSTANT subframe of 16613)
// was refused while the same file one byte short was exported, and a file cut after its first frame
// passed although STREAMINFO declared more samples.
CM_TEST(audio_bank, flac_frames_end_where_their_subframes_do) {
    std::string why;
    const std::vector<uint8_t> fr = flac_frame(0, 16613);
    const std::vector<uint8_t> expect = {0xFF, 0xF8, 0x14, 0x08, 0x00, 0x2B, 0x00, 0x40, 0xE5, 0xEB, 0x00};
    CHECK(fr == expect);                                          // the review's frame, byte for byte
    const std::vector<uint8_t> zeroEnd = flac_of({fr});
    CHECK_EQ(au::audioCodecOf(zeroEnd.data(), zeroEnd.size(), &why), au::CODEC_FLAC);
    CHECK(state_of(zeroEnd) == au::BankEntry::Audio);
    const std::vector<uint8_t> zeroCut(zeroEnd.begin(), zeroEnd.end() - 1);
    CHECK_EQ(au::audioCodecOf(zeroCut.data(), zeroCut.size(), &why), au::CODEC_UNKNOWN);
    CHECK_EQ(why, std::string("the FLAC frames do not run whole to the end of the data"));
    CHECK(state_of(zeroCut) == au::BankEntry::Unsupported);
    // The same frame followed by another: the CRC's zero low byte is still the frame's own.
    const std::vector<uint8_t> two = flac_of({fr, flac_frame(1, 0x1234)});
    CHECK_EQ(au::audioCodecOf(two.data(), two.size()), au::CODEC_FLAC);

    // STREAMINFO's nonzero total is the samples the frames hold: 3 x 192.
    std::vector<std::vector<uint8_t>> three;
    for (uint8_t i = 0; i < 3; ++i) three.push_back(flac_frame(i, uint16_t(0x1234 + i)));
    const std::vector<uint8_t> whole = flac_of(three, 576);
    CHECK_EQ(au::audioCodecOf(whole.data(), whole.size()), au::CODEC_FLAC);
    const std::vector<uint8_t> prefix = flac_of({three[0]}, 576);   // cut after frame 1: every CRC holds
    CHECK_EQ(au::audioCodecOf(prefix.data(), prefix.size(), &why), au::CODEC_UNKNOWN);
    CHECK_EQ(why, std::string("the FLAC frames do not hold the samples STREAMINFO declares"));
    CHECK(state_of(prefix) == au::BankEntry::Unsupported);
    const std::vector<uint8_t> over = flac_of(three, 575);
    CHECK_EQ(au::audioCodecOf(over.data(), over.size()), au::CODEC_UNKNOWN);
    const std::vector<uint8_t> unknown = flac_of({three[0]}, 0);     // 0: the total is not known
    CHECK_EQ(au::audioCodecOf(unknown.data(), unknown.size()), au::CODEC_FLAC);

    // Encoded frames: FIXED and LPC subframes, Rice, Rice2 and escaped partitions, wasted bits,
    // a side channel's extra bit, VERBATIM.
    const std::vector<std::vector<uint8_t>> coded = flac_coded_frames();
    const std::vector<uint8_t> c = flac_of(coded, 32);
    CHECK_EQ(au::audioCodecOf(c.data(), c.size(), &why), au::CODEC_FLAC);
    for (size_t cutBytes : {size_t{1}, size_t{2}, size_t{3}, coded[1].size()}) {
        const std::vector<uint8_t> cut(c.begin(), c.end() - std::ptrdiff_t(cutBytes));
        CHECK_EQ(au::audioCodecOf(cut.data(), cut.size()), au::CODEC_UNKNOWN);
    }
    const std::vector<uint8_t> cTotal = flac_of(coded, 33);
    CHECK_EQ(au::audioCodecOf(cTotal.data(), cTotal.size()), au::CODEC_UNKNOWN);
    // A reserved subframe type (0b000010) in the verbatim frame, its CRCs recomputed: no frame.
    std::vector<uint8_t> reserved = coded[1];
    reserved[7] = uint8_t(2 << 1);
    const uint16_t crc = au::detail::flacCrc16(reserved.data(), reserved.size() - 2);
    reserved[reserved.size() - 2] = uint8_t(crc >> 8); reserved.back() = uint8_t(crc);
    const std::vector<uint8_t> r = flac_of({coded[0], reserved});
    CHECK_EQ(au::audioCodecOf(r.data(), r.size()), au::CODEC_UNKNOWN);
}

// R46c (low): MPEG Layer I and II are named for what they are. At 01044f9 an 11,284-byte MP2 tone was
// exported as ".mp3" with codec "MP3" (the player decodes all three layers).
CM_TEST(audio_bank, mpeg_layers_one_and_two_are_not_called_mp3) {
    auto frames = [](uint8_t b1, uint8_t b2, size_t len, size_t count) {
        std::vector<uint8_t> out;
        for (size_t i = 0; i < count; ++i) {
            const uint8_t hdr[4] = {0xFF, b1, b2, 0x00};
            out.insert(out.end(), hdr, hdr + 4);
            out.insert(out.end(), len - 4, uint8_t(i + 1));
        }
        return out;
    };
    const std::vector<uint8_t> mp2 = frames(0xFD, 0x80, 417, 5);   // MPEG-1 Layer II, 128 kbps, 44.1 kHz
    const std::vector<uint8_t> mp1 = frames(0xFF, 0x40, 136, 5);   // MPEG-1 Layer I, 128 kbps, 44.1 kHz
    CHECK_EQ(au::audioCodecOf(mp2.data(), mp2.size()), au::CODEC_MP2);
    CHECK_EQ(au::audioCodecOf(mp1.data(), mp1.size()), au::CODEC_MP1);
    CHECK_EQ(std::string(au::codecName(au::CODEC_MP2)), std::string("MP2"));
    CHECK_EQ(std::string(au::codecName(au::CODEC_MP1)), std::string("MP1"));
    CHECK(au::playableCodec(au::CODEC_MP2) && au::playableCodec(au::CODEC_MP1));
    CHECK_EQ(std::string(au::fileExtension(au::CODEC_MP2)), std::string(".mp2"));
    CHECK_EQ(std::string(au::fileExtension(au::CODEC_MP1)), std::string(".mp1"));
    CHECK_EQ(std::string(au::fileExtension(au::CODEC_MP3)), std::string(".mp3"));
    CHECK_EQ(std::string(au::fileExtension(au::CODEC_OGG)), std::string(".ogg"));
    CHECK_EQ(std::string(au::fileExtension(au::CODEC_WAV)), std::string(".wav"));
    CHECK_EQ(std::string(au::fileExtension(au::CODEC_FLAC)), std::string(".flac"));
    // In a bank, and behind an ID3v2 tag.
    const std::vector<uint8_t> bk = bank({{90, asnd(mp2)}});
    const au::BankWalk w = au::walkBank(bk.data(), bk.size());
    CHECK(w.ok && w.entries.size() == 1);
    if (w.entries.size() == 1) {
        CHECK(w.entries[0].state == au::BankEntry::Audio);
        CHECK_EQ(w.entries[0].codec, au::CODEC_MP2);
        CHECK(au::bankEntryStatus(w.entries[0]).empty());
    }
    std::vector<uint8_t> id3 = {'I', 'D', '3', 4, 0, 0, 0, 0, 0, 20};
    id3.resize(30, 0);
    id3.insert(id3.end(), mp2.begin(), mp2.end());
    CHECK_EQ(au::audioCodecOf(id3.data(), id3.size()), au::CODEC_MP2);
    // The Layer III fixture stays MP3, and the fallback names a recovered Layer II run MP2.
    CHECK_EQ(au::audioCodecOf(mp3(3).data(), mp3(3).size()), au::CODEC_MP3);
    std::vector<uint8_t> v9 = asnd(mp2);
    v9[12 + 8] = 9;
    const std::vector<au::Clip> clips = au::extract(v9.data(), v9.size());
    CHECK(clips.size() == 1 && clips[0].codec == au::CODEC_MP2);
}
