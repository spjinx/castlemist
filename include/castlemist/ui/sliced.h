/// @file
/// @brief Long work on the window's thread, done a few milliseconds at a time.
///
/// The name searches read what only the window's thread may read (the archive's tables, the
/// content map, the names, the list's own rows), so they stay on it. A Sliced is such work
/// written as one function, a coroutine, that offers to stop with `co_await Sliced::Pause{}`:
/// run_for() goes on until its time is up, and the window answers in between.
///
/// What the work points into may change between two slices. Its owner compares a number that
/// every such change moves (names_epoch(), shell_bridge.h) and drops the work instead of
/// going on with it. No lock may be held at a Pause.

#pragma once

#include <chrono>
#include <coroutine>
#include <exception>
#include <utility>

namespace castlemist::ui {

class [[nodiscard]] Sliced {
public:
    using Clock = std::chrono::steady_clock;
    /// A place where the work may stop, once its slice is over.
    struct Pause {};

    struct promise_type {
        Clock::time_point until = Clock::time_point::max();
        std::exception_ptr error;

        Sliced get_return_object() { return Sliced(std::coroutine_handle<promise_type>::from_promise(*this)); }
        std::suspend_always initial_suspend() noexcept { return {}; }
        std::suspend_always final_suspend() noexcept { return {}; }
        void return_void() {}
        void unhandled_exception() { error = std::current_exception(); }

        auto await_transform(Pause) {
            struct Stop {
                bool over;
                bool await_ready() const noexcept { return !over; }
                void await_suspend(std::coroutine_handle<>) const noexcept {}
                void await_resume() const noexcept {}
            };
            return Stop{until != Clock::time_point::max() && Clock::now() >= until};
        }
        /// Another piece of work, done within the same slices.
        auto await_transform(Sliced&& part) {
            struct Part {
                Sliced part;
                std::coroutine_handle<promise_type> whole;
                bool await_ready() {
                    // Runs the part to its end, or to the end of this slice.
                    return !part.run_until(whole.promise().until);
                }
                void await_suspend(std::coroutine_handle<>) { whole.promise().part = &part; }
                void await_resume() const noexcept {}
            };
            return Part{std::move(part), std::coroutine_handle<promise_type>::from_promise(*this)};
        }
        Sliced* part = nullptr;   // the piece under way: it goes on before this does
    };

    Sliced() = default;
    Sliced(Sliced&& o) noexcept : work_(std::exchange(o.work_, {})) {}
    Sliced& operator=(Sliced&& o) noexcept {
        if (this != &o) {
            if (work_) work_.destroy();
            work_ = std::exchange(o.work_, {});
        }
        return *this;
    }
    ~Sliced() {
        if (work_) work_.destroy();
    }

    /// Goes on for about @p slice. True while there is more to do. What the work throws
    /// comes out here, and ends it.
    bool run_for(std::chrono::milliseconds slice) { return run_until(Clock::now() + slice); }
    /// All of it, now.
    void finish() { run_until(Clock::time_point::max()); }

private:
    explicit Sliced(std::coroutine_handle<promise_type> h) : work_(h) {}

    bool run_until(Clock::time_point until) {
        if (!work_ || work_.done()) return false;
        promise_type& p = work_.promise();
        p.until = until;
        if (p.part) {
            try {
                if (p.part->run_until(until)) return true;
            } catch (...) {   // the whole ends with its part
                std::exchange(work_, {}).destroy();
                throw;
            }
            p.part = nullptr;
        }
        work_.resume();
        if (!work_.done()) return true;
        if (p.error) std::rethrow_exception(std::exchange(p.error, nullptr));
        return false;
    }

    std::coroutine_handle<promise_type> work_;
};

} // namespace castlemist::ui
