/// @file
/// @brief Tools > Museum behind the shell's window (castlemist/ui/shell_museum.h).

#include "castlemist/ui/shell_museum.h"
#include "castlemist/ui/shell_windows.h"

#include "detail/app_state.h"
#include "detail/texture_gallery.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <cmath>
#include <exception>

namespace castlemist::ui::shell {

using museum::Piece;

namespace {

constexpr UINT_PTR kWatchTimer = 1;
constexpr UINT kWatchMs = 1000;
constexpr uint32_t kAllOfThem = 0x80000000u;   // a piece's key in large_, beside the files
constexpr int kCheckJob = 1, kCardJob = 2, kLoadJob = 1;   // the cards have a worker of their own

ripper::ImageRgba shrunk(const ripper::ImageRgba& p, int box) {
    if (p.w <= box && p.h <= box) return p;
    gallery::Rgba img;
    img.width = p.w;
    img.height = p.h;
    img.px = p.px;
    img = gallery::shrunk(img, box);
    return {img.width, img.height, std::move(img.px)};
}

} // namespace

// ---------------------------------------------------------------- pure --

MuseumPlace museum_place(const std::vector<int>& counts, int cols, int at) {
    MuseumPlace out;
    cols = std::max(1, cols);
    for (const int n : counts) {
        ++out.heads;
        if (at < n) {
            out.rows += at / cols;
            return out;
        }
        at -= n;
        out.rows += (n + cols - 1) / cols;
    }
    return out;
}

int museum_step(const std::vector<int>& counts, int cols, int at, int dx, int dy) {
    int all = 0;
    for (const int n : counts) all += n;
    if (!all) return -1;
    cols = std::max(1, cols);
    if (at < 0) return 0;
    at = std::clamp(at + dx, 0, all - 1);
    for (; dy; dy += dy > 0 ? -1 : 1) {
        // The room it is in: from `begin`, with `n` cards.
        size_t room = 0;
        int begin = 0;
        while (at >= begin + counts[room]) begin += counts[room++];
        const int n = counts[room], in = at - begin, col = in % cols;
        if (dy > 0) {
            if (in / cols < (n - 1) / cols) at = begin + std::min(n - 1, in + cols);
            else if (begin + n < all) at = begin + n + std::min(counts[room + 1] - 1, col);
        } else if (in >= cols) {
            at -= cols;
        } else if (begin > 0) {
            const int before = counts[room - 1], last = (before - 1) / cols * cols;
            at = begin - before + std::min(before - 1, last + col);
        }
    }
    return at;
}

ripper::ImageRgba museum_sheet(const std::vector<ripper::ImageRgba>& pictures, int w, int h) {
    std::vector<const ripper::ImageRgba*> all;
    for (const ripper::ImageRgba& p : pictures)
        if (p.w > 0 && p.h > 0 && p.px.size() >= static_cast<size_t>(p.w) * p.h * 4) all.push_back(&p);
    if (all.empty() || w <= 0 || h <= 0) return {};
    ripper::ImageRgba out{w, h, std::vector<uint8_t>(static_cast<size_t>(w) * h * 4)};
    const int n = static_cast<int>(all.size());
    // As many in a row as makes them largest.
    int cols = 1;
    double best = 0;
    for (int c = 1; c <= n; ++c) {
        const int r = (n + c - 1) / c;
        double least = 1e9;
        for (const ripper::ImageRgba* p : all) least = std::min({least, double(w) / c / p->w, double(h) / r / p->h});
        if (least > best) best = least, cols = c;
    }
    const int rows = (n + cols - 1) / cols;
    constexpr int kGap = 4;
    for (int i = 0; i < n; ++i) {
        const ripper::ImageRgba& p = *all[static_cast<size_t>(i)];
        const int in_row = i / cols == rows - 1 ? n - (rows - 1) * cols : cols;   // the last row stands in the middle
        const int cw = w / cols, ch = h / rows;
        const int bw = std::max(1, cw - (n > 1 ? kGap : 0)), bh = std::max(1, ch - (n > 1 ? kGap : 0));
        double k = std::min(double(bw) / p.w, double(bh) / p.h);
        const bool pixels = k >= 1;
        if (pixels) k = std::min(4.0, std::floor(k));
        const int tw = std::max(1, static_cast<int>(std::lround(p.w * k))), th = std::max(1, static_cast<int>(std::lround(p.h * k)));
        ripper::ImageRgba t = p;
        if (pixels && k > 1) t = ripper::resize_nearest(p, tw, th);
        else if (!pixels) t = shrunk(p, std::max(tw, th));
        const int x0 = (w - in_row * cw) / 2 + i % cols * cw + (cw - t.w) / 2, y0 = i / cols * ch + (ch - t.h) / 2;
        for (int y = std::max(0, -y0); y < t.h && y0 + y < h; ++y)
            for (int x = std::max(0, -x0); x < t.w && x0 + x < w; ++x)
                std::copy_n(t.px.begin() + (static_cast<ptrdiff_t>(y) * t.w + x) * 4, 4, out.px.begin() + (static_cast<ptrdiff_t>(y0 + y) * w + x0 + x) * 4);
    }
    return out;
}

// ---------------------------------------------------------------- tool --

struct MuseumTool::Impl {
    ToolWorker large, cards;
};

MuseumTool::MuseumTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->large.on_timer = [this](UINT_PTR id) { timer(id); };
}
MuseumTool::~MuseumTool() = default;

void MuseumTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

void MuseumTool::start() {
    impl_->large.set_timer(kWatchTimer, kWatchMs);
    check();
}

void MuseumTool::attach(HWND top) {
    if (!surface_) surface_ = ModelSurface::create(top);
    if (surface_ && model_) load();   // it was there first
    emit(View);
}

void MuseumTool::timer(UINT_PTR id) {
    if (id != kWatchTimer) return;
    impl_->large.set_timer(kWatchTimer, kWatchMs);
    if (host_.archive() != archive_) check();
}

/// Which pieces the archive has.
void MuseumTool::check() {
    archive_ = host_.archive();
    const unsigned generation = ++check_gen_;
    files_.clear();
    cards_.clear();
    waiting_.clear();
    large_ = char_editor::RecentCache<std::shared_ptr<const Picture>>(kLargeKept);
    checked_ = false;
    checking_ = !host_.dat_path().empty();
    list();
    pick(-1);
    if (!checking_) return emit(Rows | Status);
    impl_->cards.post(kCheckJob, host_.dat_path(), [this, there = host_.there, generation](Gw2Dat* dat) -> ToolWorker::Done {
        auto out = std::make_shared<std::vector<std::vector<uint32_t>>>();
        for (const Piece& p : museum::pieces()) out->push_back(there(dat, p));
        return [this, out, generation] {
            if (generation != check_gen_) return;
            checking_ = false;
            checked_ = true;
            files_ = std::move(*out);
            for (size_t i = files_.size(); i-- > 0;)
                if (!files_[i].empty()) waiting_.push_back(i);   // the first one is drawn first
            list();
            if (!shown_.empty()) pick(0);
            next_card();
        };
    });
}

void MuseumTool::list() {
    shown_.clear();
    const auto all = museum::pieces();
    for (size_t i = 0; i < files_.size(); ++i)
        if (!files_[i].empty() && (room_ < 0 || static_cast<int>(all[i].room) == room_) && museum::matches(all[i], typed_)) shown_.push_back(i);
    const auto at = std::ranges::find_if(shown_, [&](size_t i) { return static_cast<int>(i) == picked_piece_; });
    picked_card_ = at == shown_.end() ? -1 : static_cast<int>(at - shown_.begin());
    emit(Rows | Status | Detail);
}

std::vector<MuseumTool::SideRow> MuseumTool::side() const {
    std::vector<SideRow> out{{-1, "All rooms", 0, room_ < 0}};
    for (size_t r = 0; r < museum::rooms().size(); ++r) out.push_back({static_cast<int>(r), museum::rooms()[r].name, 0, room_ == static_cast<int>(r)});
    for (size_t i = 0; i < files_.size(); ++i) {
        const Piece& p = museum::pieces()[i];
        if (files_[i].empty() || !museum::matches(p, typed_)) continue;
        ++out[0].count;
        ++out[static_cast<size_t>(p.room) + 1].count;
    }
    return out;
}

void MuseumTool::pick_room(int room) {
    if (room < -1 || room >= static_cast<int>(museum::rooms().size()) || room == room_) return;
    room_ = room;
    list();
}

void MuseumTool::search(const std::string& typed) {
    if (typed == typed_) return;
    typed_ = typed;
    list();
}

std::vector<MuseumTool::RoomRow> MuseumTool::rooms() const {
    std::vector<RoomRow> out;
    int last = -1;
    for (size_t at = 0; at < shown_.size(); ++at) {
        const int room = static_cast<int>(museum::pieces()[shown_[at]].room);
        if (room != last) {
            const museum::RoomText& t = museum::rooms()[static_cast<size_t>(room)];
            out.push_back({t.name, t.about, {}});
            last = room;
        }
        out.back().cards.push_back(at);
    }
    return out;
}

std::vector<int> MuseumTool::counts() const {
    std::vector<int> out;
    for (const RoomRow& r : rooms()) out.push_back(static_cast<int>(r.cards.size()));
    return out;
}

