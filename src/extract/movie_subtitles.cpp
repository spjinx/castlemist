/// @file
/// @brief A movie's subtitles (castlemist/extract/movie_subtitles.h).

#include "castlemist/extract/movie_subtitles.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <tuple>
#include <unordered_map>
#include <utility>

#include "castlemist/core/bytes.h"
#include "castlemist/format/strs_keys.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "internal.h"

namespace castlemist::extract {
namespace {

constexpr double kEps = 1e-4;

bool names_any(const std::vector<uint8_t>& blob, const std::vector<uint32_t>& fileIds) {
    for (uint32_t id : fileIds) {
        uint8_t pat[4];
        if (core::encode_fileref(id, pat) && std::search(blob.begin(), blob.end(), pat, pat + 4) != blob.end()) return true;
    }
    return false;
}

/// A cinematic's own text without the "((" and "))" some of its lines are written in.
std::wstring without_marks(const std::wstring& s) {
    if (s.size() > 4 && s.compare(0, 2, L"((") == 0 && s.compare(s.size() - 2, 2, L"))") == 0)
        return s.substr(2, s.size() - 4);
    return s;
}

/// The words of a line: the string its voice names, in the loaded tables' language, then
/// the text the cinematic itself carries.
class TextSource {
public:
    TextSource(std::string datPath, Gw2Dat& dat) : path_(std::move(datPath)), dat_(dat) {}

    SubtitleText operator()(const CinematicText& t) {
        SubtitleText s = from_strings(t.voiceId);
        if (s.state == SubtitleText::State::Readable) return s;
        const CinematicText::Entry* pick = nullptr;
        for (const auto& e : t.entries)
            if (!e.text.empty() && (!pick || (e.language == 0 && pick->language != 0))) pick = &e;
        if (pick) return {SubtitleText::State::Readable, without_marks(pick->text)};
        return s;
    }

private:
    SubtitleText from_strings(uint32_t voiceId) {
        SubtitleText out;
        if (!voiceId || !skeys::textbase_ready(tables_)) return out;
        const uint32_t textId = voice_text_id(path_, voiceId, [this]() -> Gw2Dat* { return &dat_; });
        if (!textId) return out;
        const skeys::TextLocation at = skeys::locate_textid(tables_, textId);
        if (!at.file_id || at.base < 0) return out;
        const uint32_t index = static_cast<uint32_t>(textId - at.base);
        out.text = resolve_textid_string(tables_, dat_, textId, strs_);
        if (!out.text.empty()) {
            out.state = SubtitleText::State::Readable;
            return out;
        }
        const std::vector<uint8_t>& b = strs_[at.file_id];
        const auto records = strs::records(b.data(), b.size());
        if (index < records.size() && records[index].locked) out.state = SubtitleText::State::Locked;
        return out;
    }

