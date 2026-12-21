/// @file
/// @brief The audio transport (clip selection, info, seek bar) and the strs table.

#include "detail/app_state.h"

#include "castlemist/core/text.h"

#include <algorithm>
#include <cwchar>
#include <cstdio>

#include "castlemist/format/strs_view.h"
#include "castlemist/format/strs_keys.h"
#include "castlemist/native/gw2_audio.hpp"

namespace castlemist::ui {

ExtractedEntry& active_audio_entry() {
    if (g_app->has_loaded_entry && g_app->current_entry().kind == PreviewKind::Content && g_app->content_sub_loaded)
        return g_app->content_sub;
    return g_app->current_entry();
}

bool audio_seek_to(double target) {
    // Scrubbing before pressing Play: load the selected clip first, so the bar acts as
    // "start here" rather than doing nothing. A clip only stopped (the transport's Stop)
    // is still loaded and resumes; one whose entry or sound was replaced is not.
    if (castlemist::snd::duration_seconds() <= 0) {
        const auto& clips = active_audio_entry().audio_clips;
        const int sel = audio_selected_index();
        if (sel >= 0 && sel < static_cast<int>(clips.size()))
            castlemist::snd::play(clips[sel].data.data(), clips[sel].data.size());
    }
    return castlemist::snd::seek(target);
}

int audio_selected_index() {
    if (active_audio_entry().audio_clips.size() <= 1) return 0;
    int s = static_cast<int>(SendMessageW(g_app->hwnd_audio_combo, CB_GETCURSEL, 0, 0));
    return s < 0 ? 0 : s;
}

// Fill the strs table with one row per string record. `base` is the file's
// baseTextId (from the txtm-derived textbase map, -1 when unknown) so each row can
// show its real global textId; packed records are RC4-decrypted when their key is
// loaded, otherwise flagged. Returns the row count.
size_t populate_strs_table(const std::vector<uint8_t>& bytes, long long base) {
    HWND lv = g_app->hwnd_strs_list;
    SendMessageW(lv, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(lv);
    // castlemist::skeys::records also decrypts; it falls back to plain framing without keys.
    std::vector<castlemist::strs::Record> recs = castlemist::skeys::records(bytes.data(), bytes.size(), base);
    for (const auto& r : recs) {
        wchar_t num[16], tid[24], enc[64], len[16];
        swprintf(num, 16, L"%u", r.index);
        if (r.textId >= 0) swprintf(tid, 24, L"%lld", r.textId); else wcscpy(tid, L"—");
        if (!r.packed) {
            wcscpy(enc, L"raw UTF-16");
        } else if (r.locked) {
            swprintf(enc, 64, L"packed rb=%u \x1F513 no key", r.rangeBits);
        } else {
            swprintf(enc, 64, L"packed rb=%u decrypted", r.rangeBits);
        }
        swprintf(len, 16, L"%u", r.recLen);
        // Collapse newlines so multi-line strings stay on one row.
        std::wstring text = r.text;
        for (auto& ch : text) if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
        if (r.locked) text = L"(encrypted — RC4 key not captured)";
        lv_add_row(lv, static_cast<LPARAM>(r.index), num, tid, enc, len, text.c_str());
    }
    SendMessageW(lv, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(lv, nullptr, TRUE);
    return recs.size();
}

// "m:ss" for a duration in seconds (negative/NaN -> 0:00).

// Why a clip is not played, from its status (castlemist::audio::bankEntryStatus's words,
// the same gw2dat_cli voice-export prints).
enum class Unplayable { None, ExportOnly, Encrypted, Unsupported, Unreadable };
static Unplayable unplayable(const AudioClipCPU& c) {
    if (c.playable()) return Unplayable::None;
    if (c.status.rfind("export only", 0) == 0) return Unplayable::ExportOnly;
    if (c.status == castlemist::audio::kLikelyEncrypted) return Unplayable::Encrypted;
    if (c.status.rfind("unsupported", 0) == 0) return Unplayable::Unsupported;
    return Unplayable::Unreadable;
}

// The sound selector's rows: "Sound i / n", or for a voice bank the slot's voiceId and,
// when it cannot be played, why.
void fill_audio_combo(const std::vector<AudioClipCPU>& clips) {
    SendMessageW(g_app->hwnd_audio_combo, CB_RESETCONTENT, 0, 0);
    if (clips.size() <= 1) return;
    for (size_t i = 0; i < clips.size(); ++i) {
        const AudioClipCPU& c = clips[i];
        const Unplayable u = unplayable(c);
        const wchar_t* why = u == Unplayable::None ? L""
                           : u == Unplayable::ExportOnly ? L"  (export only)"
                           : u == Unplayable::Encrypted ? L"  (likely encrypted)"
                           : u == Unplayable::Unsupported ? L"  (unsupported)" : L"  (unreadable)";
        wchar_t item[96];
        if (c.voice_id)
            swprintf(item, 96, L"%zu / %zu  voice %u%ls", i + 1, clips.size(), c.voice_id, why);
        else
            swprintf(item, 96, L"Sound %zu / %zu%ls", i + 1, clips.size(), why);
        SendMessageW(g_app->hwnd_audio_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item));
    }
    SendMessageW(g_app->hwnd_audio_combo, CB_SETCURSEL, 0, 0);
}

// A bank clip's voice rows: its voiceId, the txtv textId and the spoken line when known.
static std::wstring voice_lines(const AudioClipCPU& c) {
    if (!c.voice_id) return {};
    std::wstring s = L"Voice ID     " + std::to_wstring(c.voice_id) + L"\r\n";
    if (c.text_id) s += L"Text ID      " + std::to_wstring(c.text_id) + L"  (txtv)\r\n";
    if (!c.text.empty()) {
        std::wstring one = c.text;
        for (auto& ch : one) if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
        s += L"Line         “" + one + L"”\r\n";
    }
    return s;
}

static const wchar_t kRule[] = L"────────────────────────────────\r\n";

// Play and the seek bar act on the selected sound; Stop stays, for one still playing.
static void set_audio_transport_enabled(bool on) {
    if (g_app->hwnd_audio_play) EnableWindow(g_app->hwnd_audio_play, on ? TRUE : FALSE);
    if (g_app->hwnd_audio_seek) EnableWindow(g_app->hwnd_audio_seek, on ? TRUE : FALSE);
}

void update_audio_info(int sel) {
    const auto& clips = active_audio_entry().audio_clips;
    if (sel < 0 || sel >= static_cast<int>(clips.size())) {
        g_app->audio_sel_info = castlemist::snd::ClipInfo{};
        return;
    }
    const auto& c = clips[sel];
    size_t locked = 0;
    for (const auto& k : clips) if (!k.playable()) ++locked;

    // A sound the browser does not play: say why instead of "could not decode", and grey out
    // the transport, which would do nothing.
    if (!c.playable()) {
        g_app->audio_sel_info = castlemist::snd::ClipInfo{};
        set_audio_transport_enabled(false);
        const Unplayable u = unplayable(c);
        const std::wstring codec(c.codec.begin(), c.codec.end());
        std::wstring s = u == Unplayable::ExportOnly ? L"Audio — " + codec + L", export only\r\n"
                       : u == Unplayable::Encrypted ? L"Audio — likely encrypted\r\n"
                       : u == Unplayable::Unsupported ? L"Audio — unsupported\r\n" : L"Audio — unreadable\r\n";
        s += kRule;
        s += L"Sound        " + std::to_wstring(sel + 1) + L" of " + std::to_wstring(clips.size()) + L"\r\n";
        if (u == Unplayable::ExportOnly) s += L"Encoded size " + std::to_wstring(c.data.size()) + L" bytes\r\n";
        s += voice_lines(c);
        const std::wstring why(c.status.begin(), c.status.end());
        const size_t colon = why.find(L": ");
        const std::wstring detail = colon == std::wstring::npos ? why : why.substr(colon + 2);
        if (u == Unplayable::ExportOnly)
            s += L"\r\nThis is a whole " + codec + L" file, but the player decodes only\r\n" +
                 castlemist::core::from_ascii(castlemist::audio::kPlayerCodecs) +
                 L", so it is not played here.\r\ngw2dat_cli voice-export writes it.";
        else if (u == Unplayable::Encrypted)
            s += L"\r\nThis sound's audio data holds no audio stream and its bytes look\r\n"
                 L"random, which is what encrypted (or compressed) data looks like.\r\n"
                 L"It cannot be played or exported here.";
        else if (u == Unplayable::Unsupported)
            s += L"\r\nThis sound's audio data is not a whole audio file of a known kind\r\n(" +
                 detail + L"), so it is not played or exported here.";
        else
            s += L"\r\nThis bank slot does not hold a readable sound (" + detail + L").";
        if (clips.size() > 1)
            s += L"\r\n\r\nThis bank: " + std::to_wstring(clips.size() - locked) + L" playable, " +
                 std::to_wstring(locked) + L" not playable.";
        SetWindowTextW(g_app->hwnd_text_preview, s.c_str());
        return;
    }

    castlemist::snd::ClipInfo info = castlemist::snd::probe(c.data.data(), c.data.size());
    g_app->audio_sel_info = info;   // drives the seek bar's total time
    set_audio_transport_enabled(info.ok);

    wchar_t buf[900];
    if (info.ok) {
        // Average bitrate of the encoded stream (file bytes over decoded duration).
        double kbps = (info.seconds > 0) ? (double)c.data.size() * 8.0 / info.seconds / 1000.0 : 0.0;
        unsigned long long frames =
            (unsigned long long)(info.seconds * info.sampleRate + 0.5);
        swprintf(buf, 900,
                 L"Audio — %hs%ls\r\n"
                 L"────────────────────────────────\r\n"
                 L"Sound        %d of %zu\r\n"
                 L"Duration     %.2f s   (%ls)\r\n"
                 L"Sample rate  %u Hz\r\n"
                 L"Channels     %u  (%ls)\r\n"
                 L"Bit depth    16-bit PCM (decoded)\r\n"
                 L"Samples      %llu frames\r\n"
                 L"Bitrate      ~%.0f kbps\r\n"
                 L"Encoded size %zu bytes\r\n",
                 c.codec.c_str(), clips.size() > 1 ? L"  (bank)" : L"",
                 sel + 1, clips.size(),
                 info.seconds, castlemist::core::format_mmss(info.seconds).c_str(),
                 info.sampleRate,
                 info.channels, castlemist::core::channel_layout_name(info.channels),
                 frames, kbps, c.data.size());
    } else {
        swprintf(buf, 900,
                 L"Audio — %hs, decode failed\r\n────────────────────────────────\r\n"
                 L"Sound        %d of %zu\r\n"
                 L"Encoded size %zu bytes\r\n",
                 c.codec.c_str(), sel + 1, clips.size(), c.data.size());
    }
    std::wstring s = buf;
    s += voice_lines(c);
    if (locked)
        s += L"Bank         " + std::to_wstring(clips.size() - locked) + L" playable, " +
             std::to_wstring(locked) + L" not playable\r\n";
    s += kRule;
    // A whole, valid stream the decoder still refuses (R46b found two real standalone MP3s):
    // its own diagnostic, distinct from the kinds the browser does not try to play.
    s += info.ok ? L"Press  ▶ Play  to listen; drag the bar to seek."
                 : L"\r\nThis is a whole " + std::wstring(c.codec.begin(), c.codec.end()) +
                       L" stream, but the player could not decode it.";
    SetWindowTextW(g_app->hwnd_text_preview, s.c_str());
}

// Reflect the live playback head onto the seek trackbar + "pos / dur" label.
// When `reset`, force the bar back to 0 (a fresh sound / stop).
void update_audio_seek_ui(bool reset) {
    // Total time comes from the SELECTED clip's probe (always current), falling back
    // to the loaded player's clip. That way picking another sound in a bank shows its
    // duration right away, without having to press Play first.
    double dur = g_app->audio_sel_info.ok ? g_app->audio_sel_info.seconds
                                          : castlemist::snd::duration_seconds();
    double pos = reset ? 0.0 : castlemist::snd::position_seconds();
    if (!g_app->audio_seek_dragging) {
        int permille = (dur > 0) ? static_cast<int>(pos / dur * kAudioSeekMax + 0.5) : 0;
        if (permille < 0) permille = 0; else if (permille > kAudioSeekMax) permille = kAudioSeekMax;
        SendMessageW(g_app->hwnd_audio_seek, TBM_SETPOS, TRUE, permille);
    }
    std::wstring t = castlemist::core::format_mmss(pos) + L" / " + castlemist::core::format_mmss(dur);
    SetWindowTextW(g_app->hwnd_audio_time, t.c_str());
}


} // namespace castlemist::ui
