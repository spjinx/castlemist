/// @file
/// @brief Tools > Search by picture (castlemist/ui/shell_picture_search.h): the window's model.

#include "castlemist/ui/shell_picture_search.h"
#include "castlemist/ui/shell_windows.h"

#include "detail/app_state.h"
#include "detail/homestead_open.h"
#include "detail/texture_gallery.h"
#include "detail/tool_worker.h"
#include "detail/what_uses.h"

#include <algorithm>
#include <exception>

#include "castlemist/db/index_db.h"
#include "castlemist/format/sdk_image.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_dye_helper.h"

namespace castlemist::ui::shell {
namespace {

using extract::PictureAnswer;
using extract::PicturePixels;
using extract::PicturePrints;
using extract::PrintState;

constexpr int kPictureJob = 1, kSearchJob = 2, kSmallJob = 3;
constexpr UINT_PTR kWatchTimer = 1, kProgressTimer = 2, kCropTimer = 3, kNameTimer = 4, kSmallTimer = 5;
constexpr UINT kWatchMs = 500, kProgressMs = 200, kCropMs = 120, kNameMs = 600, kSmallMs = 30;
constexpr int kNameTries = 60;       // a name that never comes is not asked for ever
constexpr int kLikeSide = 1024;      // of a texture of the archive
constexpr size_t kSmallBatch = 6;
constexpr size_t kSmallKept = 400;
constexpr size_t kMostGroups = 60;
constexpr size_t kMostBelongs = 12;

std::string counted(size_t n, const char* one, const char* many) { return format_count(n) + " " + (n == 1 ? one : many); }

std::string file_size_line(const PicturePrints::Row& r) {
    return std::to_string(r.width) + " x " + std::to_string(r.height) + (r.format[0] ? std::string(", ") + r.format.data() : std::string());
}

} // namespace

std::filesystem::path picture_prints_file() {
    const std::wstring index = db::path();
    return index.empty() ? std::filesystem::path() : std::filesystem::path(index).parent_path() / L"gw2_picture_prints.bin";
}

void accept_picture_drop(HWND wnd, std::function<void(const std::wstring&)> dropped) {
    accept_file_drops(wnd, [dropped = std::move(dropped)](const std::vector<std::wstring>& files) {
        if (!files.empty()) dropped(files.front());
    });
}
void refuse_picture_drop(HWND wnd) { refuse_file_drops(wnd); }

std::string about_reading(uint64_t bytes) {
    // From a fast disk with a free processor to a slower PC: docs/research/gw2-picture-search.md.
    constexpr double kFast = 250e6 * 60, kSlow = 80e6 * 60;   // bytes a minute
    const auto minutes = [&](double speed) { return std::max(1, static_cast<int>(static_cast<double>(bytes) / speed + 0.5)); };
    const int least = minutes(kFast), most = minutes(kSlow);
    if (static_cast<double>(bytes) < kSlow / 3) return "less than a minute";
    return least == most ? "about " + counted(static_cast<size_t>(least), "minute", "minutes") : std::to_string(least) + " to " + std::to_string(most) + " minutes";
}

// --------------------------------------------------------------- the window --

struct PictureSearchTool::Impl {
    std::shared_ptr<std::atomic<bool>> stop_scan = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::atomic<bool>> stop_search = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::atomic<float>> progress = std::make_shared<std::atomic<float>>(0.0f);
    ToolWorker worker, small;
    static void fresh(std::shared_ptr<std::atomic<bool>>& stop) {
        *stop = true;
        stop = std::make_shared<std::atomic<bool>>(false);
    }
    ~Impl() { *stop_scan = *stop_search = true; }
};

PictureSearchTool::Host PictureSearchTool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.archive = [] { return archive_generation(); };
    h.revision = [] { return db::bound_archive(); };
    h.index = [] { return readable_index(); };
    h.entries = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.mft_data_list : SharedList<MftData>(); };
    h.textures = [] { return indexed_pictures(); };
    h.file = [] { return picture_prints_file(); };
    h.file_ids = [](uint32_t base) { return g_app && g_app->dat_loaded ? get_by_file_id(g_app->data_gw2, base) : std::vector<uint32_t>(); };
    h.name = [](uint32_t base, bool fetch) { return row_name(base, fetch); };
    h.belongs = [](const std::vector<uint32_t>& files, bool& waiting) { return what_uses(files, waiting); };
    h.decode = picture_decoder();
    h.open = [](uint32_t base) {
        if (base_exists(base)) open_entry(base - 1);
    };
    return h;
}

