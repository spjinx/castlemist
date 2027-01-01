/// @file
/// @brief The short tour for people who are new to Castlemist: its steps, when it is
///        offered, how it moves on, and where a step's card goes.
/// @ingroup ui
///
/// Everything here works without a window; src/shell/shell_first_tour.cpp draws it
/// (ui/first_tour.slint). The tour only points and tells: it opens no file, changes no
/// setting and sends nothing.
///
/// The offer comes once, at the first start ever: this user has no saved settings yet, the
/// program was started without a file or a flag, and the run is not a test
/// (tour_may_offer()). It waits until the main window reads nothing and asks nothing. As
/// soon as it was on show, that is saved, so it never comes again. Help > Short tour shows
/// the tour any time.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace castlemist::ui::shell {

// ---- the steps ----

/// What a step's part needs before there is something in it.
enum class TourNeeds { Nothing, Archive, Entry, Export };

/// What the window has now.
struct TourFacts {
    bool archive = false;     ///< a Gw2.dat is open
    bool entry = false;       ///< a file is open in the preview
    bool can_export = false;  ///< that file has an Export button
};

struct TourStep {
    const char* part;    ///< which part of the window, by its name in ui/shell.slint (tour-part)
    const char* title;
    const char* text;    ///< what the part is for
    TourNeeds needs;
    const char* empty;   ///< said instead while the part has nothing in it; null: always @p text
};

/// The one table of the steps, in order.
std::span<const TourStep> first_tour_steps();
/// The words for @p step in a window with @p facts.
const char* tour_text(const TourStep& step, const TourFacts& facts);

// ---- the card's place ----

struct TourBox {
    float x = 0, y = 0, w = 0, h = 0;
    bool operator==(const TourBox&) const = default;
};
struct TourSpot {
    bool framed = false;  ///< the part is on show: @p frame goes around it
    TourBox frame;
    float x = 0, y = 0;   ///< the card
    bool covers = false;  ///< the card lies over the part
};
/// Where the card of @p card_w x @p card_h goes in a window of @p win_w x @p win_h: beside
/// @p part, never over it while there is room beside it. A part that is hidden, or outside
/// the window, gets no frame, and the card goes to the middle.
TourSpot tour_place(const TourBox& part, float win_w, float win_h, float card_w, float card_h);

// ---- the offer and the tour ----

/// Whether this start may bring the offer at all: @p arguments is what follows the program's
/// name on the command line, @p test_run whether a variable for tests is set.
bool tour_may_offer(const std::vector<std::string>& arguments, bool test_run);

/// What the tour needs from outside; the tests and the screenshot tour bring their own.
struct FirstTourHost {
    std::function<uint64_t()> now;       ///< milliseconds, only going up
    std::function<bool()> used_before;   ///< asked once, when the program starts
    std::function<bool()> may_offer;     ///< likewise
    std::function<void()> keep_offered;  ///< saves that the offer was made
};
/// The program's own: the saved settings and tour_may_offer() for this process.
FirstTourHost app_first_tour_host();

/// What the main window is doing.
struct TourScene {
    bool busy = false;    ///< it reads or works on something
    bool asking = false;  ///< a card or another window of the program is open, or it is hidden
};

enum class TourKey { Next, Back, End };

/// UI thread only.
class FirstTour {
public:
    /// Made before anything saves a setting: that is how a first start is told.
    explicit FirstTour(FirstTourHost host);

    struct State {
        bool offer = false;    ///< the small offer is on show
        bool running = false;
        size_t step = 0;       ///< in first_tour_steps(), while running
        bool operator==(const State&) const = default;
    };
    const State& state() const { return state_; }

    /// A few times a second: brings the offer once the window has been quiet for a while,
    /// and takes it away while the window reads or asks.
    void tick(const TourScene& scene);
    void accept();   ///< Show me
    void decline();  ///< No thanks

    void start();    ///< from the first step, also while it runs
    void next();     ///< after the last step it ends
    void back();     ///< stays on the first step
    void end();
    void key(TourKey k);

private:
    void settle();

    FirstTourHost host_;
    State state_;
    bool pending_ = false;  ///< the offer is not answered yet
    bool kept_ = false;     ///< keep_offered was called
    std::optional<uint64_t> quiet_since_, busy_since_;
};

} // namespace castlemist::ui::shell
