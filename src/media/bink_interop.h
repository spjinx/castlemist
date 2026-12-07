// bink_interop.h -- castlemist's own declaration of the Bink 2.7 binary interface.
//
// castlemist never links against Bink and ships none of it. At run time
// video_player.cpp loads bink2w64.dll -- the copy that comes inside the user's
// own Guild Wars 2 install (Gw2.dat, BINARIES) -- and resolves each entry point
// by name with GetProcAddress. This header describes only the part of that
// DLL's binary interface castlemist calls: the exports it resolves, the
// argument and return types they take, the few flag values it passes, and the
// handful of fields it reads from the movie handle the DLL returns.
//
// Everything here was written for castlemist. The values match the 2.7-series
// runtime GW2 ships (2.7p / 1.3009); the static_asserts at the bottom pin the
// struct size and every field offset the player reads, so a mismatch fails the
// build rather than reading the wrong memory at run time.
#ifndef CASTLEMIST_MEDIA_BINK_INTEROP_H
#define CASTLEMIST_MEDIA_BINK_INTEROP_H

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace castlemist::vid::bink {

// Only the 64-bit runtime is supported. On x64 Windows there is a single C
// calling convention (the Microsoft x64 ABI); the DLL's __stdcall annotations
// are ignored there, so the function-pointer types below carry none.
static_assert(sizeof(void*) == 8, "bink_interop.h describes the x64 bink2w64.dll only");

// ------------------------------------------------------------- movie handle --
//
// What BinkOpen returns. The runtime owns and fills it; castlemist only reads
// the fields named here and treats the rest as opaque. The reserved ranges keep
// each named field at the offset the runtime writes it to.
struct alignas(8) Movie {
    uint32_t width;          // pixels
    uint32_t height;         // pixels
    uint32_t frames;         // frame count
    uint32_t frame_num;      // 1-based number of the frame to be shown next
    uint8_t  reserved_16[4];
    uint32_t frame_rate;     // frames per second = frame_rate / frame_rate_div
    uint32_t frame_rate_div;
    uint8_t  reserved_28[28];
    int32_t  num_tracks;     // audio tracks in the file
    uint8_t  reserved_60[1684];
};

// Audio track handle from BinkOpenTrack. Opaque: the player copies the prefix
// below out of it byte-wise rather than dereferencing a Track.
struct Track;

// The first bytes of the track handle as the 2.7p / 1.3009 runtime fills them,
// measured on a 48 kHz stereo GW2 cinematic: {48000, 2, 154624, 0}. Earlier
// 2.7 builds put a bits-per-sample word between frequency and channels, so this
// layout is only applied when runtime_version() is kTrackPrefixRuntime.
struct TrackPrefix {
    uint32_t frequency;   // Hz
    uint32_t channels;
};
inline constexpr const char* kTrackPrefixRuntime = "2.7p/1.3009";

// ------------------------------------------------------- BinkOpen flags --

inline constexpr uint32_t kOpenSoundTrack  = 0x00004000u; // use the tracks set by BinkSetSoundTrack
inline constexpr uint32_t kOpenAlpha       = 0x00100000u; // decode the alpha plane (also the header's has-alpha bit)
inline constexpr uint32_t kOpenFromMemory  = 0x04000000u; // `name` points at the whole file image

// ------------------------------------------- BinkCopyToBuffer pixel formats --

inline constexpr uint32_t kSurface32BGRx = 3;
inline constexpr uint32_t kSurface32BGRA = 5;

// ------------------------------------------------------------- entry points --

// Sound back-ends. BinkSetSoundSystem / BinkSetSoundSystem2 take a selector
// export (BinkOpenDirectSound, BinkOpenXAudio2, ...) and call it with their
// remaining arguments; the selector returns the back-end's open routine, which
// only the runtime itself ever calls. castlemist passes selectors through
// untouched, so that routine stays an opaque pointer here.
struct SoundBackend;
using PFN_BinkSoundSelect1 = SoundBackend* (*)(uintptr_t param);
using PFN_BinkSoundSelect2 = SoundBackend* (*)(uintptr_t param1, uintptr_t param2);

using PFN_BinkOpen            = Movie* (*)(const char* name, uint32_t flags);
using PFN_BinkClose           = void (*)(Movie*);
using PFN_BinkDoFrame         = int32_t (*)(Movie*);
using PFN_BinkNextFrame       = void (*)(Movie*);
using PFN_BinkWait            = int32_t (*)(Movie*);
using PFN_BinkPause           = int32_t (*)(Movie*, int32_t pause);
using PFN_BinkCopyToBuffer    = int32_t (*)(Movie*, void* dest, int32_t dest_pitch, uint32_t dest_height,
                                            uint32_t dest_x, uint32_t dest_y, uint32_t format);
using PFN_BinkGoto            = void (*)(Movie*, uint32_t frame, int32_t flags);
using PFN_BinkGetError        = char* (*)();
using PFN_BinkSetSoundSystem  = int32_t (*)(PFN_BinkSoundSelect1 select, uintptr_t param);
using PFN_BinkSetSoundSystem2 = int32_t (*)(PFN_BinkSoundSelect2 select, uintptr_t param1, uintptr_t param2);
using PFN_BinkOpenWaveOut     = PFN_BinkSoundSelect1;
using PFN_BinkOpenDirectSound = PFN_BinkSoundSelect1;
using PFN_BinkOpenXAudio2     = PFN_BinkSoundSelect2; // (IXAudio2*, mastering voice*)
using PFN_BinkSetSoundTrack   = void (*)(uint32_t count, uint32_t* track_ids);
using PFN_BinkSetVolume       = void (*)(Movie*, uint32_t track_id, int32_t volume);
using PFN_BinkSetWillLoop     = void (*)(Movie*, int32_t on);
using PFN_BinkGetTrackID      = uint32_t (*)(Movie*, uint32_t track_index);
using PFN_BinkGetTrackType    = uint32_t (*)(Movie*, uint32_t track_index);
using PFN_BinkGetTrackMaxSize = uint32_t (*)(Movie*, uint32_t track_index);
using PFN_BinkOpenTrack       = Track* (*)(Movie*, uint32_t track_index);
using PFN_BinkCloseTrack      = void (*)(Track*);
using PFN_BinkFreeGlobals     = void (*)();

// The one list of exports the player resolves: X(member, export, required).
// The Api struct, the binding loop and the export tables below are all
// generated from it, so a name cannot be validated without also being bound.
// A DLL missing a required export is rejected; a missing optional one only
// switches off the capability that uses it.
#define CASTLEMIST_BINK_EXPORTS(X)                    \
    X(Open,            BinkOpen,            true)     \
    X(Close,           BinkClose,           true)     \
    X(DoFrame,         BinkDoFrame,         true)     \
    X(NextFrame,       BinkNextFrame,       true)     \
    X(Wait,            BinkWait,            true)     \
    X(Pause,           BinkPause,           true)     \
    X(CopyToBuffer,    BinkCopyToBuffer,    true)     \
    X(Goto,            BinkGoto,            true)     \
    X(GetError,        BinkGetError,        true)     \
    X(SetSoundSystem,  BinkSetSoundSystem,  true)     \
    X(SetSoundTrack,   BinkSetSoundTrack,   true)     \
    X(SetVolume,       BinkSetVolume,       true)     \
    X(SetWillLoop,     BinkSetWillLoop,     true)     \
    X(GetTrackID,      BinkGetTrackID,      true)     \
    X(SetSoundSystem2, BinkSetSoundSystem2, false)    \
    X(OpenWaveOut,     BinkOpenWaveOut,     false)    \
    X(OpenDirectSound, BinkOpenDirectSound, false)    \
    X(OpenXAudio2,     BinkOpenXAudio2,     false)    \
    X(GetTrackType,    BinkGetTrackType,    false)    \
    X(GetTrackMaxSize, BinkGetTrackMaxSize, false)    \
    X(OpenTrack,       BinkOpenTrack,       false)    \
    X(CloseTrack,      BinkCloseTrack,      false)    \
    X(FreeGlobals,     BinkFreeGlobals,     false)

struct Export {
    const char* name;
    bool        required;
};
#define CASTLEMIST_BINK_EXPORT_ROW(member, name, required) Export{#name, required},
inline constexpr Export kExports[] = {CASTLEMIST_BINK_EXPORTS(CASTLEMIST_BINK_EXPORT_ROW)};
#undef CASTLEMIST_BINK_EXPORT_ROW

// ---------------------------------------------------------- layout checks --
//
// Measured on the 2.7 movie handle (x64): 1744 bytes, 8-byte aligned.
static_assert(sizeof(Movie) == 1744, "Bink 2.7 movie handle is 1744 bytes");
static_assert(alignof(Movie) == 8);
static_assert(offsetof(Movie, width) == 0);
static_assert(offsetof(Movie, height) == 4);
static_assert(offsetof(Movie, frames) == 8);
static_assert(offsetof(Movie, frame_num) == 12);
static_assert(offsetof(Movie, frame_rate) == 20);
static_assert(offsetof(Movie, frame_rate_div) == 24);
static_assert(offsetof(Movie, num_tracks) == 56);
static_assert(sizeof(TrackPrefix) == 8);
static_assert(offsetof(TrackPrefix, frequency) == 0);
static_assert(offsetof(TrackPrefix, channels) == 4);

// Each sound registrar accepts only selectors of its own arity. XAudio2's
// selector takes two arguments, so it must go through BinkSetSoundSystem2;
// handing it to the one-argument registrar would leave its second argument
// undefined. These fail the build if the declarations ever drift that way.
static_assert(std::is_invocable_r_v<int32_t, PFN_BinkSetSoundSystem2, PFN_BinkOpenXAudio2, uintptr_t, uintptr_t>);
static_assert(!std::is_invocable_v<PFN_BinkSetSoundSystem, PFN_BinkOpenXAudio2, uintptr_t>);
static_assert(std::is_invocable_r_v<int32_t, PFN_BinkSetSoundSystem, PFN_BinkOpenDirectSound, uintptr_t>);
static_assert(std::is_invocable_r_v<int32_t, PFN_BinkSetSoundSystem, PFN_BinkOpenWaveOut, uintptr_t>);
static_assert(!std::is_invocable_v<PFN_BinkSetSoundSystem2, PFN_BinkOpenDirectSound, uintptr_t, uintptr_t>);

} // namespace castlemist::vid::bink

#endif // CASTLEMIST_MEDIA_BINK_INTEROP_H