PictureSearchTool::PictureSearchTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR id) { timer(id); };
}
PictureSearchTool::~PictureSearchTool() = default;

void PictureSearchTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

void PictureSearchTool::clear() {
    ++generation_;
    Impl::fresh(impl_->stop_scan);
    prints_ = std::make_shared<PicturePrints>();
    missing_ = 0;
    missing_bytes_ = 0;
    scan_error_.clear();
    small_.clear();
    small_order_.clear();
    clear_answer();
}

void PictureSearchTool::clear_answer() {
    ++search_generation_;
    Impl::fresh(impl_->stop_search);
    searching_ = false;
    answer_ = {};
    picked_ = {};
    wanted_.clear();
    drawing_ = false;
    names_wanted_ = false;
    name_tries_ = 0;
}

// ---------------------------------------------------------- the descriptions --

void PictureSearchTool::start() {
    clear();
    if (like_) close_picture();   // a texture of the archive that was open
    archive_ = host_.archive();
    index_ = host_.index();
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
    state_ = host_.dat_path().empty() ? State::NoArchive : !index_ || host_.revision().empty() ? State::NoIndex : State::Reading;
    emit(Results | Detail | Status);
    if (state_ != State::Reading) return;
    impl_->worker.run([this, generation = generation_, file = host_.file(), entries = host_.entries(), textures = host_.textures]() -> ToolWorker::Done {
        auto prints = std::make_shared<PicturePrints>();
        size_t missing = 0;
        uint64_t bytes = 0;
        try {
            extract::load_picture_prints(*prints, file);
            for (uint32_t base : extract::keep_current(*prints, entries, textures())) ++missing, bytes += entries[base - 1].size;
        } catch (const std::exception&) {   // out of memory: as if there were none
            prints = std::make_shared<PicturePrints>();
        }
        return [this, generation, prints, missing, bytes] {
            if (generation == generation_) took(prints, missing, bytes);
        };
    });
}

void PictureSearchTool::took(std::shared_ptr<PicturePrints> prints, size_t missing, uint64_t bytes) {
    clear_answer();   // its places are of the old ones
    prints_ = std::move(prints);
    missing_ = missing;
    missing_bytes_ = bytes;
    state_ = prints_->ready() ? State::Ready : State::Ask;
    emit(Results | Detail | Status);
    search();
}

void PictureSearchTool::scan() {
    if (state_ != State::Ask && state_ != State::Ready) return;
    if (!same_archive()) return start();
    state_ = State::Scanning;
    scan_error_.clear();
    Impl::fresh(impl_->stop_scan);
    impl_->progress = std::make_shared<std::atomic<float>>(0.0f);
    impl_->worker.set_timer(kProgressTimer, kProgressMs);
    emit(Status);
    extract::DescribeInput in;
    in.dat_path = host_.dat_path();
    in.entries = host_.entries();
    in.decode = host_.decode;
    impl_->worker.run([this, generation = generation_, in = std::move(in), had = prints_, textures = host_.textures, file = host_.file(),
                       revision = host_.revision(), stop = impl_->stop_scan, progress = impl_->progress]() mutable -> ToolWorker::Done {
        auto prints = std::make_shared<PicturePrints>();
        std::string error, unsaved;
        size_t missing = 0;
        uint64_t bytes = 0;
        try {
            *prints = *had;   // the old ones answer meanwhile
            had.reset();
            const std::vector<uint32_t> all = textures();
            in.todo = extract::keep_current(*prints, in.entries, all);
            prints->archive = revision;
            extract::describe_and_keep(in, *prints, file, *stop, error, unsaved, [&](size_t done, size_t of) {
                *progress = of ? static_cast<float>(done) / static_cast<float>(of) : 1.0f;
            });
            for (uint32_t base : extract::keep_current(*prints, in.entries, all)) ++missing, bytes += in.entries[base - 1].size;
        } catch (const std::exception&) {
            error = "There is not enough memory.";
        }
        if (error.empty() && !unsaved.empty()) error = "What was read could not be kept for the next time: " + unsaved;
        return [this, generation, prints, missing, bytes, error] {
            if (generation != generation_) return;
            took(prints, missing, bytes);
            scan_error_ = error;
            emit(Status);
        };
    });
}

