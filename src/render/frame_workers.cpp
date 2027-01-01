#include "frame_workers.h"

#include <algorithm>

namespace castlemist::render {

bool FrameWorkers::Job::State::take() {
    int none = 0;
    if (!at.compare_exchange_strong(none, 1)) return false;
    fn();
    fn = nullptr;
    at.store(2);
    at.notify_all();
    return true;
}

void FrameWorkers::Job::wait() {
    if (!s_) return;
    if (!s_->take())
        while (s_->at.load() != 2) s_->at.wait(1);
    s_.reset();
}

size_t FrameWorkers::hands() {
    static const size_t n = std::clamp<size_t>(std::thread::hardware_concurrency() / 2, 1, 6);
    return n;
}

FrameWorkers::~FrameWorkers() {
    {
        const std::lock_guard<std::mutex> l(lock_);
        stop_ = true;
    }
    more_.notify_all();
    for (std::thread& t : threads_) t.join();
}

void FrameWorkers::begin() {
    if (!threads_.empty()) return;
    for (size_t i = 1; i < hands(); ++i) threads_.emplace_back([this] { work(); });
}

void FrameWorkers::work() {
    for (;;) {
        std::shared_ptr<Job::State> s;
        {
            std::unique_lock<std::mutex> l(lock_);
            more_.wait(l, [&] { return stop_ || !todo_.empty(); });
            if (todo_.empty()) return;
            s = std::move(todo_.front());
            todo_.pop_front();
        }
        s->take();
    }
}

FrameWorkers::Job FrameWorkers::post(std::function<void()> fn) {
    Job j;
    j.s_ = std::make_shared<Job::State>();
    j.s_->fn = std::move(fn);
    if (alone_ || hands() < 2) {
        j.s_->take();
        return j;
    }
    begin();
    {
        const std::lock_guard<std::mutex> l(lock_);
        todo_.push_back(j.s_);
    }
    more_.notify_one();
    return j;
}

void FrameWorkers::run(size_t n, const std::function<void(size_t)>& fn) {
    std::atomic<size_t> next{0};
    const auto part = [&] {
        for (size_t i = next++; i < n; i = next++) fn(i);
    };
    std::vector<Job> others;
    if (!alone_)
        for (size_t i = 1; i < std::min(n, hands()); ++i) others.push_back(post(part));
    part();
}

} // namespace castlemist::render
