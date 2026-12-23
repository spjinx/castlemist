/// @file
/// @brief One background thread that runs only the newest of the jobs handed to it,
///        and tells a running job when a newer one has replaced it.
///
/// The preview extract used to start a detached thread per selection, none of them ever
/// stopped: holding Down through the list started a full read, decompress and parse for
/// every row passed, all competing for the disk and the CPU with the one the user stopped
/// on, and their results were thrown away on arrival (UI2 audit F4). Here a job not yet
/// started is dropped when a newer one comes in, so at most two exist (the running one
/// and the next), and the running one can ask superseded() between its stages and stop.

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace castlemist::ui {

class LatestJobRunner {
public:
    /// What a job is given: whether a newer job (or cancel()) has replaced it.
    class Token {
    public:
        bool superseded() const { return wanted_->load() != id_; }
        uint64_t id() const { return id_; }

    private:
        friend class LatestJobRunner;
        Token(std::shared_ptr<const std::atomic<uint64_t>> wanted, uint64_t id) : wanted_(std::move(wanted)), id_(id) {}
        std::shared_ptr<const std::atomic<uint64_t>> wanted_;
        uint64_t id_;
    };
    using Job = std::function<void(const Token&)>;

    /// Hands over job @p id (ids only grow), replacing a job that has not started yet;
    /// a running one sees itself superseded. The thread starts with the first job.
    void submit(uint64_t id, Job job) {
        std::lock_guard<std::mutex> lock(s_->m);
        s_->wanted->store(id);
        s_->next = std::move(job);
        s_->next_id = id;
        if (!s_->started) {
            s_->started = true;
            // Detached, holding its own reference to the shared state: the thread never
            // has to be joined, at exit or when the runner goes away (it then ends after
            // the job in hand).
            std::thread([s = s_] { s->run(); }).detach();
        }
        s_->cv.notify_one();
    }

    /// No job is wanted any more (job @p id, newer than any submitted, is current): a job
    /// not yet started is dropped and the running one sees itself superseded.
    void cancel(uint64_t id) {
        std::lock_guard<std::mutex> lock(s_->m);
        s_->wanted->store(id);
        s_->next = nullptr;
    }

    /// For the end of the app: nothing more is run, and the job in hand gets up to
    /// @p ms to stop. False when it is still running (static teardown must not follow).
    bool finish(int ms) {
        std::unique_lock<std::mutex> lock(s_->m);
        s_->stop = true;
        s_->wanted->store(UINT64_MAX);
        s_->next = nullptr;
        s_->cv.notify_all();
        return s_->cv.wait_for(lock, std::chrono::milliseconds(ms), [&] { return !s_->started || s_->ended; });
    }

    ~LatestJobRunner() {
        std::lock_guard<std::mutex> lock(s_->m);
        s_->stop = true;
        s_->wanted->store(UINT64_MAX);
        s_->next = nullptr;
        s_->cv.notify_one();
    }

private:
    struct Shared {
        std::mutex m;
        std::condition_variable cv;
        std::shared_ptr<std::atomic<uint64_t>> wanted = std::make_shared<std::atomic<uint64_t>>(0);
        Job next;
        uint64_t next_id = 0;
        bool started = false;
        bool stop = false;
        bool ended = false;   // the thread is past its last job
        void run() {
            for (;;) {
                Job job;
                uint64_t id = 0;
                {
                    std::unique_lock<std::mutex> lock(m);
                    cv.wait(lock, [&] { return stop || next != nullptr; });
                    if (stop) {
                        ended = true;
                        cv.notify_all();
                        return;
                    }
                    job = std::move(next);
                    next = nullptr;
                    id = next_id;
                }
                const Token token(wanted, id);
                if (!token.superseded()) job(token);
            }
        }
    };
    std::shared_ptr<Shared> s_ = std::make_shared<Shared>();
};

} // namespace castlemist::ui