void PictureSearchTool::stop() {
    if (state_ != State::Scanning) return;
    *impl_->stop_scan = true;
    emit(Status);
}

float PictureSearchTool::progress() const { return state_ == State::Scanning ? impl_->progress->load() : -1.0f; }

std::string PictureSearchTool::prints_line() const {
    std::string out;
    switch (state_) {
    case State::NoArchive: return needs_dat();
    case State::NoIndex: return needs_index();
    case State::Reading: return "Getting ready...";
    case State::Scanning:
        return *impl_->stop_scan ? "Stopping..." : "Reading the game's pictures: " + std::to_string(static_cast<int>(progress() * 100)) + " %. You can go on working.";
    case State::Ask:
        out = "Castlemist has to look at every picture in Gw2.dat once. That takes " + about_reading(missing_bytes_) +
              ". You can stop it and go on later. After a game update it only reads what is new.";
        break;
    case State::Ready:
        if (missing_)
            out = counted(missing_, "picture was", "pictures were") + " not read yet, so " + (missing_ == 1 ? "it is" : "they are") +
                  " not found. Reading " + (missing_ == 1 ? "it" : "them") + " takes " + about_reading(missing_bytes_) + ".";
        break;
    }
    if (!scan_error_.empty()) out += (out.empty() ? "" : " ") + scan_error_;
    return out;
}

// ------------------------------------------------------------- the picture --

void PictureSearchTool::take_picture(std::function<PicturePixels(std::string&)> read, bool archive) {
    const unsigned mine = ++picture_generation_;
    reading_picture_ = true;
    picture_error_.clear();
    emit(Picture | Status);
    impl_->worker.run([this, mine, archive, read = std::move(read)]() -> ToolWorker::Done {
        auto picture = std::make_shared<PicturePixels>();
        std::string error;
        try {
            *picture = read(error);
        } catch (const std::exception&) {
            *picture = {};
            error = "There is not enough memory for this picture.";
        }
        return [this, mine, archive, picture, error] {
            if (mine != picture_generation_) return;   // another came meanwhile, or it was closed
            reading_picture_ = false;
            picture_error_ = error;
            if (picture->rgba.empty()) {
                if (archive) like_ = 0;
                return emit(Picture | Status);   // the one before stays
            }
            if (!archive) like_ = 0;
            picture_ = picture;
            ++picture_version_;
            crop_ = {};
            emit(Picture | Status);
            search();
        };
    });
}

void PictureSearchTool::open_file(const std::wstring& path) {
    take_picture([path](std::string& error) { return read_picture(picture_file_bytes(path), error); }, false);
}
void PictureSearchTool::open_bytes(std::vector<uint8_t> bytes) {
    take_picture([bytes = std::move(bytes)](std::string& error) { return read_picture(bytes, error); }, false);
}

void PictureSearchTool::paste(HWND owner) {
    std::vector<uint8_t> bytes = clipboard_picture(owner);
    if (!bytes.empty()) return open_bytes(std::move(bytes));
    picture_error_ = "There is no picture to paste. Copy one first.";
    emit(Picture | Status);
}

