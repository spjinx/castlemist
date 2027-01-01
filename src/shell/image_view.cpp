/// @file
/// @brief The shell's image viewer, C++ half (image_view.h).

#include "image_view.h"
#include "shown_text.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <new>
#include <utility>

namespace castlemist::shell {
namespace {

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

// "40,960"
std::string grouped(int64_t v) {
    std::string s = std::to_string(v);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s;
}

// RGBA8 pixels as an image, drawn for the channel buttons.
slint::Image composed(const uint8_t* rgba, int w, int h, unsigned channels) {
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
    cm::paged_compose(rgba, static_cast<size_t>(w) * h, channels, reinterpret_cast<uint8_t*>(buf.begin()));
    return slint::Image(buf);
}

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
    const cm::ImageBackground bg = cm::image_background_load();
    binding_.set_background(bg.kind, slint::Color::from_rgb_uint8(static_cast<uint8_t>(bg.rgb >> 16),
                                                                  static_cast<uint8_t>(bg.rgb >> 8),
                                                                  static_cast<uint8_t>(bg.rgb)));
    binding_.on_remember_background([](int kind, slint::Color c) {
        cm::image_background_save({kind, static_cast<uint32_t>(c.red()) << 16 | static_cast<uint32_t>(c.green()) << 8 | c.blue()});
    });
    std::weak_ptr<ImageHub> weak = weak_from_this();
    binding_.on_render([weak](int slot, int channels, int turns) {
        if (auto h = weak.lock()) h->render(slot, static_cast<unsigned>(channels), turns);
    });
    binding_.on_view_changed([weak](int slot, float zoom, float x, float y, float w, float h) {
        if (auto hub = weak.lock()) hub->paged_view_changed(slot, zoom, x, y, w, h);
    });
    binding_.on_save_requested([weak](int slot, float x, float y) {
        if (auto hub = weak.lock())
            if (hub->save_ && hub->paged_map(slot)) hub->save_(slot, x, y);
    });
    if (binding_.on_map_water)
        binding_.on_map_water([weak](bool on) {
            if (auto hub = weak.lock()) hub->set_game_water(on);
        });
    slots_[0].frame.tiles = no_tiles_;
    frames_->set_row_data(0, slots_[0].frame);
    binding_.on_zoom_step([](float zoom, int direction) { return cm::image_zoom_step(zoom, direction); });
    binding_.on_fit_zoom([](int w, int h, float vw, float vh) { return cm::image_fit_zoom(w, h, vw, vh); });
    worker_ = std::thread([this] { run(); });
}

int ImageHub::add() {
    slots_.emplace_back();
    slots_.back().frame.tiles = no_tiles_;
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
    drop_paged(s);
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
    drop_paged(s);
    s.pixels = pixels;
    s.opaque = !pixels.water && !cm::image_has_alpha(pixels);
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
    drop_paged(s);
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

void ImageHub::set_game_water(bool on) {
    if (down_ || on == cm::map_game_water()) return;
    cm::set_map_game_water(on);
    for (int slot = 0; slot < static_cast<int>(slots_.size()); ++slot)
        if (slots_[slot].water()) render(slot, slots_[slot].channels, slots_[slot].turns);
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
    if (s.paged) {
        // A map's pieces are placed by its grid: channels apply, a turn does not.
        s.turns = 0;
        paged_refresh(slot, true);
        return;
    }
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
        r.opaque = !px.water && !cm::image_has_alpha(px);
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
    r.water_bits = cm::image_water_bits(px.water);
    cm::image_compose(px, job.channels | r.water_bits, job.turns, reinterpret_cast<uint8_t*>(r.drawn.begin()));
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
    if (r.channels != s.channels || r.turns != s.turns || r.water_bits != cm::image_water_bits(s.water())) render(r.slot, s.channels, s.turns);
}

void ImageHub::push(int slot) {
    Slot& s = slots_[slot];
    std::string label = s.pixels.valid() ? cm::image_label(s.pixels.width, s.pixels.height, s.pixels.format) : "";
    if (!label.empty() && !s.note.empty()) label += "  \xC2\xB7  " + s.note;   // a middle dot
    if (s.paged) {
        // "40,960 x 57,344 px . DXT1 . 8,958 pages", then what is still loading or missing.
        const Paged& pg = *s.paged;
        const cm::PagedLoader::Progress p = pg.loader->progress();
        const std::string dot = "  \xC2\xB7  ";
        label = grouped(pg.map->width()) + " \xC3\x97 " + grouped(pg.map->height()) + " px";
        if (!pg.map->format.empty()) label += dot + pg.map->format;
        label += dot + grouped(static_cast<int64_t>(pg.map->textured + pg.map->solid)) + " pages";
        if (!p.overview_done())
            label += dot + "loading " + std::to_string(p.pages ? p.pages_done * 100 / p.pages : 100) + " %";
        else if (p.tiles_waiting > 0)
            label += dot + "sharpening";
        if (p.pages_missing > 0)
            label += dot + grouped(static_cast<int64_t>(p.pages_missing)) + (p.pages_missing == 1 ? " page" : " pages") +
                     " could not be read";
        if (!s.note.empty()) label += dot + s.note;
        if (!save_status_.empty()) label += dot + save_status_;
        s.busy = !p.idle();
    }
    s.frame.saving = s.paged && saving_;
    s.frame.label = ss(label);
    s.frame.busy = s.busy;
    s.frame.opaque = s.opaque;
    s.frame.channels = static_cast<int>(s.channels);
    s.frame.turns = s.turns;
    s.frame.water = s.water();
    s.frame.game_water = cm::map_game_water();
    frames_->set_row_data(static_cast<size_t>(slot), s.frame);
}

// ------------------------------------------------------------- paged maps --

void ImageHub::drop_paged(Slot& s) {
    if (!s.paged) return;
    s.paged.reset();   // the loader's threads are joined here
    s.frame.paged = false;
    s.frame.tiles = no_tiles_;
    s.busy = false;
}

void ImageHub::set_paged(int slot, std::shared_ptr<const cm::ex::PagedImage> map, std::string dat_path) {
    if (down_ || slot < 0 || slot >= static_cast<int>(slots_.size())) return;
    if (!map || !map->paged()) {
        clear(slot, "No map");
        return;
    }
    clear(slot);   // the image before, a map's loader included, and work in flight for it
    Slot& s = slots_[slot];
    try {
        auto pg = std::make_unique<Paged>();
        pg->map = std::move(map);
        pg->dat_path = std::move(dat_path);
        pg->token = ++paged_token_;
        pg->drawn_channels = s.channels | cm::image_water_bits(pg->map->water);
        pg->shot->channels.store(pg->drawn_channels);
        // Workers call these. The overview is copied and drawn for the channel buttons
        // on the worker; the loop only swaps the finished picture in, once per burst.
        std::weak_ptr<ImageHub> weak = weak_from_this();
        const uint64_t token = pg->token;
        auto waking = pg->waking;
        auto wake = [weak, slot, token, waking] {
            if (waking->exchange(true)) return;
            try {
                slint::invoke_from_event_loop([weak, slot, token, waking] {
                    waking->store(false);
                    if (auto h = weak.lock()) h->paged_pump(slot, token);
                });
            } catch (...) {
                waking->store(false);
            }
        };
        auto shot = pg->shot;
        auto snapshot = [shot](const uint8_t* rgba, int w, int h) {
            const unsigned channels = shot->channels.load();
            slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
            cm::paged_compose(rgba, static_cast<size_t>(w) * h, channels, reinterpret_cast<uint8_t*>(buf.begin()));
            std::lock_guard<std::mutex> lock(shot->m);
            shot->pixels = std::move(buf);
            shot->drawn_channels = channels;
        };
        pg->loader = std::make_unique<cm::PagedLoader>(pg->map, pg->dat_path, std::move(wake), 0, std::move(snapshot));
        if (!pg->loader->usable()) throw std::runtime_error("the map's grid is past what is shown");
        s.turns = 0;
        s.opaque = false;   // not known before every page is read: the A button stays live
        s.frame.paged = true;
        s.frame.tiles = pg->tiles;
        s.frame.width = static_cast<int>(pg->map->width());
        s.frame.height = static_cast<int>(pg->map->height());
        s.frame.status = ss("");
        s.frame.serial = ++serial_;
        s.paged = std::move(pg);
    } catch (const std::exception&) {
        // Not enough memory, or a grid no real map has: nothing of it stays.
        s.paged.reset();
        clear(slot, "This map is too large to show here");
        return;
    }
    s.busy = true;
    push(slot);
}

void ImageHub::paged_view_changed(int slot, float zoom, float x, float y, float w, float h) {
    if (down_ || slot < 0 || slot >= static_cast<int>(slots_.size()) || !slots_[slot].paged) return;
    if (!(zoom > 0.0f) || !(w > 0.0f) || !(h > 0.0f)) return;
    // The level is picked for the screen's own pixels: 1.5 of them a pixel at 150 %.
    const float scale = binding_.scale_factor ? binding_.scale_factor() : 1.0f;
    slots_[slot].paged->view = {zoom, x, y, w, h, scale > 0.0f ? scale : 1.0};
    paged_refresh(slot, false);
}

void ImageHub::paged_pump(int slot, uint64_t token) {
    if (down_ || slot < 0 || slot >= static_cast<int>(slots_.size())) return;
    Slot& s = slots_[slot];
    if (!s.paged || s.paged->token != token) return;   // another image is on show now
    paged_refresh(slot, false);
}

// What the loader has finished goes on show, and what the view still needs is asked for.
void ImageHub::paged_refresh(int slot, bool channels_changed) {
    Slot& s = slots_[slot];
    Paged& pg = *s.paged;
    const cm::ex::PagedImage& map = *pg.map;
    const unsigned channels = s.drawing();

    // The small picture of the whole map: made on a worker, only taken here.
    if (channels_changed) {
        pg.shot->channels.store(channels);
        pg.loader->request_snapshot();
    }
    {
        std::optional<slint::SharedPixelBuffer<slint::Rgba8Pixel>> fresh;
        {
            std::lock_guard<std::mutex> lock(pg.shot->m);
            if (pg.shot->pixels && pg.shot->drawn_channels == channels) fresh.swap(pg.shot->pixels);
        }
        if (fresh) s.frame.image = slint::Image(*fresh);
    }

    // The tiles (cm::paged_refresh: the cache, what to draw, what to ask for).
    std::vector<cm::ex::PagedTileId> list;
    try {
        cm::PagedShow show = cm::paged_refresh(*pg.loader, pg.cache, pg.view);
        list = std::move(show.tiles);
        s.frame.tiles_alone = show.tiles_alone;
        if (pg.drawn_channels != channels) {
            pg.images.clear();
            pg.shown.clear();
            pg.drawn_channels = channels;
        }
        if (list != pg.shown || (list.empty() && pg.tiles->row_count() != 0)) {
            std::map<cm::ex::PagedTileId, slint::Image> images;
            std::vector<ImageTile> rows;
            rows.reserve(list.size());
            for (const auto& id : list) {
                const auto px = pg.cache.get(id);
                if (!px || px->width <= 0 || px->height <= 0) continue;
                auto it = pg.images.find(id);
                slint::Image im = it != pg.images.end() ? it->second : composed(px->rgba.data(), px->width, px->height, channels);
                images[id] = im;
                const cm::ex::PagedSpan span = cm::ex::paged_tile_span(map, id);
                ImageTile row{};
                row.image = im;
                row.x = static_cast<float>(span.c0) * map.page_w;
                row.y = static_cast<float>(span.r0) * map.page_h;
                row.w = static_cast<float>(span.c1 - span.c0) * map.page_w;
                row.h = static_cast<float>(span.r1 - span.r0) * map.page_h;
                rows.push_back(row);
            }
            pg.images = std::move(images);
            pg.shown = std::move(list);
            pg.tiles->set_vector(std::move(rows));
        }
    } catch (const std::bad_alloc&) {
        // No room for the sharper pieces: the small picture stays on show.
        s.frame.tiles_alone = false;
        pg.images.clear();
        pg.shown.clear();
        pg.tiles->set_vector({});
    }
    push(slot);
}

std::shared_ptr<const cm::ex::PagedImage> ImageHub::paged_map(int slot) const {
    return slot >= 0 && slot < static_cast<int>(slots_.size()) && slots_[slot].paged ? slots_[slot].paged->map : nullptr;
}
std::string ImageHub::paged_dat_path(int slot) const {
    return slot >= 0 && slot < static_cast<int>(slots_.size()) && slots_[slot].paged ? slots_[slot].paged->dat_path
                                                                                    : std::string();
}
void ImageHub::set_save_state(const std::string& text, bool saving) {
    if (down_) return;
    save_status_ = text;
    saving_ = saving;
    for (int slot = 0; slot < static_cast<int>(slots_.size()); ++slot)
        if (slots_[slot].paged) push(slot);
}
cm::PagedView ImageHub::paged_view(int slot) const {
    return slot >= 0 && slot < static_cast<int>(slots_.size()) && slots_[slot].paged ? slots_[slot].paged->view
                                                                                    : cm::PagedView{};
}
size_t ImageHub::paged_tiles_shown(int slot) const {
    return slot >= 0 && slot < static_cast<int>(slots_.size()) && slots_[slot].paged ? slots_[slot].paged->shown.size() : 0;
}
cm::PagedLoader::Progress ImageHub::paged_progress(int slot) const {
    return slot >= 0 && slot < static_cast<int>(slots_.size()) && slots_[slot].paged ? slots_[slot].paged->loader->progress()
                                                                                    : cm::PagedLoader::Progress{};
}

void ImageHub::shutdown() {
    if (down_) return;
    down_ = true;
    for (Slot& s : slots_) s.paged.reset();   // their loaders stop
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
