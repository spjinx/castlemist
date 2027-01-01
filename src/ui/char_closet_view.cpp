#include "castlemist/ui/char_closet_view.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <utility>

#include "castlemist/core/write_atomic.h"
#include "castlemist/exportgltf/png_cache.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/thumbnail.h"
#include "castlemist/ui/character_view.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_riders.h"
#include "detail/texture_gallery.h"
#include "detail/tool_worker.h"

namespace castlemist::ui::char_editor {
namespace {

constexpr UINT_PTR kStepTimer = 1;
constexpr size_t kInMemory = 120;            // pictures of 300 KB
constexpr uintmax_t kFileMost = 4 << 20;

// A picture of ours: a PNG of just this size. The size is checked before it is unpacked.
ClosetPictures::Picture read_picture(const std::filesystem::path& file) {
    ClosetPictures::Picture out;
    std::error_code ec;
    const uintmax_t size = std::filesystem::file_size(file, ec);
    if (ec || size < 33 || size > kFileMost) return out;
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    std::ifstream f(file, std::ios::binary);
    if (!f.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) return out;
    const auto number = [&](size_t at) { return bytes[at] << 24 | bytes[at + 1] << 16 | bytes[at + 2] << 8 | bytes[at + 3]; };
    static constexpr uint8_t kPng[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (!std::equal(std::begin(kPng), std::end(kPng), bytes.begin()) || number(16) != ClosetPictures::kWidth || number(20) != ClosetPictures::kHeight) return out;
    gallery::Rgba img;
    if (!gallery::decode_image(std::move(bytes), 0, img) || img.width != ClosetPictures::kWidth || img.height != ClosetPictures::kHeight ||
        img.px.size() != static_cast<size_t>(img.width) * static_cast<size_t>(img.height) * 4)
        return out;
    out.w = img.width;
    out.h = img.height;
    out.px = std::move(img.px);
    return out;
}

void write_picture(const std::filesystem::path& file, const ClosetPictures::Picture& p) {
    if (file.empty()) return;
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    const std::vector<uint8_t> png = exportgltf::encode_png_bytes(p.w, p.h, 4, p.px.data());
    std::string why;   // without its file it is drawn anew the next time
    if (!png.empty()) core::write_atomic(file, png.data(), png.size(), why);
}

} // namespace

ClosetPictures::ClosetPictures(HWND parent, Gw2Dat& dat) : parent_(parent), dat_(dat), worker_(std::make_unique<ToolWorker>()) {
    worker_->on_timer = [this](UINT_PTR id) {
        if (id == kStepTimer) step();
    };
}

ClosetPictures::~ClosetPictures() { *stop_ = true; }

const ClosetPictures::Picture* ClosetPictures::get(const character::ClosetLook& look, const std::filesystem::path& file,
                                                   const std::shared_ptr<const composite::Composite>& comp) {
    if (const auto it = there_.find(look.id); it != there_.end()) return &it->second;
    if (asked_.count(look.id) || !comp) return nullptr;
    asked_[look.id] = true;
    worker_->post(0, {}, [this, look, file, comp](Gw2Dat*) -> ToolWorker::Done {
        auto kept = std::make_shared<Picture>(read_picture(file));
        return [this, look, file, comp, kept] {
            if (!kept->px.empty()) return came(look.id, std::move(*kept));
            Job job{look.id, file, look.race_key(), {}, {}};
            closet_model(look, *comp, job.manifest, job.options);
            waiting_.push_back(std::move(job));
            next();
        };
    });
    return nullptr;
}

void ClosetPictures::came(const std::string& id, Picture picture) {
    asked_.erase(id);
    if (there_.size() >= kInMemory) {
        there_.erase(order_.front());
        order_.pop_front();
    }
    if (there_.insert_or_assign(id, std::move(picture)).second) order_.push_back(id);
    if (on_picture) on_picture(id);
}

// One at a time: put together on the worker, drawn here, a frame at a time.
void ClosetPictures::next() {
    if (drawing_) return;
    if (waiting_.empty()) {   // what a look needs is not kept for the next one
        if (composer_) worker_->post(0, {}, [composer = std::exchange(composer_, nullptr)](Gw2Dat*) -> ToolWorker::Done { return composer->clear(), nullptr; });
        if (surface_) surface_->set_model(nullptr);
        return;
    }
    drawing_ = true;
    if (!composer_) composer_ = std::make_shared<ripper::CharacterComposer>();
    Job& job = waiting_.front();
    ripper::AssemblyOptions options = job.options;
    options.hide_covered_body = true;
    options.game_materials = true;
    options.animations = true;
    options.only_clips = {model::tokenizeBoneName("ugmidle")};   // how a race stands
    worker_->post(0, {}, [this, options, manifest = job.manifest, dat = dat_.file_info.file_path, composer = composer_, stop = stop_](Gw2Dat*) mutable -> ToolWorker::Done {
        options.cancel = stop.get();
        auto model = std::make_shared<ModelPreview>();
        try {
            if (!composer->compose(manifest, dat, *model, options).ok) model.reset();
        } catch (const std::exception&) {
            model.reset();
        }
        if (*stop) return nullptr;
        if (model) {
            ripper::glow_into_diffuse(*model);
            fit_model_bounds(*model);
        }
        return [this, model] { shoot(model); };
    });
}

void ClosetPictures::shoot(std::shared_ptr<const ModelPreview> model) {
    if (!surface_ && model) {
        surface_ = ModelSurface::create(parent_);
        view_ = std::make_shared<CharacterView>();
        if (surface_) {
            surface_->set_character_view(view_);
            MoveWindow(surface_->window(), 0, 0, kWidth, kHeight, FALSE);   // the camera asks for its shape
        }
    }
    std::string why;
    if (surface_ && model) {
        view_->set_camera(CharacterView::Camera::Preview);
        view_->set_race(waiting_.front().race);
        surface_->set_model(model);
        surface_->pose_clip(0, 0.0f);
        if (surface_->begin_photo(kWidth, kHeight, true, why)) return worker_->set_timer(kStepTimer, 1);
    }
    const std::string id = waiting_.front().id;
    waiting_.pop_front();
    drawing_ = false;
    came(id, {});
    next();
}

void ClosetPictures::step() {
    if (!surface_ || waiting_.empty()) return;
    std::string why;
    const bool fine = surface_->step_photo(why);
    if (fine && !surface_->photo_done()) return worker_->set_timer(kStepTimer, 1);
    const Job job = std::move(waiting_.front());
    waiting_.pop_front();
    drawing_ = false;
    Picture p;
    if (fine) {
        castlemist::render::PhotoPixels px = castlemist::render::resolve_photo(surface_->take_photo());
        if (px.width == kWidth && px.height == kHeight) p = {px.width, px.height, std::move(px.rgba)};
    }
    if (!p.px.empty()) {
        ++drawn_;
        worker_->post(0, {}, [file = job.file, p](Gw2Dat*) -> ToolWorker::Done { return write_picture(file, p), nullptr; });
    }
    came(job.id, std::move(p));
    next();
}

// ---- side by side ----------------------------------------------------------------------

SideBySide::SideBySide(HWND parent, Gw2Dat& dat, CharCreator& main) : parent_(parent), dat_(dat), main_(main) {
    main_.on_turned([this] { turned(main_); });
}

SideBySide::~SideBySide() { main_.on_turned({}); }

void SideBySide::turned(const CharCreator& by) {
    for (CharCreator* c : {&main_, left_.get(), right_.get()})
        if (c && c != &by) c->follow_view(by);
}

bool SideBySide::put(std::unique_ptr<CharCreator>& into, const character::ClosetLook& look, const composite::Composite& comp, std::string& error) {
    ClosetChange to = with_closet_look(look, comp);
    if (!to.error.empty()) return error = to.error, false;
    if (!into) {
        into = std::make_unique<CharCreator>(parent_, dat_);
        if (!into->error().empty()) {
            error = "No second 3D view: " + into->error() + ".";
            into.reset();
            return false;
        }
        CharCreator* c = into.get();
        shell::offer_rider(c, nullptr);   // the rider "My character" stays the one being made
        c->on_change = [this] {
            if (on_change) on_change();
        };
        c->on_built = [this, c](const std::string& why, const std::vector<std::string>&) {
            error_ = why;
            c->follow_view(main_);
            c->follow_pose(main_);
            if (on_change) on_change();
        };
        c->on_turned([this, c] { turned(*c); });
        c->on_key = [this](WPARAM key) { return main_.on_key && main_.on_key(key); };
    }
    return into->build(to.manifest, to.options, error, to.outfit, to.extras);
}

bool SideBySide::show(const character::ClosetLook* left, const character::ClosetLook& right, const composite::Composite& comp, std::string& error) {
    error_.clear();
    if (!put(right_, right, comp, error)) return false;
    if (left) return put(left_, *left, comp, error);
    left_.reset();
    return true;
}

void SideBySide::place(const RECT& r, int gap) {
    const LONG half = std::max<LONG>(1, (r.right - r.left - gap) / 2);
    if (left_) main_.hide();
    left()->place({r.left, r.top, r.left + half, r.bottom});
    if (right_) right_->place({r.right - half, r.top, r.right, r.bottom});
}

void SideBySide::hide() {
    main_.hide();
    if (left_) left_->hide();
    if (right_) right_->hide();
}

void SideBySide::follow() {
    for (CharCreator* c : {left_.get(), right_.get()})
        if (c && !c->building()) c->follow_pose(main_);
}

bool SideBySide::busy() const { return (left_ && left_->busy()) || (right_ && right_->busy()); }

std::string SideBySide::note() const {
    if (!error_.empty()) return "One of the two could not be made: " + error_;
    if (busy()) return "Building the look to compare...";
    return "Drag to turn both, wheel to zoom both.";
}

} // namespace castlemist::ui::char_editor
