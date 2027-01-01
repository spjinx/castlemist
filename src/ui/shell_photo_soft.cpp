/// @file
/// @brief Photo mode's soft light (castlemist/ui/shell_photo.h): when it is worked out, on which
///        thread, and what is on show meanwhile. The light itself: castlemist/render/soft_light.h.

#include "castlemist/ui/shell_photo.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <exception>
#include <mutex>
#include <thread>
#include <utility>

#include "castlemist/render/soft_light.h"
#include "detail/tool_worker.h"

namespace castlemist::ui::shell {
namespace {

namespace r = castlemist::render;
using Clock = std::chrono::steady_clock;

constexpr ULONGLONG kCalm = 200;   // ms without a change before the work starts
constexpr int kEnough = 8;         // passes a picture is not saved without

double seconds_since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

} // namespace

const std::vector<PhotoSoft>& photo_soft() {
    static const std::vector<PhotoSoft> all = {
        {"Quick", "Ready in a few seconds", 24, 500000},
        {"Good", "Finer corners and shadows", 96, 1000000},
        {"Best", "The finest, for a big picture", 400, 2000000},
    };
    return all;
}

/// The light of one view, on a thread of its own. Ends with this object, within a few ms.
struct PhotoTool::SoftJob {
    std::shared_ptr<const r::soft::Scene> scene;
    r::PhotoLayers layers;   // at the view's size, for what is on show
    r::soft::SoftLight::Setup setup;
    int goal = 1;
    float time = -1;         // the moment the layers show
    std::atomic<int> passes{0};
    std::atomic<bool> failed{false};

    std::mutex lock;         // for the three below
    std::shared_ptr<const r::soft::SoftLight> light;
    std::shared_ptr<const r::soft::Maps> maps;    // the newest
    std::unique_ptr<r::PhotoPixels> shown;        // the newest, not yet taken to the view

    std::jthread thread;     // last: it is gone before the rest

    void start() {
        thread = std::jthread([this](std::stop_token stop) {
            try {
                run(stop);
            } catch (const std::exception&) {   // no memory, or no more threads
                failed = true;
            }
        });
    }

