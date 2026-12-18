/// @file
/// @brief Audio clips, cinematic subtitles and Bink video metadata.
/// @ingroup extract

#pragma once

#include <cstdint>
#include <string>
#include <vector>

/// @addtogroup extract
/// @{

/// @brief One sound of an audio entry.
///
/// An ASND entry or a raw `asnd` blob yields a single clip; an ABNK bank and an
/// AMSP sound script yield many. A clip with @ref data holds a *complete*, validated
/// audio file (castlemist::audio::classifyAudio). It is playable -- it can be handed
/// straight to `castlemist::snd::play` or `castlemist::snd::probe` -- when @ref status is
/// empty; a whole WAV or FLAC keeps its data but has status "export only: ..." (the player
/// decodes MP1, MP2, MP3 and Ogg Vorbis: castlemist::audio::kPlayerCodecs). A sound the
/// browser cannot play or export (likely encrypted, unsupported, or a bank slot that does
/// not read) is listed too, with empty
/// @ref data and @ref status saying why, so the bank shows every voice it has. These are
/// castlemist::audio::bankEntryStatus's words, the same gw2dat_cli voice-export prints.
/// A playable clip can still fail to decode: the transport says so after its probe.
struct AudioClipCPU {
    std::string codec;         ///< "MP3", "MP2", "MP1", "Ogg Vorbis", "WAV", "FLAC"; empty without data.
    std::vector<uint8_t> data; ///< A complete, self-contained audio file; empty when there is none.
    uint32_t voice_id = 0;     ///< The ABNK slot's voiceId; 0 outside banks.
    uint32_t text_id = 0;      ///< The textId txtv maps to @ref voice_id; 0 when unknown.
    /// Empty when playable; else "export only: ...", "likely encrypted", "unsupported: <why>"
    /// or "unreadable: <why>".
    std::string status;
    std::wstring text;         ///< The spoken line of @ref text_id, when the textbase resolves it.

    bool playable() const { return !data.empty() && status.empty(); }  ///< A codec the player decodes.
    bool exportable() const { return !data.empty(); }                  ///< A whole audio file, playable or not.
};

/// @brief One dialogue line of a cinematic, from the CINP/CSCN timeline.
///
/// Carries a real start *and* end, the way an `.srt` cue does, rather than the
/// single trigger time the game fires it from.
struct SubtitleLine {
    double       time = 0.0;     ///< Shown from, in seconds into the sequence.
    double       end_time = 0.0; ///< ...until here.
    int          sequence = 0;   ///< Which CSCN sequence (i.e. which movie) it belongs to.
    std::wstring text;           ///< The line itself.
};

/// @brief Bink cinematic header facts, read during extraction.
///
/// Read by castlemist's own header parser so the info panel can describe a
/// movie even when the Bink runtime is missing. Mirrors `castlemist::vid::Info`, kept as
/// a plain struct so this header stays free of the Bink SDK.
struct VideoMeta {
    bool        ok = false;   ///< The header parsed.
    std::string fourcc;       ///< "KB2i", "KB2j", "BIKi", ...
    std::string codec;        ///< Human label, e.g. "Bink 2 (KB2j)".
    uint32_t    width = 0;    ///< Pixels.
    uint32_t    height = 0;   ///< Pixels.
    uint32_t    frames = 0;   ///< Frame count.
    uint32_t    fps_num = 0;  ///< Frame rate numerator.
    uint32_t    fps_den = 1;  ///< Frame rate denominator.
    uint32_t    tracks = 0;   ///< Audio track count.
    bool        has_alpha = false; ///< Movie carries an alpha plane.
    double      seconds = 0.0;     ///< Duration, `frames * fps_den / fps_num`.
};

/// @}
