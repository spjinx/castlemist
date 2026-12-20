/// @file
/// @brief The shell's image viewer, C++ half (image_view.h).

#include "image_view.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <new>
#include <utility>

namespace castlemist::shell {
namespace {

slint::SharedString ss(const std::string& s) { return slint::SharedString(s); }

slint::Image checker_image(bool dark) {
    constexpr int kCell = 8;
    const std::vector<uint8_t> px = cm::image_checker_tile(kCell, dark);
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(2 * kCell, 2 * kCell);
    std::memcpy(buf.begin(), px.data(), std::min(px.size(), static_cast<size_t>(4 * kCell * kCell * 4)));
    return slint::Image(buf);
}

} // namespace

ImageHub::~ImageHub() { shutdown(); }

void ImageHub::bind(Binding b) {
    binding_ = std::move(b);
    slots_.emplace_back();
    frames_->push_back(slots_[0].frame);
    binding_.set_frames(frames_);
    binding_.set_checker(checker_image(dark_));
    std::weak_ptr<ImageHub> weak = weak_from_this();
    binding_.on_render([weak](int slot, int channels, int turns) {
        if (auto h = weak.lock()) h->render(slot, static_cast<unsigned>(channels), turns);
    });
    binding_.on_zoom_step([](float zoom, int direction) { return cm::image_zoom_step(zoom, direction); });
    binding_.on_fit_zoom([](int w, int h, float vw, float vh) { return cm::image_fit_zoom(w, h, vw, vh); });
    worker_ = std::thread([this] { run(); });
}

int ImageHub::add() {
    slots_.emplace_back();
    frames_->push_back(slots_.back().frame);
    return static_cast<int>(slots_.size()) - 1;
}

void ImageHub::set_image(int slot, cm::ImageRaw raw) {
    if (down_ || slot < 0 || slot >= static_cast<int>(slots_.size())) return;
    Slot& s = slots_[slot];
    if (raw.width <= 0 || raw.height <= 0 || !cm::image_decodable(raw.dxgi_format)) {
        std::string why;
        cm::ImagePixels none;
        // image_decode() says why in its own words.
        cm::image_decode(raw, none, why);
        clear(slot, why.empty() ? "This image's format is not shown here" : why);
        return;
    }
    // The old image goes now: the buttons must not redraw it while this one decodes.
    s.pixels = {};
    Job job;
    job.slot = slot;
    job.decode = true;
    job.raw = std::move(raw);
    job.channels = s.channels;
    job.turns = s.turns;
    job.new_image = true;
    queue(std::move(job));
}

void ImageHub::set_pixels(int slot, cm::ImagePixels pixels) {
    if (down_ || slot < 0 || slot >= static_cast<int>(slots_.size())) return;
    if (!pixels.valid()) {
        clear(slot, "No image");
        return;
    }
    Slot& s = slots_[slot];
    s.pixels = pixels;
    s.opaque = !cm::image_has_alpha(pixels);
    Job job;
    job.slot = slot;
    job.pixels = std::move(pixels);
    job.channels = s.channels;
    job.turns = s.turns;
    job.new_image = true;
    queue(std::move(job));
}

void ImageHub::clear(int slot, const std::string& status) {
    if (slot < 0 || slot >= static_cast<int>(slots_.size())) return;
    Slot& s = slots_[slot];
    {
        std::lock_guard<std::mutex> lock(m_);
        ++s.gen;   // a result in flight for this slot is dropped
        jobs_.erase(std::remove_if(jobs_.begin(), jobs_.end(), [slot](const Job& j) { return j.slot == slot; }),
                    jobs_.end());
    }
    s.pixels = {};
    s.busy = false;
    s.opaque = true;
    s.frame.image = slint::Image();
    s.frame.width = 0;
    s.frame.height = 0;
    s.frame.label = ss("");
    s.frame.status = ss(status);
    s.frame.serial = ++serial_;
    push(slot);
}

void ImageHub::set_note(int slot, const std::string& note) {
    if (slot < 0 || slot >= static_cast<int>(slots_.size()) || slots_[slot].note == note) return;
    slots_[slot].note = note;
    push(slot);
}

void ImageHub::set_dark(bool dark) {
    if (dark == dark_ || down_) return;
    dark_ = dark;
    binding_.set_checker(checker_image(dark_));
}

void ImageHub::render(int slot, unsigned channels, int turns) {
    if (down_ || slot < 0 || slot >= static_cast<int>(slots_.size())) return;
    Slot& s = slots_[slot];
    s.channels = channels & cm::kImageAll;
    s.turns = ((turns % 4) + 4) % 4;
    if (!s.pixels.valid()) {
        // Nothing decoded yet (or a decode in flight, which picks these up below).
        push(slot);
        return;
    }
    Job job;
    job.slot = slot;
    job.pixels = s.pixels;
    job.channels = s.channels;
    job.turns = s.turns;
    queue(std::move(job));
}

void ImageHub::queue(Job job) {
    Slot& s = slots_[job.slot];
    {
        std::lock_guard<std::mutex> lock(m_);
        job.gen = ++s.gen;
        // Only the newest request of a slot counts; a decode still waiting is kept
        // when the new one only redraws (its pixels are not in hand yet).
        for (auto it = jobs_.begin(); it != jobs_.end();) {
            if (it->slot == job.slot) {
                if (it->decode && !job.decode) {
                    job.decode = true;
                    job.raw = std::move(it->raw);
                    job.new_image = true;
                }
                it = jobs_.erase(it);
            } else {
                ++it;
            }
        }
        jobs_.push_back(std::move(job));
    }
    cv_.notify_one();
    // Published at once, busy or not: the buttons read the frame's channels and turn,
    // so a second click while the first is drawn builds on it. The pixels follow
    // when the worker has them.
    s.busy = true;
    push(static_cast<int>(&s - slots_.data()));
}

// Worker thread.
void ImageHub::run() {
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(m_);
            cv_.wait(lock, [this] { return quit_ || !jobs_.empty(); });
            if (quit_) return;
            job = std::move(jobs_.front());
            jobs_.pop_front();
            ++in_hand_;
        }
        // The job's boundary: a decoder that throws (bad_alloc on a huge surface, say)
        // ends this job with its reason, never the application; the result keeps the
        // slot and generation, so land() clears the busy mark as for any other.
        Result r;
        try {
            r = work(job);
        } catch (const std::bad_alloc&) {
            r = failed(job, "Not enough memory to show this image");
        } catch (const std::exception& e) {
            r = failed(job, std::string("The image did not decode: ") + e.what());
        } catch (...) {
            r = failed(job, "The image did not decode");
        }
        try {
            std::weak_ptr<ImageHub> weak = weak_from_this();
            slint::invoke_from_event_loop([weak, r = std::move(r)]() mutable {
                if (auto h = weak.lock()) h->land(std::move(r));
            });
        } catch (...) {
            std::lock_guard<std::mutex> lock(m_);
            --in_hand_;   // nothing will land; settled() must still come true
        }
    }
}

