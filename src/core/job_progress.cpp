/// @file
/// @brief castlemist/core/job_progress.h.

#include "castlemist/core/job_progress.h"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace castlemist::core {

void JobProgress::plan(int steps) {
    std::lock_guard<std::mutex> lock(m_);
    s_.steps = s_.step + steps;
}

void JobProgress::next(std::string text) {
    std::lock_guard<std::mutex> lock(m_);
    const int step = s_.step + 1;
    s_ = State{step, s_.steps ? std::max(s_.steps, step) : 0, std::move(text), 0, 0, {}};
}

void JobProgress::last(std::string text) {
    std::lock_guard<std::mutex> lock(m_);
    const int step = std::max(s_.steps, s_.step + (s_.steps ? 0 : 1));
    s_ = State{step, s_.steps, std::move(text), 0, 0, {}};
}

void JobProgress::count(size_t done, size_t total, std::string unit) {
    std::lock_guard<std::mutex> lock(m_);
    s_.done = std::min(done, total);
    s_.total = total;
    s_.unit = std::move(unit);
}

void JobProgress::add_done() {
    std::lock_guard<std::mutex> lock(m_);
    if (s_.done < s_.total) ++s_.done;
}

JobProgress::State JobProgress::state() const {
    std::lock_guard<std::mutex> lock(m_);
    return s_;
}

std::string job_step_text(const JobProgress::State& s) {
    std::string out;
    if (s.steps > 1 && s.step > 0) out = std::to_string(s.step) + " of " + std::to_string(s.steps) + ": ";
    out += s.text;
    if (s.total) {
        out += " (" + std::to_string(s.done) + " of " + std::to_string(s.total);
        if (!s.unit.empty()) out += " " + s.unit;
        out += ")";
    }
    return out;
}

float job_fraction(const JobProgress::State& s) {
    return s.total ? static_cast<float>(static_cast<double>(s.done) / static_cast<double>(s.total)) : -1.0f;
}

std::string job_time_text(double seconds) {
    const long long t = seconds > 0 ? static_cast<long long>(seconds) : 0;
    char b[48];
    if (t >= 3600) std::snprintf(b, sizeof b, "%lld:%02lld:%02lld", t / 3600, t / 60 % 60, t % 60);
    else std::snprintf(b, sizeof b, "%lld:%02lld", t / 60, t % 60);
    return b;
}

} // namespace castlemist::core
