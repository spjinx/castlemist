/// @file
/// @brief The pictures of Tools > Shaders in the game program (castlemist/ui/shell_exe_pictures.h).

#include "castlemist/ui/shell_exe_pictures.h"

#include "castlemist/ui/picture_side.h"

#include "detail/tool_worker.h"

#include <algorithm>
#include <exception>
#include <utility>

namespace castlemist::ui::shell {

using render::ShaderPicture;
using render::ShaderPictureAsk;
using render::StandInShape;

struct ExeShaderPictures::Impl {
    ToolWorker worker;
};

ExeShaderPictures::Paint ExeShaderPictures::painter() {
    struct Mine {
        All of;   // kept, so that no other list can be at its address
        std::unique_ptr<render::ShaderPainter> painter;
    };
    return [mine = std::make_shared<Mine>()](const All& all, const ShaderPictureAsk& ask) {
        if (!mine->painter) mine->painter = std::make_unique<render::ShaderPainter>();
        if (mine->of != all) {
            mine->painter->forget();
            mine->of = all;
        }
        return mine->painter->paint(*all, ask);
    };
}

ExeShaderPictures::ExeShaderPictures(Paint paint) : paint_(std::move(paint)), impl_(std::make_unique<Impl>()) {}
ExeShaderPictures::~ExeShaderPictures() = default;

void ExeShaderPictures::set_shaders(All all) {
    ++generation_;
    if (saving_.running) end_saving("The program was read again.");
    all_ = std::move(all);
    small_.clear();
    fine_.clear();
    wanted_.clear();
    order_.clear();
    order_at_ = 0;
    show(-1);
}

void ExeShaderPictures::set_order(std::vector<uint32_t> shaders) {
    order_ = std::move(shaders);
    order_at_ = 0;
    next();
}

void ExeShaderPictures::set_awake(bool awake) {
    if (awake == awake_) return;
    awake_ = awake;
    next();
}

void ExeShaderPictures::show(int shader) {
    if (!all_ || shader >= static_cast<int>(all_->shaders.size())) shader = -1;
    if (shader >= 0 && shader == shown_) return;
    ++shown_generation_;
    shown_ = shader;
    picture_ = {};
    ask_ = {};
    ask_.shader = shader < 0 ? 0 : static_cast<uint32_t>(shader);
    ask_.size = kLarge;
    stale_ = shader >= 0;
    only_clock_ = false;
    if (on_picture) on_picture();
    next();
}

void ExeShaderPictures::pick_shape(StandInShape shape) {
    if (shown_ < 0 || shape == ask_.shape) return;
    ask_.shape = shape;
    ask_.view.clear();   // another shape may show something else best
    stale_ = true;
    only_clock_ = false;
    next();
}

void ExeShaderPictures::pick_view(const std::string& view) {
    if (shown_ < 0 || view == picture_.view) return;
    ask_.view = view;
    stale_ = true;
    only_clock_ = false;
    next();
}

void ExeShaderPictures::tick(double seconds) {
    if (!awake_ || shown_ < 0 || !picture_.moves || stale_) return;
    ask_.seconds = seconds;
    stale_ = only_clock_ = true;
    next();
}

std::vector<StandInShape> ExeShaderPictures::shapes() const {
    if (shown_ < 0 || picture_.rgba.empty() || picture_.fixed_shape) return {};
    std::vector<StandInShape> out{StandInShape::Sphere, StandInShape::Box, StandInShape::Square, StandInShape::Ground, StandInShape::Column};
    // Only with a vertex shader of ours: one of the game's puts the shape where it wants.
    if (picture_.partner < 0 && all_->shaders[static_cast<size_t>(shown_)].kind == extract::ExeShaderKind::Pixel) out.push_back(StandInShape::Screen);
    return out;
}

void ExeShaderPictures::set_side(int side) {
    // In steps, so that a window that is made a little larger has no new ones painted.
    constexpr int kStep = 32, kMost = 512;
    side = side <= kSmall ? kSmall : std::min((side + kStep - 1) / kStep * kStep, kMost);
    if (side == side_) return;
    side_ = side;
    fine_.clear();
    wanted_.clear();
}

const ShaderPicture* ExeShaderPictures::small(uint32_t shader) {
    const auto there = small_.find(shader);
    const ShaderPicture* const got = there == small_.end() ? nullptr : &there->second;
    if (got && (side_ == kSmall || got->rgba.empty())) return got;
    if (const auto it = fine_.find(shader); it != fine_.end()) {
        it->second.asked = ++fine_asked_;
        return &it->second.picture;
    }
    if (!paint_ || !all_ || shader >= all_->shaders.size()) return nullptr;
    // What was scrolled past long ago can wait for its turn in the list.
    constexpr size_t kMost = 256;
    constexpr uint64_t kApartMs = 40;
    const uint64_t now = GetTickCount64();
    if (now - wanted_at_ > kApartMs) ++burst_;
    wanted_at_ = now;
    std::erase_if(wanted_, [&](const Wanted& w) { return w.shader == shader; });
    wanted_.push_back({shader, burst_});
    if (wanted_.size() > kMost) wanted_.erase(wanted_.begin());
    next();
    return got;
}

void ExeShaderPictures::next() {
    if (!paint_ || !all_ || busy_) return;
    // Saving takes turns with what is on show, and all of them while the window is hidden.
    const bool asked = awake_ && stale_ && shown_ >= 0 && !only_clock_;
    if (saving_.running && !asked && !(awake_ && saved_last_)) return save_next();
    saved_last_ = false;
    if (!awake_) return;
    // A moving one asks again and again: some small ones go in between.
    constexpr int kBetween = 4;
    if (stale_ && shown_ >= 0 && only_clock_ && small_since_ < kBetween && next_small(saving_.running)) return;
    if (stale_ && shown_ >= 0) {
        stale_ = only_clock_ = false;
        small_since_ = 0;
        return paint(ask_, true);
    }
    if (!next_small(saving_.running) && saving_.running) save_next();
}

bool ExeShaderPictures::next_small(bool only_wanted) {
    const auto start = [this](const ShaderPictureAsk& ask) {
        ++small_since_;
        paint(ask, false);
        return true;
    };
    ShaderPictureAsk ask;
    ask.size = side_;
    ask.seconds = 0.4;
    while (!wanted_.empty()) {
        const auto first = std::ranges::find(wanted_, wanted_.back().burst, &Wanted::burst);
        ask.shader = first->shader;
        wanted_.erase(first);
        if (side_ == kSmall ? !small_.contains(ask.shader) : !fine_.contains(ask.shader)) return start(ask);
    }
    ask.size = kSmall;
    while (!only_wanted && order_at_ < order_.size()) {
        ask.shader = order_[order_at_++];
        if (ask.shader < all_->shaders.size() && !small_.contains(ask.shader)) return start(ask);
    }
    return false;
}

void ExeShaderPictures::keep_small(const ShaderPictureAsk& ask, ShaderPicture picture) {
    if (ask.size == kSmall || picture.rgba.empty()) {
        small_[ask.shader] = std::move(picture);
        return;
    }
    // A larger one makes the small one too.
    if (!small_.contains(ask.shader)) {
        ShaderPicture& small = small_[ask.shader] = picture;
        ripper::ImageRgba fits = fit_picture(picture.size, picture.size, std::move(small.rgba), kSmall, kSmall);
        small.size = fits.w;
        small.rgba = std::move(fits.px);
    }
    if (ask.size != side_) return;   // the window's cards have another size by now
    const size_t most = std::max<size_t>(1, kFineBytes / (static_cast<size_t>(side_) * static_cast<size_t>(side_) * 4));
    while (fine_.size() >= most) fine_.erase(std::ranges::min_element(fine_, {}, [](const auto& f) { return f.second.asked; }));
    fine_[ask.shader] = {std::move(picture), ++fine_asked_};
}

void ExeShaderPictures::paint(const ShaderPictureAsk& ask, bool large) {
    busy_ = true;
    impl_->worker.post(0, "", [this, ask, large, all = all_, paint = paint_, generation = large ? shown_generation_ : generation_](Gw2Dat*) -> ToolWorker::Done {
        auto got = std::make_shared<ShaderPicture>();
        try {
            *got = paint(all, ask);
        } catch (const std::exception&) {   // no memory for it
            got->note = "This picture could not be made.";
        }
        return [this, got, ask, large, generation] {
            busy_ = false;
            if (large && generation == shown_generation_) {
                picture_ = std::move(*got);
                if (on_picture) on_picture();
            } else if (!large && generation == generation_) {
                keep_small(ask, std::move(*got));
                if (on_small) on_small(ask.shader);
            }
            next();
        };
    });
}

// ------------------------------------------------------------------- saving --

void ExeShaderPictures::save_all(std::vector<uint32_t> shaders, std::filesystem::path folder) {
    if (saving_.running) return;
    ++saving_generation_;
    saving_ = {};
    saving_.total = shaders.size();
    if (!paint_ || !all_ || shaders.empty()) return;
    to_save_ = std::move(shaders);
    save_to_ = std::move(folder);
    saving_.running = true;
    next();
}

void ExeShaderPictures::stop_saving() {
    if (!saving_.running) return;
    end_saving("Stopped.");
    if (on_saving) on_saving();
}

void ExeShaderPictures::end_saving(std::string error) {
    ++saving_generation_;
    saving_.running = saved_last_ = false;
    saving_.error = std::move(error);
    to_save_.clear();
}

void ExeShaderPictures::save_next() {
    ShaderPictureAsk ask;
    ask.shader = to_save_[saving_.done];
    ask.size = kLarge;
    ask.seconds = 0.4;
    saved_last_ = busy_ = true;
    impl_->worker.post(0, "", [this, ask, all = all_, paint = paint_, generation = saving_generation_,
                               file = save_to_ / (extract::exe_shader_file_name(all_->shaders[ask.shader]) + ".png")](Gw2Dat*) -> ToolWorker::Done {
        bool there = false, written = false;
        std::string why;
        try {
            const ShaderPicture p = paint(all, ask);
            there = !p.rgba.empty() && p.kind != render::ShaderPictureKind::Nothing && p.kind != render::ShaderPictureKind::Failed;
            written = there && render::save_shader_picture(p, file, why);
        } catch (const std::exception&) {   // no memory for it: it has none
        }
        return [this, there, written, why, name = file.filename().string(), generation] {
            busy_ = false;
            if (generation == saving_generation_ && saving_.running) {
                ++saving_.done;
                if (written) ++saving_.written;
                if (!there) ++saving_.none;
                if (there && !written) end_saving(name + " could not be saved: " + why);
                else if (saving_.done == saving_.total) end_saving("");
                if (on_saving) on_saving();
            }
            next();
        };
    });
}

bool ExeShaderPictures::save(const std::filesystem::path& file, std::string& why) const {
    return render::save_shader_picture(picture_, file, why);
}

} // namespace castlemist::ui::shell