    std::string path_;
    Gw2Dat& dat_;
    skeys::Snapshot tables_ = skeys::snapshot();
    std::unordered_map<uint32_t, std::vector<uint8_t>> strs_;
};

} // namespace

double subtitle_hold(size_t chars) { return std::max(6.0, 2.0 + static_cast<double>(chars) / 10.0); }

namespace {

struct Window {
    double from = 0.0, to = 0.0;
    bool ends = false;  ///< a flag key switches it off
};

/// When a group's flag keys have it switched on, in time order.
std::vector<Window> shown_windows(const CinematicGroupView& group) {
    std::vector<CinematicFlagKey> flags;
    for (const CinematicTrackView& t : group.track)
        for (const CinematicFlagKey& k : t.flagKey)
            if (std::isfinite(k.time)) flags.push_back(k);
    std::stable_sort(flags.begin(), flags.end(), [](const auto& a, const auto& b) { return a.time < b.time; });
    std::vector<Window> out;
    bool on = false;
    for (const CinematicFlagKey& k : flags) {
        const bool now = k.value >= 0.5f;
        if (now && !on) out.push_back({k.time, std::numeric_limits<double>::infinity(), false});
        if (!now && on) {
            out.back().to = k.time;
            out.back().ends = true;
        }
        on = now;
    }
    std::erase_if(out, [](const Window& w) { return w.to <= w.from; });
    return out;
}

size_t longest_text(const CinematicText& t) {
    size_t n = 0;
    for (const auto& e : t.entries) n = std::max(n, e.text.size());
    return n;
}

} // namespace

std::vector<MovieCue> movie_cues(const CinematicView& view, int sequence) {
    if (sequence < 0 || static_cast<size_t>(sequence) >= view.sequence.size()) return {};
    std::unordered_map<uint64_t, int> by_name;
    for (size_t i = 0; i < view.text.size(); ++i)
        if (view.text[i].name) by_name.emplace(view.text[i].name, static_cast<int>(i));

    struct Piece {
        MovieCue cue;
        bool ends;  // switched off by the scene, not merely followed by another line
    };
    std::vector<Piece> pieces;
    for (const CinematicGroupView& group : view.sequence[static_cast<size_t>(sequence)].trackGroup) {
        std::vector<std::pair<double, int>> loads;
        std::vector<double> clears;   // a trigger that names nothing takes the line away
        for (const CinematicTrackView& track : group.track)
            for (const CinematicTrigger& k : track.triggerKey) {
                const auto it = by_name.find(k.token1);
                if (!(k.time >= 0.0f) || !std::isfinite(k.time)) continue;
                if (it != by_name.end()) loads.emplace_back(k.time, it->second);
                else if (!k.token1) clears.push_back(k.time);
            }
        if (loads.empty()) continue;
        std::stable_sort(loads.begin(), loads.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        std::vector<Window> windows = shown_windows(group);
        // No usable flag: each line shows from the moment it is loaded.
        if (windows.empty()) windows.push_back({loads.front().first, std::numeric_limits<double>::infinity(), false});
        for (const Window& w : windows) {
            // The last line loaded when it switches on, then each one loaded while it is on.
            size_t load = 0;
            while (load + 1 < loads.size() && loads[load + 1].first <= w.from + kEps) ++load;
            // A line loaded later starts then, unless it is the only one of a window the
            // scene also ends: there the flag alone says when it shows.
            const bool only = w.ends && (load + 1 >= loads.size() || loads[load + 1].first >= w.to - kEps);
            for (double at = only ? w.from : std::max(w.from, loads[load].first); load < loads.size(); ++load) {
                const bool more = load + 1 < loads.size() && loads[load + 1].first < w.to - kEps;
                const double to = more ? loads[load + 1].first : w.to;
                double end = to;
                for (double c : clears)
                    if (c > at + kEps && c < end) end = c;
                if (end > at) pieces.push_back({{at, end, loads[load].second}, !more && w.ends});
                if (!more) break;
                at = to;
            }
        }
    }
    std::stable_sort(pieces.begin(), pieces.end(), [](const Piece& a, const Piece& b) { return a.cue.from < b.cue.from; });
    std::vector<MovieCue> out;
    for (size_t i = 0; i < pieces.size(); ++i) {
        MovieCue c = pieces[i].cue;
        if (!pieces[i].ends) {
            c.to = std::min(c.to, c.from + subtitle_hold(longest_text(view.text[static_cast<size_t>(c.text)])));
            // A line of another group takes over too.
            for (size_t j = i + 1; j < pieces.size(); ++j)
                if (pieces[j].cue.from > c.from) {
                    c.to = std::min(c.to, pieces[j].cue.from);
                    break;
                }
        }
        out.push_back(c);
    }
    return out;
}

std::vector<MovieUse> movie_uses(const CinematicView& view, const std::vector<uint32_t>& fileIds) {
    std::vector<MovieUse> out;
    for (size_t i = 0; i < view.sequence.size(); ++i)
        for (const CinematicGroupView& g : view.sequence[i].trackGroup) {
            const bool names = std::any_of(g.prop.begin(), g.prop.end(), [&](const CinematicProperty& p) {
                return p.fileId && std::find(fileIds.begin(), fileIds.end(), p.fileId) != fileIds.end();
            });
            if (!names) continue;
            MovieUse use{static_cast<int>(i), 0.0, std::numeric_limits<double>::infinity()};
            if (const std::vector<Window> w = shown_windows(g); !w.empty()) {
                use.from = std::max(0.0, w.front().from);
                use.to = w.front().to;
            }
            out.push_back(use);
            break;
        }
    return out;
}

MovieSubtitles movie_subtitles(const CinematicView& view, const MovieUse& use,
                               const std::function<SubtitleText(const CinematicText&)>& text) {
    MovieSubtitles out;
    std::map<int, SubtitleText> asked;
    for (const MovieCue& c : movie_cues(view, use.sequence)) {
        const double from = std::max(c.from, use.from), to = std::min(c.to, use.to);
        if (to - from <= kEps) continue;
        auto [it, first] = asked.try_emplace(c.text);
        if (first && text) it->second = text(view.text[static_cast<size_t>(c.text)]);
        const SubtitleText& t = it->second;
        if (t.state == SubtitleText::State::Locked) ++out.locked;
        else if (t.state == SubtitleText::State::Missing || t.text.empty()) ++out.missing;
        else out.lines.push_back(SubtitleLine{from - use.from, to - use.from, use.sequence, t.text});
    }
    return out;
}

namespace {

void read_scene(const std::vector<uint8_t>& bytes, uint32_t base, const std::vector<uint32_t>& fileIds, int sequence,
                TextSource& text, MovieSubtitles& best, bool& found) {
    const CinematicView view = read_cinematic(bytes);
    for (const MovieUse& use : movie_uses(view, fileIds)) {
        if (sequence >= 0 && use.sequence != sequence) continue;
        MovieSubtitles m = movie_subtitles(view, use, std::ref(text));
        m.cinp = base;
        const auto score = [](const MovieSubtitles& s) { return std::make_tuple(s.lines.size(), s.locked, s.missing); };
        if (!found || score(m) > score(best)) best = std::move(m);
        found = true;
    }
}

} // namespace

MovieSubtitles find_movie_subtitles(const std::string& datPath, const std::vector<uint32_t>& cinpBases,
                                    const std::vector<uint32_t>& fileIds, const std::function<bool()>& stop) {
    MovieSubtitles best;
    if (cinpBases.empty() || fileIds.empty()) return best;
    Gw2Dat dat;
    try {
        load_dat_file(dat, datPath);
    } catch (const std::exception&) {
        best.complete = false;
        return best;
    }
    TextSource text(datPath, dat);
    bool found = false;
    for (uint32_t base : cinpBases) {
        if (stop && stop()) {
            best.complete = false;
            return best;
        }
        if (!base || base - 1 >= dat.mft_data_list.size()) continue;
        std::vector<uint8_t> bytes;
        try {
            const MftData& e = dat.mft_data_list[base - 1];
            bytes = cmp::decode_entry(read_entry_bytes(datPath, e), e.compression_flag != 0);
        } catch (const std::exception&) {
            continue;
        }
        // The byte search is cheap: most scenes are not parsed.
        if (names_any(bytes, fileIds)) read_scene(bytes, base, fileIds, -1, text, best, found);
    }
    return best;
}

MovieSubtitles scene_movie_subtitles(const std::string& datPath, const std::vector<uint8_t>& cinp,
                                     const std::vector<uint32_t>& fileIds, int sequence) {
    MovieSubtitles best;
    Gw2Dat dat;
    try {
        load_dat_file(dat, datPath);
    } catch (const std::exception&) {
        best.complete = false;
        return best;
    }
    TextSource text(datPath, dat);
    bool found = false;
    read_scene(cinp, 0, fileIds, sequence, text, best, found);
    return best;
}

int subtitle_at(const std::vector<SubtitleLine>& lines, double seconds) {
    int found = -1;
    for (size_t i = 0; i < lines.size() && lines[i].time <= seconds + 1e-3; ++i)
        if (seconds < lines[i].end_time) found = static_cast<int>(i);
    return found;
}

} // namespace castlemist::extract
