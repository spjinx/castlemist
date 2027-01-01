/// @file
/// @brief The steps a person took on something that is kept as a whole state at each of them: undo and redo.
/// @ingroup ui
///
/// Character Creation's (char_creator.h). A state is small and never changes, so a step is the state after it, and
/// going to any step is going to a state: nothing has to be played back. No Slint and no game file here.

#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::ui::char_editor {

template <class State>
class History {
public:
    /// Steps kept; the oldest go first.
    static constexpr size_t kSteps = 50;

    bool empty() const { return states_.empty(); }
    /// The state on show. Not of an empty history.
    State& now() { return states_[at_]; }
    const State& now() const { return states_[at_]; }
    /// The state @p steps from here: -1 the one before the last step.
    const State& at(int steps) const { return states_[place(steps)]; }

    size_t undos() const { return at_; }
    size_t redos() const { return states_.empty() ? 0 : states_.size() - 1 - at_; }
    /// What going one step from the one @p steps from here takes back (@p redo: does again). "" without one.
    std::string undo_what(int steps = 0) const {
        const size_t p = states_.empty() ? 0 : place(steps);
        return p ? what_[p - 1] : std::string();
    }
    std::string redo_what(int steps = 0) const {
        const size_t p = states_.empty() ? 0 : place(steps);
        return p < what_.size() ? what_[p] : std::string();
    }

    /// The step that going @p steps from here ends with, for "Undone: Chest armor".
    std::string what(int steps) const { return steps < 0 ? undo_what(steps + 1) : redo_what(steps - 1); }

    /// The character is now @p next, by @p what: one step, and what was undone before it is gone. No step when
    /// @p same says that nothing changed. @p held: a slider that is still held; what it does until it is let go
    /// is one step, and none when it ends where it began. True when there is a step more or less, or it grew.
    template <class Same>
    bool edit(State next, const std::string& what, bool held, const Same& same) {
        const bool more = std::exchange(held_, held) && at_ && at_ == what_.size() && what_[at_ - 1] == what;
        if (states_.empty()) {
            states_.push_back(std::move(next));
            return true;
        }
        if (same(next, states_[at_])) {
            states_[at_] = std::move(next);
            held_ = more && held;
            return false;
        }
        if (more && same(next, states_[at_ - 1])) {
            states_.pop_back();
            what_.pop_back();
            states_[--at_] = std::move(next);
            held_ = false;
            return true;
        }
        if (more) {
            states_[at_] = std::move(next);
            return true;
        }
        states_.erase(states_.begin() + static_cast<std::ptrdiff_t>(at_) + 1, states_.end());
        what_.erase(what_.begin() + static_cast<std::ptrdiff_t>(at_), what_.end());
        states_.push_back(std::move(next));
        what_.push_back(what);
        if (what_.size() > kSteps) {
            states_.erase(states_.begin());
            what_.erase(what_.begin());
        }
        at_ = what_.size();
        return true;
    }

    /// The character went to the state @p steps from here.
    void go(int steps) {
        if (!states_.empty()) at_ = place(steps);
        held_ = false;
    }

private:
    size_t place(int steps) const {
        const auto p = static_cast<std::ptrdiff_t>(at_) + steps;
        return static_cast<size_t>(std::clamp<std::ptrdiff_t>(p, 0, static_cast<std::ptrdiff_t>(states_.size()) - 1));
    }
    std::vector<State> states_;       // the first one, then the one after each step
    std::vector<std::string> what_;   // the steps: one less
    size_t at_ = 0;
    bool held_ = false;
};

} // namespace castlemist::ui::char_editor
