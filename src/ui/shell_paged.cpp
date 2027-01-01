/// @file
/// @brief A large map behind the shell's image viewer (castlemist/ui/shell_paged.h).

#include "castlemist/ui/shell_paged.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>

#include "castlemist/core/text.h"
#include "castlemist/exportgltf/sky_project.h"
#include "castlemist/format/map_pictures.h"
#include "castlemist/ui/shell_image.h"

namespace castlemist::ui::shell {
namespace {

int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

int worker_count(int asked) {
    if (asked > 0) return std::min(asked, 32);
    const unsigned hc = std::thread::hardware_concurrency();
    return std::clamp(static_cast<int>(hc / 2), 2, 12);
}

// "40,960"
std::string grouped(int64_t v) {
    std::string s = std::to_string(v);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s;
}

} // namespace

int paged_overview_level(const ex::PagedImage& image) {
    const int top = image.max_level();
    for (int level = 0; level <= top; ++level) {
        const int64_t w = image.level_width(level), h = image.level_height(level);
        if (w <= kPagedOverviewSide && h <= kPagedOverviewSide && w * h <= kPagedOverviewPixels) return level;
    }
    return top;
}

// -------------------------------------------------------------------- view --

PagedPlan paged_plan(const ex::PagedImage& image, int overview_level, const PagedView& view, size_t cap_bytes) {
    PagedPlan plan;
    plan.sharp_level = plan.level = ex::paged_level_for_zoom(image, view.zoom * (view.scale > 0 ? view.scale : 1.0));
    for (;; ++plan.level) {
        plan.overview_only = plan.level >= overview_level;
        if (plan.overview_only) {
            plan.tiles.clear();
            return plan;
        }
        plan.tiles = ex::paged_tiles_in_view(image, plan.level, view.x, view.y, view.w, view.h);
        // More than the cache may hold: one level coarser, a quarter of the pixels.
        if (plan.tiles.size() <= cap_bytes / std::max<size_t>(1, paged_tile_bytes(image, plan.level))) return plan;
    }
}

size_t paged_tile_bytes(const ex::PagedImage& image, int level) {
    if (!image.valid()) return 0;
    return static_cast<size_t>(ex::paged_tile_pages_x(image, level)) * image.level_page_w(level) *
           static_cast<size_t>(ex::paged_tile_pages_y(image, level)) * image.level_page_h(level) * 4;
}

// ------------------------------------------------------------------- cache --

void PagedTileCache::put(ex::PagedTileId id, std::shared_ptr<const ex::PagedPixels> pixels) {
    if (!pixels) return;
    if (auto it = index_.find(id); it != index_.end()) {
        bytes_ -= it->second->pixels->bytes();
        order_.erase(it->second);
        index_.erase(it);
    }
    bytes_ += pixels->bytes();
    order_.push_front({id, std::move(pixels)});
    index_[id] = order_.begin();
    trim(id);
}

// Drops the least recently used tiles past the cap, but never @p keep nor a pinned one.
void PagedTileCache::trim(ex::PagedTileId keep) {
    auto it = order_.end();
    while (bytes_ > cap_ && it != order_.begin()) {
        --it;
        if (it->id == keep || pinned_.count(it->id)) continue;
        bytes_ -= it->pixels->bytes();
        index_.erase(it->id);
        it = order_.erase(it);
    }
}

void PagedTileCache::pin(const std::vector<ex::PagedTileId>& tiles) {
    pinned_.clear();
    pinned_.insert(tiles.begin(), tiles.end());
}

std::shared_ptr<const ex::PagedPixels> PagedTileCache::get(ex::PagedTileId id) {
    const auto it = index_.find(id);
    if (it == index_.end()) return nullptr;
    order_.splice(order_.begin(), order_, it->second);
    return it->second->pixels;
}

void PagedTileCache::clear() {
    order_.clear();
    index_.clear();
    pinned_.clear();
    bytes_ = 0;
}

// ------------------------------------------------------------------ loader --

namespace {
// Textured pages among those of a cell.
int textured_in(const ex::PagedImage& im, int col, int row) {
    int n = 0, guard = 0;
    for (const ex::PagedImage::Page* p = im.at(col, row); p && guard <= static_cast<int>(im.pages.size()); ++guard) {
        n += p->file_id != 0;
        p = p->next >= 0 && static_cast<size_t>(p->next) < im.pages.size() ? &im.pages[static_cast<size_t>(p->next)] : nullptr;
    }
    return n;
}
} // namespace

PagedLoader::PagedLoader(std::shared_ptr<const ex::PagedImage> image, std::string dat_path, std::function<void()> wake,
                         int threads, Snapshot snapshot)
    : image_(std::move(image)), source_(std::move(dat_path)), wake_(std::move(wake)), snapshot_(std::move(snapshot)) {
    const ex::PagedImage& im = *image_;
    // A damaged file's grid: nothing is allocated for it (PagedImage::within_limits).
    if (!im.within_limits()) return;
    overview_level_ = paged_overview_level(im);
    ov_pw_ = im.level_page_w(overview_level_);
    ov_ph_ = im.level_page_h(overview_level_);
    if (im.level_width(overview_level_) * im.level_height(overview_level_) > kPagedOverviewPixels) return;
    overview_.assign(static_cast<size_t>(im.cols) * ov_pw_ * static_cast<size_t>(im.rows) * ov_ph_ * 4, 0);
    ov_w_ = im.cols * ov_pw_;
    ov_h_ = im.rows * ov_ph_;
    cell_state_.assign(im.cells.size(), 0);
    std::vector<uint8_t> px(static_cast<size_t>(ov_pw_) * ov_ph_ * 4), scratch;
    for (int row = 0; row < im.rows; ++row)
        for (int col = 0; col < im.cols; ++col) {
            if (!im.at(col, row)) continue;
            const int textured = textured_in(im, col, row);
            pages_ += static_cast<size_t>(textured);
            if (textured > 0) {
                cell_state_[static_cast<size_t>(row) * im.cols + col] = 255;
                continue;
            }
            // Solid pages only: drawn now, no archive needed.
            source_.render_cell(im, col, row, ov_pw_, ov_ph_, px.data(), scratch);
            for (int y = 0; y < ov_ph_; ++y)
                std::memcpy(&overview_[(static_cast<size_t>(row * ov_ph_ + y) * ov_w_ + static_cast<size_t>(col) * ov_pw_) * 4],
                            &px[static_cast<size_t>(y) * ov_pw_ * 4], static_cast<size_t>(ov_pw_) * 4);
        }
    snapshot_due_ = static_cast<bool>(snapshot_);
    // Coarse to fine: every `first`-th page each way, then the ones halfway between, ...
    int first = 16;
    while (first > 1 && std::max(im.cols, im.rows) < first * 2) first /= 2;
    for (int stride = first; stride >= 1; stride /= 2)
        for (int row = 0; row < im.rows; row += stride)
            for (int col = 0; col < im.cols; col += stride) {
                if (stride != first && row % (stride * 2) == 0 && col % (stride * 2) == 0) continue;  // listed already
                // Every cell with a texture, also where a solid page lies under it.
                if (cell_state_[static_cast<size_t>(row) * im.cols + col] != 255) continue;
                order_.push_back(static_cast<uint32_t>(static_cast<size_t>(row) * im.cols + col));
                order_stride_.push_back(static_cast<uint8_t>(stride));
            }
    const int n = worker_count(threads);
    threads_.reserve(static_cast<size_t>(n));
    try {
        for (int i = 0; i < n; ++i) threads_.emplace_back([this] { run(); });
    } catch (const std::exception&) {  // no more threads to be had: the ones there do it
        if (threads_.empty()) throw;
    }
}

PagedLoader::~PagedLoader() {
    {
        std::lock_guard<std::mutex> lock(m_);
        stop_.store(true);
    }
    cv_.notify_all();
    for (auto& t : threads_)
        if (t.joinable()) t.join();
}

// Worker thread.
void PagedLoader::run() {
    for (;;) {
        std::unique_lock<std::mutex> lock(m_);
        cv_.wait(lock, [this] { return stop_.load() || snapshot_due_ || !queue_.empty() || next_ < order_.size(); });
        if (stop_.load()) return;
        if (snapshot_due_) {
            snapshot_due_ = false;
            snapshot_version_ = 0;
            snapshot_locked();
            lock.unlock();
            if (wake_ && !stop_.load()) wake_();
            continue;
        }
        if (!queue_.empty()) {
            const ex::PagedTileId id = queue_.front();
            queue_.pop_front();
            in_hand_.insert(id);
            lock.unlock();
            auto px = std::make_shared<ex::PagedPixels>();
            bool ok = false;
            try {
                ok = ex::paged_render(*image_, source_, id.level, ex::paged_tile_span(*image_, id), *px, 1, &stop_);
            } catch (const std::exception&) {  // out of memory: the tile is not shown, the overview stays
                ok = false;
            }
            lock.lock();
            in_hand_.erase(id);
            if (ok)
                finished_.push_back({id, std::move(px)});
            else
                failed_.insert(id);
            last_wake_ms_ = now_ms();
            lock.unlock();
            idle_cv_.notify_all();
            if (wake_ && !stop_.load()) wake_();
            continue;
        }
        const size_t i = next_++;
        lock.unlock();
        try {
            overview_page(i);
        } catch (const std::exception&) {  // out of memory: its pages count as not read
            const ex::PagedImage& im = *image_;
            const size_t n = static_cast<size_t>(textured_in(im, static_cast<int>(order_[i] % static_cast<uint32_t>(im.cols)),
                                                             static_cast<int>(order_[i] / static_cast<uint32_t>(im.cols))));
            std::lock_guard<std::mutex> again(m_);
            done_ += n;
            missing_ += n;
        }
        signal();
    }
}

// Worker thread: one page into the overview.
void PagedLoader::overview_page(size_t order_index) {
    const ex::PagedImage& im = *image_;
    const uint32_t cell = order_[order_index];
    const int stride = order_stride_[order_index];
    const int col = static_cast<int>(cell % static_cast<uint32_t>(im.cols)), row = static_cast<int>(cell / static_cast<uint32_t>(im.cols));
    std::vector<uint8_t> px(static_cast<size_t>(ov_pw_) * ov_ph_ * 4), scratch;
    // Every page of the cell, one over the other, as a tile draws it.
    const ex::PagedSource::CellCount count = source_.render_cell(im, col, row, ov_pw_, ov_ph_, px.data(), scratch);
    const bool ok = count.missing == 0;
    uint8_t mean[4] = {0, 0, 0, 0};
    if (ok) {
        uint64_t sum[4] = {0, 0, 0, 0};
        const size_t n = static_cast<size_t>(ov_pw_) * ov_ph_;
        for (size_t k = 0; k < n; ++k)
            for (int c = 0; c < 4; ++c) sum[c] += px[k * 4 + c];
        for (int c = 0; c < 4; ++c) mean[c] = static_cast<uint8_t>(sum[c] / n);
    }
    auto cell_at = [&](int c, int r) { return &overview_[(static_cast<size_t>(r) * ov_ph_ * ov_w_ + static_cast<size_t>(c) * ov_pw_) * 4]; };
    std::lock_guard<std::mutex> lock(m_);
    uint8_t* dst = cell_at(col, row);
    for (int y = 0; y < ov_ph_; ++y)
        std::memcpy(dst + static_cast<size_t>(y) * ov_w_ * 4, &px[static_cast<size_t>(y) * ov_pw_ * 4], static_cast<size_t>(ov_pw_) * 4);
    cell_state_[cell] = 0;
    // Its mean colour stands in for the pages around it that have nothing nearer yet.
    if (ok && stride > 1) {
        for (int r = row; r < std::min(im.rows, row + stride); ++r)
            for (int c = col; c < std::min(im.cols, col + stride); ++c) {
                uint8_t& state = cell_state_[static_cast<size_t>(r) * im.cols + c];
                if (state <= stride) continue;  // its own pixels, or a nearer stand-in
                state = static_cast<uint8_t>(stride);
                uint8_t* d = cell_at(c, r);
                for (int y = 0; y < ov_ph_; ++y)
                    for (int x = 0; x < ov_pw_; ++x) std::memcpy(d + (static_cast<size_t>(y) * ov_w_ + x) * 4, mean, 4);
            }
    }
    done_ += static_cast<size_t>(count.textured);
    missing_ += static_cast<size_t>(count.missing);
    ++version_;
}

// With m_ held: the overview goes to its owner, when it changed since the last time.
void PagedLoader::snapshot_locked() {
    if (!snapshot_ || snapshot_version_ == version_ || overview_.empty()) return;
    snapshot_version_ = version_;
    try {
        snapshot_(overview_.data(), ov_w_, ov_h_);
    } catch (const std::exception&) {  // out of memory: the picture before stays on show
    }
}

void PagedLoader::request_snapshot() {
    {
        std::lock_guard<std::mutex> lock(m_);
        if (!snapshot_) return;
        snapshot_due_ = true;
    }
    cv_.notify_one();
}

// Worker thread: tell the owner, not more often than ten times a second.
void PagedLoader::signal() {
    bool tell = false;
    {
        std::lock_guard<std::mutex> lock(m_);
        const int64_t now = now_ms();
        const bool finished = done_ >= pages_;
        if (finished || now - last_wake_ms_ >= 100) {
            last_wake_ms_ = now;
            tell = true;
            snapshot_locked();
        }
        if (finished) idle_cv_.notify_all();
    }
    if (tell && wake_ && !stop_.load()) wake_();
}

bool PagedLoader::read_overview(uint64_t& seen, const std::function<void(const uint8_t* rgba)>& read) const {
    std::lock_guard<std::mutex> lock(m_);
    if (seen == version_ || overview_.empty()) return false;
    read(overview_.data());
    seen = version_;
    return true;
}

void PagedLoader::want(const std::vector<ex::PagedTileId>& tiles) {
    {
        std::lock_guard<std::mutex> lock(m_);
        queue_.clear();
        std::set<ex::PagedTileId> listed;
        for (const ex::PagedTileId& id : tiles) {
            if (id.level < 0 || id.level >= overview_level_ || in_hand_.count(id) || !listed.insert(id).second) continue;
            if (ex::paged_tile_span(*image_, id).empty()) continue;
            queue_.push_back(id);
        }
    }
    cv_.notify_all();
}

std::vector<PagedLoader::Tile> PagedLoader::take() {
    std::lock_guard<std::mutex> lock(m_);
    std::vector<Tile> out;
    out.swap(finished_);
    return out;
}

std::set<ex::PagedTileId> PagedLoader::failed_of(const std::vector<ex::PagedTileId>& tiles) {
    std::lock_guard<std::mutex> lock(m_);
    std::set<ex::PagedTileId> keep;
    for (const auto& id : tiles)
        if (failed_.count(id)) keep.insert(id);
    failed_ = keep;
    return keep;
}

PagedLoader::Progress PagedLoader::progress() const {
    std::lock_guard<std::mutex> lock(m_);
    Progress p;
    p.pages = pages_;
    p.pages_done = done_;
    p.pages_missing = missing_;
    p.tiles_waiting = queue_.size() + in_hand_.size();
    return p;
}

bool PagedLoader::wait_idle(int timeout_ms) const {
    std::unique_lock<std::mutex> lock(m_);
    return idle_cv_.wait_for(lock, std::chrono::milliseconds(timeout_ms),
                             [this] { return done_ >= pages_ && queue_.empty() && in_hand_.empty(); });
}

// ----------------------------------------------------------------- refresh --

PagedShow paged_refresh(PagedLoader& loader, PagedTileCache& cache, const PagedView& view) {
    PagedShow show;
    const ex::PagedImage& map = loader.image();
    if (view.w > 0 && view.h > 0) show.plan = paged_plan(map, loader.overview_level(), view, cache.cap());
    // The view's own tiles first: the ones arriving now must not push them out.
    cache.pin(show.plan.tiles);
    for (auto& t : loader.take()) cache.put(t.id, std::move(t.pixels));
    std::vector<ex::PagedTileId> wanted;
    // A tile there was no memory for is not asked for again while it stays in view.
    const std::set<ex::PagedTileId> failed = loader.failed_of(show.plan.tiles);
    if (!show.plan.overview_only) {
        bool all = !show.plan.tiles.empty(), see_through = false;
        for (const auto& id : show.plan.tiles) {
            const auto px = cache.get(id);
            all = all && px;
            see_through = see_through || (px && px->any_alpha);
        }
        // Half-clear pixels drawn over the same picture again come out too solid.
        show.tiles_alone = all && see_through;
        // Loaded tiles of coarser levels go under those of the plan's level.
        for (int level = loader.overview_level() - 1; level > show.plan.level && !show.tiles_alone; --level)
            for (const auto& id : ex::paged_tiles_in_view(map, level, view.x, view.y, view.w, view.h))
                if (cache.has(id)) show.tiles.push_back(id);
        for (const auto& id : show.plan.tiles) {
            if (cache.has(id))
                show.tiles.push_back(id);
            else if (!failed.count(id))
                wanted.push_back(id);
        }
    }
    show.waiting = wanted.size();
    loader.want(wanted);
    return show;
}

// ---------------------------------------------------------------- channels --

void paged_compose(const uint8_t* src, size_t pixels, unsigned channels, uint8_t* out) {
    if ((channels & (kImageAll | kImageDepth)) == kImageAll) {
        std::memcpy(out, src, pixels * 4);
        return;
    }
    const bool r = channels & kImageR, g = channels & kImageG, b = channels & kImageB, a = channels & kImageA;
    const int colours = int(r) + int(g) + int(b);
    const int grey = colours == 1 ? (r ? 0 : g ? 1 : 2) : (colours == 0 && a) ? 3 : -1;
    const bool keep_alpha = a && colours > 0 && !(channels & kImageDepth), paint = colours > 0 && (channels & kImageGameWater);
    const uint8_t mr = r ? 0xFF : 0, mg = g ? 0xFF : 0, mb = b ? 0xFF : 0;
    for (size_t i = 0; i < pixels; ++i, src += 4, out += 4) {
        uint8_t from[4] = {src[0], src[1], src[2], src[3]};
        if (paint) castlemist::format::paint_map_water(from);
        if (grey >= 0) {
            out[0] = out[1] = out[2] = from[grey];
        } else {
            out[0] = from[0] & mr;
            out[1] = from[1] & mg;
            out[2] = from[2] & mb;
        }
        out[3] = keep_alpha ? src[3] : 255;
    }
}

// ------------------------------------------------------------------ export --

std::string PagedExportSize::label() const {
    std::string s = grouped(width) + " \xC3\x97 " + grouped(height) + " px";
    if (parts() > 1) s += " in " + std::to_string(parts()) + " pictures";
    return s;
}

std::vector<PagedExportSize> paged_export_sizes(const ex::PagedImage& image) {
    std::vector<PagedExportSize> out;
    if (!image.within_limits()) return out;
    for (int level = 0; level <= image.max_level(); ++level) {
        PagedExportSize s;
        s.level = level;
        s.width = image.level_width(level);
        s.height = image.level_height(level);
        if (s.width * s.height > kPagedOnePicturePixels) {
            const int across = std::max(1, kPagedPartSide / image.level_page_w(level));
            const int down = std::max(1, kPagedPartSide / image.level_page_h(level));
            s.parts_x = (image.cols + across - 1) / across;
            s.parts_y = (image.rows + down - 1) / down;
        }
        out.push_back(s);
    }
    return out;
}

std::wstring paged_export_part_path(const std::wstring& path, const PagedExportSize& size, int px, int py) {
    if (size.parts() <= 1) return path;
    const std::filesystem::path p(path);
    wchar_t tag[48];
    std::swprintf(tag, 48, L"_r%02d_c%02d", py + 1, px + 1);
    return (p.parent_path() / (p.stem().wstring() + tag + p.extension().wstring())).wstring();
}

PagedExportResult paged_export(const ex::PagedImage& image, const std::string& dat_path, const PagedExportSize& size,
                               const std::wstring& path, const std::function<void(int done, int total)>& progress,
                               const std::atomic<bool>* cancel, int threads, std::atomic<bool>* writing) {
    PagedExportResult r;
    if (!image.within_limits() || size.parts_x < 1 || size.parts_y < 1) {
        r.error = "There is no map to save";
        return r;
    }
    const ex::PagedSource source(dat_path);
    const int across = (image.cols + size.parts_x - 1) / size.parts_x;
    const int down = (image.rows + size.parts_y - 1) / size.parts_y;
    try {
        for (int py = 0; py < size.parts_y; ++py)
            for (int px = 0; px < size.parts_x; ++px) {
                ex::PagedSpan span;
                span.c0 = px * across;
                span.r0 = py * down;
                span.c1 = std::min(image.cols, span.c0 + across);
                span.r1 = std::min(image.rows, span.r0 + down);
                ex::PagedPixels pixels;
                if (!ex::paged_render(image, source, size.level, span, pixels, worker_count(threads), cancel)) {
                    r.cancelled = true;
                    return r;
                }
                r.pages_missing += static_cast<size_t>(pixels.missing);
                if (image.water) image_apply_water(pixels.rgba.data(), pixels.rgba.size() / 4);
                castlemist::exportgltf::sky::Image img;
                img.width = pixels.width;
                img.height = pixels.height;
                img.rgba = std::move(pixels.rgba);
                // Encoded in memory, then written whole or not at all; a failed write
                // (a full disk) is reported, and the name may hold any character.
                std::string why;
                if (!castlemist::exportgltf::sky::write_png(
                        img, std::filesystem::path(paged_export_part_path(path, size, px, py)), why, cancel, writing)) {
                    r.cancelled = cancel && cancel->load();
                    if (!r.cancelled) r.error = why.empty() ? "The picture could not be written" : "The picture could not be written: " + why;
                    return r;
                }
                ++r.files;
                if (progress) progress(r.files, size.parts());
            }
    } catch (const std::bad_alloc&) {
        r.error = "Not enough memory for a picture this large. Pick a smaller size.";
        return r;
    } catch (const std::exception& e) {
        r.error = e.what();
        return r;
    }
    r.ok = true;
    return r;
}

int paged_export_existing(const std::wstring& path, const PagedExportSize& size) {
    if (size.parts() <= 1) return 0;
    int there = 0;
    for (int py = 0; py < size.parts_y; ++py)
        for (int px = 0; px < size.parts_x; ++px) {
            std::error_code ec;
            there += std::filesystem::exists(std::filesystem::path(paged_export_part_path(path, size, px, py)), ec) ? 1 : 0;
        }
    return there;
}

} // namespace castlemist::ui::shell