void PictureSearchTool::like(uint32_t base) {
    const SharedList<MftData> entries = host_.entries();
    if (!base || base > entries.size()) return;
    like_ = base;
    take_picture([dat = host_.dat_path(), e = entries[base - 1], decode = host_.decode](std::string& error) {
        PicturePixels p = read_texture(dat, e, decode, kLikeSide);
        if (p.rgba.empty()) error = "Castlemist cannot show this file as a picture.";
        return p;
    }, true);
}

void PictureSearchTool::close_picture() {
    ++picture_generation_;
    reading_picture_ = false;
    picture_ = std::make_shared<PicturePixels>();
    ++picture_version_;
    crop_ = {};
    picture_error_.clear();
    like_ = 0;
    clear_answer();
    emit(Picture | Results | Detail | Status);
}

std::string PictureSearchTool::picture_line() const {
    if (reading_picture_) return "Opening the picture...";
    if (!picture_error_.empty()) return picture_error_;
    if (!has_picture()) return {};
    std::string out = std::to_string(picture_->width) + " x " + std::to_string(picture_->height);
    if (crop_ == extract::CropBox{}) return out;
    const auto part = [](double a, double b, int n) { return std::to_string(std::max(1, static_cast<int>(std::abs(b - a) * n + 0.5))); };
    return out + ", the box is " + part(crop_.x0, crop_.x1, picture_->width) + " x " + part(crop_.y0, crop_.y1, picture_->height);
}

void PictureSearchTool::set_crop(const extract::CropBox& box) {
    if (!has_picture() || box == crop_) return;
    crop_ = box;
    emit(Picture);
    impl_->worker.set_timer(kCropTimer, kCropMs);
}

// ------------------------------------------------------------- the results --

void PictureSearchTool::search() {
    clear_answer();
    if (!has_picture() || !prints_->ready()) return emit(Results | Detail | Status);
    searching_ = true;
    emit(Results | Detail | Status);
    impl_->worker.post(kSearchJob, "", [this, mine = search_generation_, picture = picture_, crop = crop_, prints = prints_, stop = impl_->stop_search](Gw2Dat*) -> ToolWorker::Done {
        auto answer = std::make_shared<PictureAnswer>();
        try {
            const PicturePixels part = extract::crop_picture(picture->view(), crop);
            *answer = extract::find_picture(*prints, part.view(), kMostGroups, stop.get());
        } catch (const std::exception&) {   // out of memory: no answer
        }
        return [this, mine, answer] {
            if (mine != search_generation_ || answer->state == PictureAnswer::State::Stopped) return;
            searching_ = false;
            answer_ = std::move(*answer);
            picked_ = {};
            if (answer_.sure) picked_.card = 0;
            show_picked();
            emit(Results | Detail | Status);
        };
    });
}

std::string PictureSearchTool::answer_line() const {
    if (!has_picture()) return {};
    if (searching_) return "Looking...";
    const PicturePrints::Row* own = like_ ? prints_->find(like_) : nullptr;
    if (own && own->state == PrintState::LeftOut) return "This file is a normal map or a mask. Castlemist does not compare those.";
    switch (answer_.state) {
    case PictureAnswer::State::OneColour: return "There is only one color here. Pick a part with more to see.";
    case PictureAnswer::State::Nothing:
        return std::string("Nothing in the game looks like this.") +
               (crop_ == extract::CropBox{} ? " Is there more in the picture than you look for? Then draw a box around that part." : " Try a box that fits closer.");
    case PictureAnswer::State::Found:
        if (own && crop_ == extract::CropBox{} && answer_.sure) {   // the first is the file itself
            if (answer_.groups.size() == 1) return "Nothing else in the game looks like this.";
            return answer_.sure == 1 ? "This one, and what looks a little like it." : "The first " + std::to_string(answer_.sure) + " are most likely the same.";
        }
        if (!answer_.sure && answer_.plain) return "There is too little to see here to be sure. These look like it.";
        if (!answer_.sure) return "No sure match. These only look a little like it.";
        return answer_.sure == 1 ? "This is most likely it." : "It is most likely one of the first " + std::to_string(answer_.sure) + ".";
    default: return {};
    }
}