MuseumTool::Card MuseumTool::card(size_t at) const {
    if (at >= shown_.size()) return {};
    const Piece& p = museum::pieces()[shown_[at]];
    return {p.title, museum::sure_word(p.sure)};
}

const MuseumTool::Picture* MuseumTool::card_picture(size_t at) const {
    if (at >= shown_.size()) return nullptr;
    const auto it = cards_.find(shown_[at]);
    return it == cards_.end() ? nullptr : &it->second;
}

void MuseumTool::next_card() {
    if (drawing_ || waiting_.empty()) return;
    // What is on show first.
    auto at = std::prev(waiting_.end());
    for (const size_t i : shown_)
        if (const auto it = std::ranges::find(waiting_, i); it != waiting_.end()) {
            at = it;
            break;
        }
    const size_t i = *at;
    waiting_.erase(at);
    drawing_ = true;
    const Piece& p = museum::pieces()[i];
    impl_->cards.post(kCardJob, host_.dat_path(),
                      [this, i, &p, files = files_[i], draw = host_.picture, generation = check_gen_](Gw2Dat* dat) -> ToolWorker::Done {
        auto card = std::make_shared<Picture>();
        std::shared_ptr<const Picture> map;   // kept: a map takes long to draw
        try {
            std::vector<Picture> all;
            std::string note;
            for (const uint32_t file : files) {
                Picture one = draw(dat, p.kind, file, p.kind == museum::Kind::Map ? kLargeSide : 2 * kCardH, note);
                if (p.kind == museum::Kind::Map && !one.px.empty()) map = std::make_shared<Picture>(one);
                all.push_back(std::move(one));
            }
            *card = museum_sheet(all, 2 * kCardW, 2 * kCardH);   // twice the size, for a screen with large text
        } catch (const std::exception&) {   // it stays without a picture
        }
        return [this, i, card, map, file = files.front(), generation] {
            drawing_ = false;
            if (generation == check_gen_) {
                cards_[i] = std::move(*card);
                if (map) large_.put(file, map);
                if (const auto it = std::ranges::find(shown_, i); it != shown_.end() && on_card) on_card(static_cast<size_t>(it - shown_.begin()));
            }
            next_card();
            emit(Status);
        };
    });
}

// ------------------------------------------------------------- the picked --

const Piece* MuseumTool::piece() const { return picked_piece_ < 0 ? nullptr : &museum::pieces()[static_cast<size_t>(picked_piece_)]; }

void MuseumTool::pick(int at) {
    const int was = picked_piece_;
    picked_card_ = at >= 0 && static_cast<size_t>(at) < shown_.size() ? at : -1;
    picked_piece_ = picked_card_ < 0 ? -1 : static_cast<int>(shown_[static_cast<size_t>(picked_card_)]);
    if (was == picked_piece_ && was >= 0) return emit(Detail);
    picked_ = {};
    show_picked();
    load();
}

void MuseumTool::show_picked() {
    const Piece* p = piece();
    if (!p) {
        picked_ = {};
        return emit(Detail);
    }
    const std::vector<uint32_t>& files = files_[static_cast<size_t>(picked_piece_)];
    Picked& out = picked_;
    out.any = true;
    out.title = p->title;
    out.about = p->about;
    out.sure = museum::sure_word(p->sure);
    out.sure_text = museum::sure_text(p->sure);
    out.kind = p->kind;
    if (out.files != files.size()) out.at = files.size() > 1 ? files.size() : 0;   // several: all of them first
    out.files = files.size();
    const uint32_t file = file_on_show();
    const std::string n = std::to_string(files.size());
    out.step = files.size() < 2 ? "" : file ? std::to_string(out.at + 1) + " of " + n : "All " + n;
    out.line = (file ? std::string(museum::kind_word(p->kind)) + " " + std::to_string(file) : n + " pictures") + " \xC2\xB7 " +
               museum::rooms()[static_cast<size_t>(p->room)].name;
    out.open = p->kind == museum::Kind::Map ? "Open in the Map Window" : file ? "Open the file" : "Open the first file";
    emit(Detail);
}

uint32_t MuseumTool::file_on_show() const {
    const std::vector<uint32_t>& files = files_[static_cast<size_t>(picked_piece_)];
    return picked_.at < files.size() ? files[picked_.at] : 0;
}

void MuseumTool::step_file(int by) {
    if (picked_.files < 2) return;
    const auto n = static_cast<int>(picked_.files) + 1;   // and all of them
    picked_.at = static_cast<size_t>(((static_cast<int>(picked_.at) + by) % n + n) % n);
    show_picked();
    load();
}

