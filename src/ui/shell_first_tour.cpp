/// @file
/// @brief The short tour's steps, order and places (castlemist/ui/shell_first_tour.h).
///        No window and no Win32 here: the tests build this file on its own.

#include "castlemist/ui/shell_first_tour.h"

#include <algorithm>

namespace castlemist::ui::shell {
namespace {

constexpr TourStep kSteps[] = {
    {"file", "Open your game",
     "Your Gw2.dat is open: the one big file with the whole game in it. The File menu can open another one.",
     TourNeeds::Archive,
     "Click File, then Open .dat, and pick Gw2.dat in your game folder. It is the one big file with the whole game in it."},
    {"tree", "Pick a kind", "Click a kind, like Models or Maps. Its files show up in the list next to it.", TourNeeds::Archive,
     "Once Gw2.dat is open, you pick a kind of file here, like Models or Maps."},
    {"search", "Find something", "Type a name or a number here. For a chat link, use Decode a chat link in the Tools menu.",
     TourNeeds::Archive, "Once Gw2.dat is open, type a name or a number here to find a file."},
    {"view", "Look at it", "The file you click shows here. Drag to turn a model, scroll to zoom, and press Play to see it move.",
     TourNeeds::Entry, "The file you click will show here, to turn, zoom or play. Until then you see all the windows of Castlemist."},
    {"export", "Save it", "Click Export to save this file. You choose the folder.", TourNeeds::Export,
     "Open a file, and an Export button shows up here. You choose the folder it is saved in."},
    {"tools", "More to explore", "These menus open more windows, sorted by subject. With + you put the ones you like best on the bar below.",
     TourNeeds::Nothing, nullptr},
    {"help", "Get help", "The Help menu has the keyboard shortcuts and this tour. The web address of the full guide is under About Castlemist.",
     TourNeeds::Nothing, nullptr},
};

constexpr uint64_t kQuiet = 2000;     ///< ms without work before the offer comes
constexpr uint64_t kLongWork = 1000;  ///< ms of work after which it goes: a click's short wait does not move it

constexpr float kFrame = 4;     ///< between a part and its frame
constexpr float kEdge = 2;      ///< the frame stays this far inside the window
constexpr float kGap = 12;      ///< between the frame and the card
constexpr float kMargin = 12;   ///< between the card and the window's edge
constexpr float kLeast = 8;     ///< a part smaller than this is not on show

/// The part of @p b inside a window of @p w x @p h, @p inset from its edges.
TourBox inside(const TourBox& b, float w, float h, float inset) {
    const float x0 = std::max(b.x, inset), y0 = std::max(b.y, inset);
    const float x1 = std::min(b.x + b.w, w - inset), y1 = std::min(b.y + b.h, h - inset);
    return {x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
}

bool overlap(const TourBox& a, const TourBox& b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

/// @p at, moved so that @p size fits between the margins of @p whole.
float fit(float at, float size, float whole) { return std::max(kMargin, std::min(at, whole - kMargin - size)); }

} // namespace

std::span<const TourStep> first_tour_steps() { return kSteps; }

const char* tour_text(const TourStep& step, const TourFacts& facts) {
    const bool has = step.needs == TourNeeds::Nothing   ? true
                     : step.needs == TourNeeds::Archive ? facts.archive
                     : step.needs == TourNeeds::Entry   ? facts.entry
                                                        : facts.entry && facts.can_export;
    return has || !step.empty ? step.text : step.empty;
}

TourSpot tour_place(const TourBox& part, float win_w, float win_h, float card_w, float card_h) {
    TourSpot s;
    s.x = std::max(0.0f, (win_w - card_w) / 2);
    s.y = std::max(0.0f, (win_h - card_h) / 2);
    const TourBox seen = inside(part, win_w, win_h, 0);
    if (part.w < kLeast || part.h < kLeast || seen.w < kLeast || seen.h < kLeast) return s;
    s.framed = true;
    s.frame = inside({part.x - kFrame, part.y - kFrame, part.w + 2 * kFrame, part.h + 2 * kFrame}, win_w, win_h, kEdge);
    const TourBox& f = s.frame;
    // Beside the frame, in the middle of its side.
    const float along_x = fit(f.x + f.w / 2 - card_w / 2, card_w, win_w);
    const float along_y = fit(f.y + f.h / 2 - card_h / 2, card_h, win_h);
    const TourBox places[] = {
        {along_x, f.y + f.h + kGap, card_w, card_h},   // below
        {f.x + f.w + kGap, along_y, card_w, card_h},   // right
        {f.x - kGap - card_w, along_y, card_w, card_h},  // left
        {along_x, f.y - kGap - card_h, card_w, card_h},  // above
    };
    for (const TourBox& p : places) {
        if (p.x < kMargin || p.y < kMargin || p.x + p.w > win_w - kMargin || p.y + p.h > win_h - kMargin) continue;
        s.x = p.x;
        s.y = p.y;
        return s;
    }
    s.covers = overlap({s.x, s.y, card_w, card_h}, f);
    return s;
}

bool tour_may_offer(const std::vector<std::string>& arguments, bool test_run) { return arguments.empty() && !test_run; }

FirstTour::FirstTour(FirstTourHost host) : host_(std::move(host)) { pending_ = host_.may_offer() && !host_.used_before(); }

void FirstTour::tick(const TourScene& scene) {
    if (!pending_ || state_.running) return;
    const uint64_t now = host_.now();
    if (scene.asking || scene.busy) quiet_since_.reset();
    else if (!quiet_since_) quiet_since_ = now;
    if (!scene.busy) busy_since_.reset();
    else if (!busy_since_) busy_since_ = now;
    if (state_.offer) {
        state_.offer = !scene.asking && !(busy_since_ && now - *busy_since_ >= kLongWork);
        return;
    }
    if (!quiet_since_ || now - *quiet_since_ < kQuiet) return;
    state_.offer = true;
    if (!kept_) host_.keep_offered();
    kept_ = true;
}

/// The question is answered, or needs no asking any more.
void FirstTour::settle() {
    if (pending_ && !kept_) host_.keep_offered();
    kept_ = kept_ || pending_;
    pending_ = false;
    state_.offer = false;
}

void FirstTour::accept() {
    if (state_.offer) start();
}

void FirstTour::decline() {
    if (state_.offer) settle();
}

void FirstTour::start() {
    settle();
    state_.running = true;
    state_.step = 0;
}

void FirstTour::next() {
    if (!state_.running) return;
    if (state_.step + 1 < first_tour_steps().size()) ++state_.step;
    else end();
}

void FirstTour::back() {
    if (state_.running && state_.step > 0) --state_.step;
}

void FirstTour::end() {
    state_.running = false;
    state_.step = 0;
}

void FirstTour::key(TourKey k) {
    if (k == TourKey::Next) next();
    else if (k == TourKey::Back) back();
    else end();
}

} // namespace castlemist::ui::shell