ImageHub::Result ImageHub::failed(const Job& job, std::string why) {
    Result r;
    r.slot = job.slot;
    r.gen = job.gen;
    r.new_image = job.new_image;
    r.why = std::move(why);
    return r;
}

// Worker thread: decode when asked, then channels and turn.
ImageHub::Result ImageHub::work(Job& job) {
    Result r;
    r.slot = job.slot;
    r.gen = job.gen;
    r.new_image = job.new_image;
    r.channels = job.channels;
    r.turns = job.turns;
    cm::ImagePixels px = std::move(job.pixels);
    if (job.decode) {
        if (!cm::image_decode(job.raw, px, r.why)) return r;
        r.decoded = true;
        r.opaque = !cm::image_has_alpha(px);
        r.pixels = px;
    }
    if (!px.valid()) {
        r.why = "No image";
        return r;
    }
    const int w = cm::image_turned_width(px, job.turns);
    const int h = cm::image_turned_height(px, job.turns);
    r.drawn = slint::SharedPixelBuffer<slint::Rgba8Pixel>(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
    static_assert(sizeof(slint::Rgba8Pixel) == 4, "RGBA8 pixels are four bytes");
    cm::image_compose(px, job.channels, job.turns, reinterpret_cast<uint8_t*>(r.drawn.begin()));
    r.ok = true;
    return r;
}

void ImageHub::land(Result r) {
    {
        std::lock_guard<std::mutex> lock(m_);
        --in_hand_;
    }
    if (down_ || r.slot < 0 || r.slot >= static_cast<int>(slots_.size())) return;
    Slot& s = slots_[r.slot];
    {
        std::lock_guard<std::mutex> lock(m_);
        if (r.gen != s.gen) return;   // a newer request is on its way
    }
    s.busy = false;
    if (!r.ok) {
        clear(r.slot, r.why.empty() ? "The image did not decode" : r.why);
        return;
    }
    if (r.decoded) {
        s.pixels = r.pixels;
        s.opaque = r.opaque;
    }
    s.frame.image = slint::Image(r.drawn);
    s.frame.width = static_cast<int>(r.drawn.width());
    s.frame.height = static_cast<int>(r.drawn.height());
    s.frame.status = ss("");
    if (r.new_image) s.frame.serial = ++serial_;
    push(r.slot);
    // The buttons moved while the image was being decoded: draw it as they say now.
    if (r.channels != s.channels || r.turns != s.turns) render(r.slot, s.channels, s.turns);
}

void ImageHub::push(int slot) {
    Slot& s = slots_[slot];
    std::string label = s.pixels.valid() ? cm::image_label(s.pixels.width, s.pixels.height, s.pixels.format) : "";
    if (!label.empty() && !s.note.empty()) label += "  \xC2\xB7  " + s.note;   // a middle dot
    s.frame.label = ss(label);
    s.frame.busy = s.busy;
    s.frame.opaque = s.opaque;
    s.frame.channels = static_cast<int>(s.channels);
    s.frame.turns = s.turns;
    frames_->set_row_data(static_cast<size_t>(slot), s.frame);
}

void ImageHub::shutdown() {
    if (down_) return;
    down_ = true;
    {
        std::lock_guard<std::mutex> lock(m_);
        quit_ = true;
        jobs_.clear();
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

bool ImageHub::settled() const {
    std::lock_guard<std::mutex> lock(m_);
    if (!jobs_.empty() || in_hand_ > 0) return false;
    for (const Slot& s : slots_)
        if (s.busy) return false;
    return true;
}

cm::ImagePixels ImageHub::pixels(int slot) const {
    return slot >= 0 && slot < static_cast<int>(slots_.size()) ? slots_[slot].pixels : cm::ImagePixels{};
}
unsigned ImageHub::channels(int slot) const {
    return slot >= 0 && slot < static_cast<int>(slots_.size()) ? slots_[slot].channels : 0u;
}
int ImageHub::turns(int slot) const {
    return slot >= 0 && slot < static_cast<int>(slots_.size()) ? slots_[slot].turns : 0;
}
std::string ImageHub::status(int slot) const {
    return slot >= 0 && slot < static_cast<int>(slots_.size()) ? std::string(slots_[slot].frame.status) : std::string();
}

} // namespace castlemist::shell
