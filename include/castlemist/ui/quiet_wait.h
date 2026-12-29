/// @file
/// @brief When a list on show may move its rows by itself.
/// @ingroup ui
///
/// New names make an open search find more rows and put others elsewhere in a list sorted
/// by name. Rows that move while someone reads, scrolls or aims at one are a nuisance, so
/// the list is made again only after a rest: nothing scrolled, picked or pointed at, and no
/// more names arriving. With the pointer on the window the rest is longer.

#pragma once

#include <cstdint>

namespace castlemist::ui {

class QuietWait {
public:
    /// What must stand still.
    struct State {
        float scroll = 0;
        int row = -1;             ///< the picked row
        long x = 0, y = 0;        ///< the pointer; 0, 0 when it is elsewhere
        bool over = false;        ///< the pointer is on the window
        bool busy = false;        ///< a list is on its way, or a search is being typed
        uint64_t arrivals = 0;    ///< how often names arrived
        bool operator==(const State&) const = default;
    };
    static constexpr uint64_t kRestMs = 1500;
    static constexpr uint64_t kRestUnderPointerMs = 4000;

    /// Asked again and again, at time @p now (ms): true once @p s stood still long enough.
    bool rested(const State& s, uint64_t now) {
        if (since_ == 0 || s.busy || !(s == last_)) {
            last_ = s;
            since_ = now ? now : 1;
            return false;
        }
        return now - since_ >= (s.over ? kRestUnderPointerMs : kRestMs);
    }
    void reset() { since_ = 0; }

private:
    State last_;
    uint64_t since_ = 0;   ///< 0: not asked yet
};

} // namespace castlemist::ui
