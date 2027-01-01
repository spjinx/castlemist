/// @file
/// @brief The "Tooltip" card behind the shell's windows (castlemist/ui/shell_tooltip.h).

#include "castlemist/ui/shell_tooltip.h"

#include "detail/app_state.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <cmath>
#include <set>

#include "castlemist/extract/evade_times.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ui/shell_bridge.h"

namespace castlemist::ui::shell {

namespace {

constexpr int kMakeJob = 1, kFreeJob = 2;
constexpr size_t kIconsKept = 400;

TooltipChoice g_choice;                    // UI thread
std::vector<TooltipCard*> g_cards;         // UI thread

} // namespace

const TooltipChoice& tooltip_choice() { return g_choice; }

void set_tooltip_choice(const TooltipChoice& choice) {
    if (choice == g_choice) return;
    g_choice = choice;
    for (TooltipCard* c : std::vector<TooltipCard*>(g_cards))
        if (std::find(g_cards.begin(), g_cards.end(), c) != g_cards.end()) c->ask();
}

// -------------------------------------------------------------------- card --

struct TooltipCard::Impl {
    /// The worker's alone.
    struct Kept {
        uint64_t archive = 0;
        Host::Book book;
    };
    std::shared_ptr<Kept> kept = std::make_shared<Kept>();
    ToolWorker worker;   // last: its jobs use the rest
};

TooltipCard::Host TooltipCard::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.archive = [] { return archive_generation(); };
    h.read = [](Gw2Dat* dat) {
        Host::Book book;
        if (!dat) return book;
        const auto bytes = [dat](uint32_t file) -> std::vector<uint8_t> {
            const uint32_t base = get_by_base_id(*dat, file);
            if (base == 0 || base > dat->mft_data_list.size()) return {};
            const MftData& e = dat->mft_data_list[base - 1];
            return cntc::decompress_cntc(read_entry_bytes(dat->file_info.file_path, e), e.compression_flag != 0);
        };
        auto packs = tooltip::read_packs(bytes);
        if (packs.empty()) return book;
        book.tips = std::make_unique<tooltip::Tooltips>(std::move(packs), 0, cmap::text_source_of(*dat));
        if (const auto tpl = tpl::get_or_auto_load()) book.evade = extract::evade_times(bytes(extract::kSequencesFile), *tpl);
        return book;
    };
    h.icon = [](Gw2Dat* dat, uint32_t file, int side) { return dat ? char_editor::read_icon(*dat, {file}, side) : Icon{}; };
    return h;
}

TooltipCard::TooltipCard(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) { g_cards.push_back(this); }
TooltipCard::~TooltipCard() { std::erase(g_cards, this); }

const TooltipCard::Icon* TooltipCard::icon(uint32_t file) const {
    const auto it = icons_.find(file);
    return it == icons_.end() || it->second.rgba.empty() ? nullptr : &it->second;
}

void TooltipCard::set_icon_side(int side) {
    if (std::exchange(icon_side_, side) == side) return;
    icons_.clear();
    if (type_) ask();
}

void TooltipCard::set_state(State s) {
    state_ = s;
    if (on_change) on_change();
}

void TooltipCard::show(uint32_t type, const cschema::ContentObjectId& object) {
    if (type == type_ && object == object_ && state_ != State::None && state_ != State::Error) return;
    type_ = tooltip::Tooltips::has_tooltip(type) ? type : 0;
    object_ = object;
    ask();
}

void TooltipCard::clear() {
    type_ = 0;
    ++generation_;
    ready_ = false;
    tip_ = {};
    icons_.clear();
    // Freed on the worker: a million objects take a while.
    impl_->worker.post(kFreeJob, "", [kept = impl_->kept](Gw2Dat*) -> ToolWorker::Done {
        *kept = {};
        return {};
    });
    set_state(State::None);
}

void TooltipCard::ask() {
    ++generation_;
    if (!type_) return set_state(State::None);
    if (!g_choice.open) return set_state(State::Folded);
    const std::string path = host_.dat_path();
    if (path.empty()) return set_state(State::Error);
    if (const uint64_t archive = host_.archive(); archive != archive_) {
        archive_ = archive;
        ready_ = false;
        icons_.clear();
    }
    if (icons_.size() > kIconsKept) icons_.clear();
    std::set<uint32_t> have;
    for (const auto& [file, icon] : icons_) have.insert(file);
    impl_->worker.post(kMakeJob, path,
                       [this, kept = impl_->kept, archive = host_.archive(), read = host_.read, icon = host_.icon, side = icon_side_, object = object_,
                        choice = g_choice, have = std::move(have), generation = generation_](Gw2Dat* dat) -> ToolWorker::Done {
                           auto tip = std::make_shared<tooltip::Tooltip>();
                           auto icons = std::make_shared<std::map<uint32_t, Icon>>();
                           if (kept->archive != archive || !kept->book.tips) {
                               *kept = {};
                               kept->book = read(dat);
                               kept->archive = archive;
                           }
                           if (kept->book.tips) {
                               tooltip::Options o;
                               o.mode = choice.mode;
                               o.numbers = choice.numbers;
                               o.evade = kept->book.evade;
                               *tip = kept->book.tips->make_in(object.pack_file_id, object.offset, o);
                               std::set<uint32_t> files{tip->icon};
                               for (const tooltip::Line& l : tip->lines) files.insert(l.icon);
                               for (const uint32_t f : files)
                                   if (f && !have.contains(f)) icons->emplace(f, icon(dat, f, side));
                           }
                           return [this, tip, icons, generation] {
                               if (generation != generation_) return;
                               ready_ = true;
                               tip_ = std::move(*tip);
                               icons_.merge(*icons);
                               set_state(tip_.found ? State::Ready : State::Error);
                           };
                       });
    // Once the packs are read an answer takes a moment: what was on show stays until then.
    if (!ready_ || state_ == State::Folded) set_state(State::Loading);
}

} // namespace castlemist::ui::shell