    void run(const std::stop_token& stop) {
        const auto made = r::soft::SoftLight::make(scene, &layers, setup, stop);
        if (stop.stop_requested()) return;
        if (!made) {
            failed = true;
            return;
        }
        {
            const std::lock_guard hold(lock);
            light = made;
        }
        auto last = Clock::now();
        double cost = 0;
        while (passes < goal) {
            if (!made->add(1, stop)) return;
            const int done = ++passes;
            // A new picture takes time from the light: at most a quarter of it.
            if (done > 1 && done < goal && done != kEnough && seconds_since(last) < std::max(0.35, 3 * cost)) continue;
            const auto before = Clock::now();
            auto now = std::make_shared<r::soft::Maps>(made->maps(true, stop));
            if (stop.stop_requested()) return;
            now->gain = made->balance(*now, layers);
            auto picture = std::make_unique<r::PhotoPixels>(r::resolve_photo(made->compose(*now, r::PhotoLayers(layers), stop)));
            if (stop.stop_requested()) return;
            {
                const std::lock_guard hold(lock);
                maps = std::move(now);
                shown = std::move(picture);
            }
            last = Clock::now();
            cost = seconds_since(before);
        }
    }
};

void PhotoTool::set_soft_quality(int row) {
    if (busy_ == Busy::Shooting || row < 0 || static_cast<size_t>(row) >= photo_soft().size() || row == soft_quality_) return;
    soft_quality_ = row;
    if (soft_on_) soft_restart();
    emit(Soft);
}

void PhotoTool::set_floor_shadow(bool on) {
    if (busy_ == Busy::Shooting || on == floor_shadow_) return;
    floor_shadow_ = on;
    if (soft_on_) soft_restart();
    emit(Soft);
}

void PhotoTool::soft_restart() {
    soft_job_.reset();
    if (surface_) {
        surface_->drop_layers();
        surface_->set_still(nullptr);
    }
    soft_key_ = 0;
    if (soft_on_) soft_state(SoftState::Waiting);
}

void PhotoTool::soft_state(SoftState state) {
    if (std::exchange(soft_state_, state) != state || state == SoftState::Working) emit(Soft);
}

// A few times a second while soft light is on, and in quick turns while the layers are drawn.
void PhotoTool::soft_tick() {
    if (!soft_on_ || !surface_ || surface_->photo_progress() > 0) return;   // a picture is drawn in the view's place
    if (!surface_->can_soft_light()) {
        if (soft_key_) soft_restart();
        soft_error_ = surface_->has_model() ? "Soft light does not work with this way of drawing." : "Soft light needs a model.";
        return soft_state(SoftState::Failed);
    }
    uint64_t key = surface_->change() * 31 + static_cast<uint64_t>(width_) * 4099 + static_cast<uint64_t>(height_);
    key = key ? key : 1;
    const ULONGLONG now = GetTickCount64();
    if (key != soft_key_) {
        soft_restart();
        soft_key_ = key;
        soft_since_ = now;
    }
    if (surface_->playing()) return soft_state(SoftState::Moving);
    switch (soft_state_) {
    case SoftState::Off:
    case SoftState::Moving:
    case SoftState::Waiting:
        soft_state(SoftState::Waiting);
        if (surface_->dragging() || now - soft_since_ < kCalm) return;
        soft_error_ = "Soft light could not be worked out.";
        if (!surface_->begin_layers(width_, height_, background_ == Backing::Clear, floor_shadow_, soft_error_))
            return soft_state(SoftState::Failed);
        return soft_state(SoftState::Drawing);
    case SoftState::Drawing: {
        const auto start = Clock::now();
        do {
            if (!surface_->step_layers(soft_error_)) return soft_state(SoftState::Failed);
        } while (!surface_->layers_done() && seconds_since(start) < 0.008);
        if (!surface_->layers_done()) return;
        ModelSurface::LayerShot shot = surface_->take_layers();
        if (!shot.scene) {
            soft_error_ = "There is nothing to light here.";
            return soft_state(SoftState::Failed);
        }
        const PhotoSoft& q = photo_soft()[static_cast<size_t>(soft_quality_)];
        soft_job_ = std::make_shared<SoftJob>();
        soft_job_->scene = std::move(shot.scene);
        soft_job_->layers = std::move(shot.layers);
        soft_job_->time = shot.time;
        soft_job_->goal = q.passes;
        r::soft::light_size(width_, height_, q.points, soft_job_->setup.width, soft_job_->setup.height);
        soft_job_->start();
        return soft_state(SoftState::Working);
    }
    case SoftState::Working: {
        if (soft_job_->failed) {
            soft_job_.reset();
            soft_error_ = "There is not enough memory for soft light. Pick a quicker one.";
            return soft_state(SoftState::Failed);
        }
        std::unique_ptr<r::PhotoPixels> fresh;
        bool all = false;
        {
            const std::lock_guard hold(soft_job_->lock);
            fresh = std::move(soft_job_->shown);
            all = soft_job_->maps && soft_job_->maps->passes >= soft_job_->goal;
        }
        if (fresh) surface_->set_still(fresh.get());
        return soft_state(all ? SoftState::Done : SoftState::Working);
    }
    case SoftState::Done:
    case SoftState::Failed: return;
    }
}

bool PhotoTool::soft_enough() const {
    if (!soft_job_) return false;
    const std::lock_guard hold(soft_job_->lock);
    return soft_job_->maps && soft_job_->maps->passes >= std::min(kEnough, soft_job_->goal);
}

bool PhotoTool::begin_shot(std::string& error) {
    soft_shot_ = soft_on_ && soft_enough();
    if (!soft_shot_) return surface_->begin_photo(width_, height_, clear_shot_, error);
    return surface_->begin_layer_photo(width_, height_, clear_shot_, floor_shadow_, soft_job_->time, error);
}

std::function<r::PhotoSums()> PhotoTool::soft_picture() {
    auto shot = std::make_shared<ModelSurface::LayerShot>(surface_->take_layer_photo());
    std::shared_ptr<const r::soft::SoftLight> light;
    std::shared_ptr<const r::soft::Maps> maps;
    if (soft_job_) {
        const std::lock_guard hold(soft_job_->lock);
        light = soft_job_->light;
        maps = soft_job_->maps;
    }
    return [shot, light, maps] { return light && maps ? light->compose(*maps, std::move(shot->layers)) : r::PhotoSums{}; };
}

float PhotoTool::soft_progress() const {
    if (soft_state_ == SoftState::Waiting || soft_state_ == SoftState::Drawing) return 0;
    if (soft_state_ != SoftState::Working || !soft_job_) return -1;
    return static_cast<float>(soft_job_->passes) / static_cast<float>(soft_job_->goal);
}

std::string PhotoTool::soft_failed() const { return soft_state_ == SoftState::Failed ? soft_error_ : std::string(); }

std::string PhotoTool::soft_note() const {
    if (!soft_job_) return {};
    const std::lock_guard hold(soft_job_->lock);
    if (!soft_job_->light) return {};
    const auto& l = *soft_job_->light;
    const auto& s = soft_job_->setup;
    return std::to_string(l.triangles()) + " triangles, " + std::to_string(l.bytes() >> 20) + " MB, " + std::to_string(l.rays() / 1000000) +
           " million rays, light at " + std::to_string(s.width) + " x " + std::to_string(s.height) + ", " + std::to_string(soft_job_->passes) + " passes";
}

std::string PhotoTool::soft_status() const {
    switch (soft_state_) {
    case SoftState::Off: return {};
    case SoftState::Moving: return "Soft light waits until the move stands still.";
    case SoftState::Waiting:
    case SoftState::Drawing: return "Getting the light ready...";
    case SoftState::Working:
        return std::to_string(static_cast<int>(std::lround(100 * soft_progress()))) + "% done. You can save now, or wait: it gets finer.";
    case SoftState::Done: return "The light is done.";
    case SoftState::Failed: return soft_error_;
    }
    return {};
}

} // namespace castlemist::ui::shell