std::string PictureSearchTool::file_label(uint32_t base) const {
    const std::vector<uint32_t> ids = host_.file_ids(base);
    return ids.empty() ? "Base ID " + std::to_string(base) : "File " + std::to_string(ids.front());
}

RowName PictureSearchTool::name_of(size_t card, bool fetch) {
    RowName best;
    for (const extract::PictureHit& h : answer_.groups[card].files) {
        RowName n = host_.name(row(h).base, fetch);
        best.pending |= n.pending;
        if (n.pending || n.text.empty()) continue;
        const bool sure = !n.guess && !n.folder;
        if (best.text.empty() || (sure && best.guess)) best.text = n.text, best.guess = !sure;
        if (sure) break;
    }
    if (best.pending && name_tries_ < kNameTries && !names_wanted_) {
        names_wanted_ = true;
        impl_->worker.set_timer(kNameTimer, kNameMs);
    }
    return best;
}

PictureSearchTool::Card PictureSearchTool::card(size_t at) {
    Card c;
    if (at >= answer_.groups.size()) return c;
    const extract::PictureGroup& g = answer_.groups[at];
    const PicturePrints::Row& first = row(g.files.front());
    const RowName n = name_of(at, true);
    c.name = n.text.empty() ? file_label(first.base) : n.text;
    c.guess = n.guess;
    c.size = file_size_line(first);
    c.alike = std::to_string(extract::alike_percent(g.sure, g.distance)) + " %";
    if (g.files.size() > 1) c.files = format_count(g.files.size()) + " files";
    c.same = g.sure;
    return c;
}

const ripper::ImageRgba* PictureSearchTool::small_picture(size_t at, int side) {
    if (at >= answer_.groups.size()) return nullptr;
    if (std::exchange(small_side_, side) != side) {
        small_.clear();
        small_order_.clear();
    }
    const uint32_t base = row(answer_.groups[at].files.front()).base;
    if (const auto it = small_.find(base); it != small_.end()) {
        small_order_.splice(small_order_.begin(), small_order_, it->second.place);
        return it->second.picture.px.empty() ? nullptr : &it->second.picture;
    }
    if (wanted_.empty() && !drawing_) impl_->worker.set_timer(kSmallTimer, kSmallMs);
    wanted_.push_back(at);
    return nullptr;
}

void PictureSearchTool::draw_more() {
    if (drawing_) return;
    std::ranges::sort(wanted_, std::greater<>());   // from the top down
    struct Wanted {
        size_t card = 0;
        uint32_t base = 0;
        MftData entry{};
        ripper::ImageRgba picture;
    };
    auto batch = std::make_shared<std::vector<Wanted>>();
    const SharedList<MftData> entries = wanted_.empty() ? SharedList<MftData>() : host_.entries();
    while (!wanted_.empty() && batch->size() < kSmallBatch) {
        const size_t at = wanted_.back();
        wanted_.pop_back();
        if (at >= answer_.groups.size()) continue;
        const uint32_t base = row(answer_.groups[at].files.front()).base;
        if (small_.contains(base)) {
            if (on_card) on_card(at);
        } else if (base <= entries.size() && std::ranges::find(*batch, base, &Wanted::base) == batch->end()) {
            batch->push_back({at, base, entries[base - 1], {}});
        }
    }
    if (batch->empty()) return;
    drawing_ = true;
    impl_->small.post(kSmallJob, "", [this, batch, side = small_side_, dat = host_.dat_path(), decode = host_.decode, mine = search_generation_](Gw2Dat*) -> ToolWorker::Done {
        for (Wanted& w : *batch) {
            try {
                PicturePixels p = at_most(read_texture(dat, w.entry, decode, side), side);
                w.picture = {p.width, p.height, std::move(p.rgba)};
            } catch (const std::exception&) {   // it stays without one
            }
        }
        return [this, batch, side, mine] {
            if (mine != search_generation_) return;
            drawing_ = false;
            if (side != small_side_) return draw_more();
            for (Wanted& w : *batch) {
                if (small_.contains(w.base)) continue;
                small_order_.push_front(w.base);
                small_[w.base] = {std::move(w.picture), small_order_.begin()};
            }
            while (small_.size() > kSmallKept) {
                small_.erase(small_order_.back());
                small_order_.pop_back();
            }
            for (const Wanted& w : *batch)
                if (on_card) on_card(w.card);
            if (picked_.card >= 0) emit(Detail);   // it shows the same picture
            draw_more();
        };
    });
}

