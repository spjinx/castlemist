/// @file
/// @brief A few threads that stay between the pictures and take parts of a picture's work.
///
/// Only for work on plain data: Direct3D's context stays with the thread that draws.
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace castlemist::render {

class FrameWorkers {
public:
    FrameWorkers() = default;
    ~FrameWorkers();
    FrameWorkers(const FrameWorkers&) = delete;
    FrameWorkers& operator=(const FrameWorkers&) = delete;

    /// Work that was handed over. wait() does it itself when no thread has begun it, so nothing ever waits for a
    /// thread that is busy elsewhere. Gone or given new work: waited for first.
    class Job {
    public:
        Job() = default;
        Job(Job&&) = default;
        Job& operator=(Job&& o) {
            wait();
            s_ = std::move(o.s_);
            return *this;
        }
        ~Job() { wait(); }
        void wait();

    private:
        friend class FrameWorkers;
        struct State {
            std::function<void()> fn;
            std::atomic<int> at{0};   ///< 0 not begun, 1 running, 2 done
            bool take();
        };
        std::shared_ptr<State> s_;
    };

    /// @p fn must not throw, and what it reads must stay as it is until wait().
    Job post(std::function<void()> fn);
    /// @p fn for 0 to @p n - 1, on this thread and the others.
    void run(size_t n, const std::function<void(size_t)>& fn);
    /// How many can work at once, this thread too.
    static size_t hands();
    /// Off: everything on the calling thread, as a test's measure.
    void set_alone(bool on) { alone_ = on; }

private:
    void begin();
    void work();
    bool alone_ = false, stop_ = false;
    std::vector<std::thread> threads_;
    std::mutex lock_;
    std::condition_variable more_;
    std::deque<std::shared_ptr<Job::State>> todo_;
};

} // namespace castlemist::render
