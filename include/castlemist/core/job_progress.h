/// @file
/// @brief How far a long job is, for the window that shows it: which step it is on, a count where
///        the step has one, the time passed and whether it was cancelled.
/// @ingroup core
///
/// The job's thread reports; the window's thread reads. A count is only given where the work
/// counts something real (files, animations). A step without one has no percentage.

#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <mutex>
#include <string>

namespace castlemist::core {

class JobProgress {
public:
    struct State {
        int step = 0, steps = 0;          ///< 1-based; steps 0 = not known
        std::string text;                 ///< what the step does ("Saving the models")
        size_t done = 0, total = 0;       ///< total 0 = this step counts nothing
        std::string unit;                 ///< what is counted ("animations")
    };

    /// @p cancel: the flag the job already looks at, or null for one of its own. It must outlive this.
    explicit JobProgress(std::atomic<bool>* cancel = nullptr) : cancel_(cancel ? cancel : &own_cancel_) {}
    JobProgress(const JobProgress&) = delete;
    JobProgress& operator=(const JobProgress&) = delete;

    /// How many steps come after the one on show (all of them, before the first).
    void plan(int steps);
    /// The next step starts. It has no count until count() gives one.
    void next(std::string text);
    /// The last planned step starts, also when steps before it were not needed.
    void last(std::string text);
    void count(size_t done, size_t total, std::string unit = {});
    /// One more of what the step counts.
    void add_done();
    State state() const;

    double seconds() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count(); }

    void cancel() { cancel_->store(true); }
    bool cancelled() const { return cancel_->load(); }
    const std::atomic<bool>* cancel_flag() const { return cancel_; }

    /// The job is over: the window stops showing it.
    void finish() { finished_ = true; }
    bool finished() const { return finished_; }

private:
    mutable std::mutex m_;
    State s_;
    std::atomic<bool> own_cancel_{false}, finished_{false};
    std::atomic<bool>* cancel_;
    const std::chrono::steady_clock::time_point start_ = std::chrono::steady_clock::now();
};

/// "2 of 5: Saving the models (31 of 120)"; one step alone has no number.
std::string job_step_text(const JobProgress::State& s);
/// done / total in 0..1, or -1 when the step counts nothing (a moving bar).
float job_fraction(const JobProgress::State& s);
/// "0:07", "12:30", "1:02:03".
std::string job_time_text(double seconds);

} // namespace castlemist::core