void PictureSearchTool::show_picked() {
    const int card = picked_.card;
    picked_ = {};
    if (card < 0 || static_cast<size_t>(card) >= answer_.groups.size()) return;
    picked_.card = card;
    const extract::PictureGroup& g = answer_.groups[static_cast<size_t>(card)];
    const RowName n = name_of(static_cast<size_t>(card), true);
    picked_.title = n.text.empty() ? file_label(row(g.files.front()).base) : (n.guess ? "~ " : "") + n.text;
    picked_.line = std::to_string(extract::alike_percent(g.sure, g.distance)) + " % alike";
    std::vector<uint32_t> ids;
    for (const extract::PictureHit& h : g.files) {
        const std::vector<uint32_t> of = host_.file_ids(row(h).base);
        ids.insert(ids.end(), of.begin(), of.end());
        picked_.files.push_back({row(h).base, file_label(row(h).base), file_size_line(row(h))});
    }
    bool waiting = false;
    picked_.belongs = host_.belongs(ids, waiting);
    if (picked_.belongs.size() > kMostBelongs) {
        const size_t more = picked_.belongs.size() - kMostBelongs;
        picked_.belongs.resize(kMostBelongs);
        picked_.belongs.push_back("and " + format_count(more) + " more");
    }
    if (waiting && picked_.belongs.empty()) picked_.belongs.push_back("Looking up what it belongs to...");
    if (waiting && name_tries_ < kNameTries && !names_wanted_) {
        names_wanted_ = true;
        impl_->worker.set_timer(kNameTimer, kNameMs);
    }
}

void PictureSearchTool::pick(int card) {
    picked_.card = card;
    show_picked();
    emit(Detail);
}

// Only while the ids are of the archive that is open: another one starts again in a moment.
void PictureSearchTool::open(size_t at) {
    if (at < picked_.files.size() && same_archive()) host_.open(picked_.files[at].base);
}

std::string PictureSearchTool::status() const {
    if (answer_.compared && !searching_) return "Compared with " + format_count(answer_.compared) + " pictures of the game.";
    return prints_->ready() ? format_count(prints_->ready()) + " pictures of the game are ready to compare." : std::string();
}

void PictureSearchTool::timer(UINT_PTR id) {
    switch (id) {
    case kProgressTimer:
        if (state_ != State::Scanning) return;
        impl_->worker.set_timer(kProgressTimer, kProgressMs);
        return emit(Status);
    case kCropTimer: return search();
    case kSmallTimer: return draw_more();
    case kNameTimer:
        ++name_tries_;
        names_wanted_ = false;
        for (size_t i = 0; i < count(); ++i)
            if (on_card) on_card(i);
        show_picked();
        return emit(Detail);
    case kWatchTimer:
        if (!same_archive()) return start();
        impl_->worker.set_timer(kWatchTimer, kWatchMs);
        return;
    default: return;
    }
}

} // namespace castlemist::ui::shell