void MuseumTool::load() {
    const unsigned generation = ++load_gen_;
    loading_ = false;
    model_.reset();
    large_now_.reset();
    note_.clear();
    if (surface_) surface_->set_model(nullptr);
    const Piece* p = piece();
    if (!p) return emit(View | Status);
    const std::vector<uint32_t>& all = files_[static_cast<size_t>(picked_piece_)];
    const uint32_t one = file_on_show(), file = one ? one : all.front();
    const uint32_t key = one ? one : kAllOfThem | static_cast<uint32_t>(picked_piece_);
    if (const auto* there = large_.find(key)) {
        large_now_ = *there;
        return emit(View | Status);
    }
    loading_ = true;
    emit(View | Status);
    if (p->kind == museum::Kind::Model) {
        impl_->large.post(kLoadJob, host_.dat_path(), [this, file, model = host_.model, plain = p->plain, generation](Gw2Dat* dat) -> ToolWorker::Done {
            auto got = std::make_shared<Answer>();
            try {
                *got = model(dat, file);
            } catch (const std::exception& e) {
                got->model.reset();
                got->note = std::string("The model did not open: ") + e.what();
            }
            if (plain) got->clip = -1, got->lo = got->hi = {};
            return [this, got, plain, generation] {
                if (generation != load_gen_) return;
                loading_ = false;
                model_ = got->model;
                note_ = model_ ? "" : got->note.empty() ? "The model did not open." : got->note;
                if (surface_ && model_) {
                    surface_->set_model(model_);
                    surface_->set_mode(!plain && surface_->shader_available() ? ModelSurface::Mode::Shader : ModelSurface::Mode::Full);
                    if (got->lo != got->hi) surface_->frame_box(got->lo.data(), got->hi.data());
                    if (got->clip >= 0 && got->clip < surface_->clip_count()) surface_->play_clip(got->clip);
                }
                emit(View | Status);
            };
        });
        return;
    }
    impl_->large.post(kLoadJob, host_.dat_path(), [this, files = one ? std::vector<uint32_t>{one} : all, key, kind = p->kind, draw = host_.picture, generation, archive = check_gen_](Gw2Dat* dat) -> ToolWorker::Done {
        auto got = std::make_shared<Picture>();
        std::string note;
        try {
            std::vector<Picture> each;
            int longest = 1;
            for (const uint32_t f : files) {
                each.push_back(draw(dat, kind, f, kLargeSide, note));
                longest = std::max({longest, each.back().w, each.back().h});
            }
            // Small ones on a small sheet: the window enlarges it.
            const int side = std::min(kLargeSide, longest * 4 * static_cast<int>(std::ceil(std::sqrt(double(files.size())))));
            *got = files.size() == 1 ? std::move(each.front()) : museum_sheet(each, side, side);
        } catch (const std::exception& e) {
            note = std::string("It did not open: ") + e.what();
        }
        return [this, got, key, generation, archive, note] {
            if (!got->px.empty() && archive == check_gen_) large_.put(key, got);
            if (generation != load_gen_) return;
            loading_ = false;
            if (!got->px.empty()) large_now_ = got;
            else note_ = note.empty() ? "The picture did not open." : note;
            emit(View | Status);
        };
    });
}

void MuseumTool::open() {
    const Piece* p = piece();
    if (!p) return;
    const uint32_t one = file_on_show(), file = one ? one : files_[static_cast<size_t>(picked_piece_)].front();
    if (p->kind == museum::Kind::Map) host_.open_map(file);
    else host_.open_file(file);
}

std::string MuseumTool::view_text() const {
    if (has_view() || large_now_) return {};
    if (picked_piece_ < 0) return shown_.empty() ? "" : "Click a piece to see it large.";
    if (loading_) return picked_.kind == museum::Kind::Map ? "Drawing the map..." : "Loading...";
    if (model_ && !surface_) return "The 3D view could not be opened on this computer.";
    return note_;
}

// --------------------------------------------------------------- the rest --

std::string MuseumTool::status() const {
    if (checking_) return "Looking in your game files...";
    if (!checked_) return {};
    const size_t gone = static_cast<size_t>(std::ranges::count_if(files_, [](const auto& f) { return f.empty(); }));
    const size_t all = files_.size() - gone;
    std::string out = std::to_string(shown_.size()) + (shown_.size() == 1 ? " piece" : " pieces");
    if (shown_.size() != all) out += " of " + std::to_string(all);
    if (gone) out += " \xC2\xB7 " + std::to_string(gone) + (gone == 1 ? " is" : " are") + " not in your game files";
    if (!waiting_.empty() || drawing_) out += " \xC2\xB7 drawing the pictures...";
    return out;
}

std::string MuseumTool::empty_text() const {
    if (checking_) return "Looking in your game files...";
    if (!checked_) return needs_dat();
    if (std::ranges::all_of(files_, [](const auto& f) { return f.empty(); })) return "Your game files have none of the pieces.";
    return "Nothing matches.";
}

} // namespace castlemist::ui::shell
