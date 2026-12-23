/// @file
/// @brief The video player's subtitles: what the search for them found, what the switch
///        shows, and which line is on screen. No window in here, so it is tested alone.

#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <utility>

#include "castlemist/extract/movie_subtitles.h"

namespace castlemist::ui {

/// The subtitles switch, as both windows show it.
struct SubtitleSwitch {
    bool enabled = false;
    bool checked = false;
    std::wstring note;  ///< why it is off, or that some lines are missing; "" = nothing to say
};

class VideoSubtitles {
public:
    enum class Search {
        None,       ///< no video is open
        Running,
        LooseFile,  ///< not an archive entry: nothing says which scene plays it
        NoIndex,    ///< the scenes are listed by the index, and none is open
        Failed,     ///< the archive did not read
        Done,
    };

    /// Another video, or none: the lines go and results still on their way are refused.
    void reset() {
        generation_ = next_generation();
        search_ = Search::None;
        found_ = {};
    }
    /// A search for the video now open starts; its result comes back with the id returned.
    uint64_t begin() {
        reset();
        search_ = Search::Running;
        return generation_;
    }
    /// The search cannot run, for this reason.
    void decline(Search why) {
        reset();
        search_ = why;
    }
    /// Takes a result if it is for the video still open; false (nothing changed) if not.
    bool settle(uint64_t generation, extract::MovieSubtitles&& found) {
        if (generation != generation_ || search_ != Search::Running) return false;
        search_ = found.complete ? Search::Done : Search::Failed;
        found_ = std::move(found);
        return true;
    }

    /// What the user asked for; it stays from one video to the next.
    void want(bool on) { wanted_ = on; }

    SubtitleSwitch view() const {
        SubtitleSwitch s;
        if (search_ == Search::Done && !found_.lines.empty()) {
            s.enabled = true;
            s.checked = wanted_;
            if (found_.locked) s.note = L"Some lines are locked";
            else if (found_.missing) s.note = L"Some lines have no text";
            return s;
        }
        switch (search_) {
        case Search::None: break;
        case Search::Running: s.note = L"Finding subtitles..."; break;
        case Search::LooseFile: s.note = L"No subtitles for a loose file"; break;
        case Search::NoIndex: s.note = L"Subtitles need the index"; break;
        case Search::Failed: s.note = L"Subtitles did not load"; break;
        case Search::Done:
            s.note = found_.locked    ? L"Subtitles locked: no text key"
                     : found_.missing ? L"Subtitle text not found"
                                      : L"No subtitles";
            break;
        }
        return s;
    }

    /// The text to draw at @p seconds of the video; "" for none or when switched off.
    std::wstring text_at(double seconds) const {
        if (!view().checked) return {};
        const int i = extract::subtitle_at(found_.lines, seconds);
        return i < 0 ? std::wstring() : found_.lines[static_cast<size_t>(i)].text;
    }

    const extract::MovieSubtitles& found() const { return found_; }
    uint64_t generation() const { return generation_; }

private:
    /// Ids only grow, over every player of the process: the search worker keeps the newest.
    static uint64_t next_generation() {
        static std::atomic<uint64_t> last{0};
        return ++last;
    }

    Search search_ = Search::None;
    extract::MovieSubtitles found_;
    uint64_t generation_ = 0;
    bool wanted_ = true;
};

} // namespace castlemist::ui
