/// @file
/// @brief Tools > All chat links behind the shell's window (castlemist/ui/shell_chat_links.h).

#include "castlemist/ui/shell_chat_links.h"

#include "detail/app_state.h"
#include "castlemist/ui/shell_collectibles.h"
#include "detail/entry_picture.h"
#include "detail/link_words.h"
#include "detail/map_window.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <exception>

#include "castlemist/format/content_professions.h"
#include "castlemist/ripper/armor_preview.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_map_names.h"
#include "castlemist/ui/shell_tools.h"
#include "castlemist/ui/shell_windows.h"

namespace castlemist::ui::shell {

using chat::LinkList;
using chat::LinkMark;
using chat::LinkRow;

using namespace link_words;

namespace {

constexpr UINT_PTR kWatchTimer = 1, kIconTimer = 2, kNameTimer = 3, kProgressTimer = 4;
constexpr UINT kWatchMs = 1000, kIconMs = 40, kNameMs = 400, kProgressMs = 100;
constexpr int kNameLooks = 30;              // a name that never comes is not waited for for ever
constexpr size_t kIconsWaiting = 64;        // the rows that scrolled away meanwhile are let go of
constexpr size_t kIconsAtOnce = 12;
constexpr int kListJob = 1, kPictureJob = 2, kIconJob = 3;
constexpr uint32_t kPartKey = 0x80000000;   // the pictures of a link's lines, beside those of the rows
constexpr uint32_t kUpgradeType = 23;       // cschema::ItemType::UpgradeComponent
constexpr size_t kUserKinds = 8, kUserNames = 3;

double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

} // namespace

// ----------------------------------------------------------------- app --

ChatLinkTool::Host ChatLinkTool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.archive = [] { return archive_generation(); };
    h.source = [] { return content_tree_dat_source(); };
    h.prepare = [](HWND notify) {
        want_map_names();
        ensure_content_map(notify);
    };
    h.map_ready = [] { return !content_map_building() && content_map_current(); };
    // The end of a download of all names counts too: the names came one by one, unseen.
    h.names_epoch = [was = false, ended = uint64_t(0)]() mutable {
        const bool now = names_download_active();
        ended += was && !now;
        was = now;
        return ui::names_epoch() << 16 | ended;
    };
    h.names = [](const LinkList& list, const std::atomic<bool>& stop) {
        const std::vector<LinkRow>& rows = list.rows();
        std::vector<std::string> out(rows.size());
        for (size_t i = 0; i < rows.size() && !stop; ++i) {
            const bool recipe = rows[i].kind == chat::kRecipeLinks;
            if (recipe && !rows[i].target) continue;
            const uint32_t type = chat::link_kinds()[recipe ? chat::kItemLinks : rows[i].kind].type;
            out[i] = content_name_copy(type, recipe ? rows[i].target : rows[i].id).value_or(std::string());
        }
        return out;
    };
    h.name = [](uint32_t type, uint32_t id) { return content_name_copy(type, id); };
    h.want_names = [](const std::vector<cmap::ContentRef>& refs) { request_content_names(core_window(), refs); };
    h.maps = [] {
        std::unordered_map<uint32_t, std::string> out;
        for (const auto& m : map_names().maps()) out.emplace(m.map_id, m.name.empty() ? m.codename : m.name);
        return out;
    };
    h.maps_serial = [] { return map_names_serial(); };
    h.facts = [](const LinkRow& r) -> std::string {
        if (content_map_building() || !content_map_current()) return {};
        if (r.kind == chat::kSkinLinks) {
            const auto it = cmap::skin_facts().find(r.id);
            return it == cmap::skin_facts().end() ? std::string() : skin_facts_text(it->second);
        }
        std::string out;
        const uint16_t mask = cmap::professions()->of(chat::link_kinds()[r.kind].type, r.id);
        for (size_t i = 0; i < cmap::kProfessions.size(); ++i)
            if (mask >> i & 1) out += (out.empty() ? "" : ", ") + std::string(cmap::kProfessions[i]);
        return out;
    };
    h.files = [](uint32_t type, uint32_t id) {
        std::vector<uint32_t> files = cmap::resolve_all(type, id);
        if (type == chat::kSpecializationType)   // it has a big background too
            std::erase_if(files, [](uint32_t f) { return cmap::professions()->role(f) != cmap::ImageRole::Icon; });
        return type == cmap::CONTENT_TYPE_SKIN ? char_editor::icon_order(std::move(files)) : files;
    };
    h.given_files = [](uint32_t item) {
        std::vector<uint32_t> out;
        for (const cmap::ContentLink& l : cmap::item_links(item)) {
            const auto& files = cmap::resolve_all(l.type, l.id);
            out.insert(out.end(), files.begin(), files.end());
        }
        return out;
    };
    h.read_icon = [](Gw2Dat* dat, const std::vector<uint32_t>& files, int side) { return dat ? char_editor::read_icon(*dat, files, side) : Icon{}; };
    h.read_picture = [](Gw2Dat* dat, const std::vector<uint32_t>& files) {
        for (uint32_t f : files)
            if (dat)
                if (EntryPicture p = draw_file_picture(*dat, f, false, kPicture); !p.picture.px.empty()) return std::move(p.picture);
        return ripper::ImageRgba{};
    };
    h.read_texts = [](Gw2Dat* dat, const std::vector<chat::TextAsk>& asks) {
        return dat ? chat::read_texts(cmap::text_source_of(*dat), asks) : std::vector<chat::TextAnswer>();
    };
    h.dye_rgb = [](uint32_t dye) -> std::optional<uint32_t> {
        if (content_map_building() || !content_map_current()) return std::nullopt;
        const cmap::Palette* p = ripper::dye_palette();
        if (!p) return std::nullopt;
        for (const cmap::PaletteColor& c : p->colors)
            if (c.id == dye) {
                const auto rgb = ripper::dye_swatch(*p, c, 0);
                return uint32_t(rgb[0]) << 16 | uint32_t(rgb[1]) << 8 | rgb[2];
            }
        return std::nullopt;
    };
    h.all_names = [](uint32_t type) {
        std::vector<std::pair<uint32_t, std::string>> out;
        if (content_map_building()) return out;
        cmap::text_names()->each([&](uint32_t t, uint32_t id, const std::string& name) {
            if (t == type) out.emplace_back(id, name);
        });
        return out;
    };
    h.open_file = [](uint32_t file) {
        if (const uint32_t base = base_of_file_id(file)) open_entry(base - 1);
    };
    h.open_map = [](uint32_t map) {
        for (const auto& m : map_names().maps())
            if (m.map_id == map && m.file_id) {
                open_map_window(core_window(), m.file_id);
                return true;
            }
        return false;
    };
    h.open_look = [](const chat::LookLink& link) {
        const ToolOpeners& o = tool_openers();
        if (o.char_editor && o.char_editor_wardrobe && open_character_editor(core_window())) o.char_editor_wardrobe(link);
    };
    return h;
}

// ---------------------------------------------------------------- model --

struct ChatLinkTool::Impl {
    std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>>(false);   ///< of the reading under way
    std::shared_ptr<std::atomic<size_t>> packs = std::make_shared<std::atomic<size_t>>(0);
    ToolWorker worker;
    ~Impl() { *stop = true; }
};

ChatLinkTool::ChatLinkTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR id) { timer(id); };
}

ChatLinkTool::~ChatLinkTool() = default;

void ChatLinkTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

void ChatLinkTool::start() {
    read();
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
}

void ChatLinkTool::read() {
    *impl_->stop = true;   // one of an archive that was closed
    impl_->stop = std::make_shared<std::atomic<bool>>(false);
    impl_->packs = std::make_shared<std::atomic<size_t>>(0);
    ++read_gen_, ++name_gen_, ++list_gen_, ++link_gen_;
    archive_ = host_.archive();
    list_.reset();
    facts_.reset();
    texts_.clear();
    asked_texts_.clear();
    waiting_parts_.clear();
    key_notes_.clear();
    links_.reset();
    view_ = {};
    late_.clear();
    waiting_.clear();
    want_.clear();
    icons_ = char_editor::RecentCache<Icon>{icons_.limit()};
    wanted_icons_.clear();
    shown_at_.clear();
    error_.clear();
    reading_ = naming_ = listing_ = false;
    pick(-1);   // a link without a list says what it is by its numbers, without an archive too
    std::shared_ptr<ContentTreeSource> source = host_.source();
    if (!source) {
        error_ = "Open Gw2.dat first (File menu). The links are read from it.";
        return emit(Rows | Detail | Status);
    }
    host_.prepare(impl_->worker.window());
    reading_ = true;
    packs_total_ = source->packs();
    impl_->worker.set_timer(kProgressTimer, kProgressMs);
    emit(Rows | Detail | Status);
    impl_->worker.run([this, source, generation = read_gen_, stop = impl_->stop, packs = impl_->packs]() -> ToolWorker::Done {
        const double t = now_ms();
        auto got = std::make_shared<chat::LinkListLoad>();
        try {
            *got = chat::load_link_list([&](uint32_t file) { return source->read_pack(file); }, [&](size_t done) { *packs = done; },
                                        [&] { return stop->load(); });
        } catch (const std::exception& e) {
            got->list.reset();
            got->error = std::string("The content database did not read: ") + e.what();
        }
        return [this, got, generation, ms = now_ms() - t] {
            if (generation != read_gen_) return;
            reading_ = false;
            times_.read = ms;
            list_ = got->list;
            facts_ = got->facts;
            error_ = got->error;
            if (list_) return gather();
            emit(Rows | Status);
        };
    });
}

// The names, on a worker: a quarter of a million of them.
void ChatLinkTool::gather() {
    if (!list_) return;
    naming_ = true;
    epoch_ = host_.names_epoch();
    maps_serial_ = host_.maps_serial();
    maps_ = host_.maps();
    emit(Status);
    impl_->worker.run([list = list_, maps = maps_, names = host_.names, generation = ++name_gen_, stop = impl_->stop, this]() -> ToolWorker::Done {
        const double t = now_ms();
        std::shared_ptr<const NamedLinks> links;
        try {
            links = name_links(list, names(*list, *stop), maps, stop.get());
        } catch (const std::exception&) {   // out of memory: said below
        }
        return [this, links, generation, ms = now_ms() - t] {
            if (generation != name_gen_) return;
            naming_ = false;
            times_.name = ms;
            if (!links) {
                error_ = "The names could not be read.";
                return emit(Rows | Status);
            }
            links_ = links;
            late_.clear();
            this->list();
            show_waiting();
        };
    });
}

void ChatLinkTool::list() {
    ++list_gen_;   // one still on its way is of what was asked before
    if (!links_) return emit(Status);
    listing_ = true;
    list_started_ = now_ms();
    emit(Status);
    impl_->worker.post(kListJob, "", [this, links = links_, q = query_, generation = list_gen_](Gw2Dat*) -> ToolWorker::Done {
        auto view = std::make_shared<LinkView>(view_links(*links, q));
        return [this, view, generation] {
            if (generation != list_gen_) return;
            listing_ = false;
            times_.list = now_ms() - list_started_;
            view_ = std::move(*view);
            shown_at_.clear();
            const auto at = picked_link_ < 0 ? view_.rows.end() : std::ranges::find(view_.rows, static_cast<uint32_t>(picked_link_));
            picked_row_ = at == view_.rows.end() ? -1 : static_cast<int>(at - view_.rows.begin());
            emit(Rows | Status);
            if (std::exchange(reveal_, false) && picked_row_ >= 0) emit(Reveal);
            if (query_.search.by == LinkSearch::By::OtherLink) return show_other();
            if (query_.search.by != LinkSearch::By::Link || view_.rows.size() != 1) return show_picked();
            pick(0);   // a pasted link shows at once, with its parts
            if (!picked_.item) return;
            take_keys();
            const chat::ItemLink& i = query_.search.item;
            const auto text = [](uint32_t id) { return id ? std::to_string(id) : std::string(); };
            set_build({std::to_string(i.quantity), text(i.skin), text(i.upgrade1), text(i.upgrade2)});
            emit(Boxes);
        };
    });
}

std::vector<ChatLinkTool::Kind> ChatLinkTool::kinds() const {
    std::vector<Kind> out{{-1, "Everything", view_.all_kinds}};
    const auto& all = chat::link_kinds();
    for (size_t i = 0; i < all.size(); ++i) out.push_back({static_cast<int>(i), all[i].many, view_.kinds[i]});
    return out;
}

std::vector<ChatLinkTool::Mark> ChatLinkTool::marks() const {
    std::vector<Mark> out{{-1, "All", view_.all_marks}};
    for (size_t i = 0; i < chat::kLinkMarks; ++i) out.push_back({static_cast<int>(i), chat::link_mark_name(static_cast<LinkMark>(i)), view_.marks[i]});
    return out;
}

void ChatLinkTool::pick_kind(int kind) {
    // Under one link's parts there is no list to pick from: a kind goes back to the lists.
    if (query_.search.by == LinkSearch::By::OtherLink) {
        query_.kind = kind;
        search({});
        return emit(Typed);
    }
    if (kind == query_.kind) return;
    query_.kind = kind;
    emit(Top);
    list();
}

void ChatLinkTool::pick_mark(int mark) {
    if (mark == query_.mark) return;
    query_.mark = mark;
    emit(Top);
    list();
}

void ChatLinkTool::search(const std::string& typed) {
    if (typed == typed_) return;
    wait_.clear();
    typed_ = typed;
    query_.search = parse_link_search(typed);
    ++link_gen_;
    key_notes_.clear();
    picked_part_ = -1;
    picked_.wrong.clear();
    if (query_.search.by == LinkSearch::By::OtherLink) pick(-1);
    else show_other();   // the lines of the one before go
    emit(Top);
    list();
}

void ChatLinkTool::sort_by(LinkColumn column) {
    query_.ascending = query_.column == column ? !query_.ascending : column != LinkColumn::Users;   // the most used first
    query_.column = column;
    emit(Top);
    list();
}

// ----------------------------------------------------------------- rows --

// Whose name a row shows: its own object's, or the item a recipe makes.
std::pair<uint32_t, uint32_t> ChatLinkTool::named_by(const LinkRow& r) const {
    return r.kind == chat::kRecipeLinks ? std::pair{chat::link_kinds()[chat::kItemLinks].type, r.target}
                                        : std::pair{chat::link_kinds()[r.kind].type, r.id};
}

std::string ChatLinkTool::name_of(uint32_t row) const {
    if (links_ && !links_->names[row].empty()) return links_->names[row];
    if (const auto late = late_.find(row); late != late_.end()) return late->second;
    const uint32_t text = list_ ? list_->rows()[row].text : 0;   // locked, and opened by a pasted link
    const auto open = text ? texts_.find(text) : texts_.end();
    return open == texts_.end() ? std::string() : cmap::clean_text_name(open->second);
}

std::string ChatLinkTool::about(const LinkRow& r) const {
    if (r.kind == chat::kItemLinks) return item_facts(r);
    if (r.kind == chat::kRecipeLinks) {
        const int item = list_->find(chat::kItemLinks, r.target);
        const std::string facts = item < 0 ? std::string() : item_facts(list_->rows()[static_cast<size_t>(item)]);
        return facts.empty() ? facts : "Makes: " + facts;
    }
    if (r.kind == chat::kMapPointLinks) {
        const char* what = chat::map_point_name(r.what);
        const auto map = maps_.find(r.target);
        const std::string where = map != maps_.end() && !map->second.empty() ? map->second : r.target ? "map " + std::to_string(r.target) : "";
        return std::string(what ? what : "Point") + (where.empty() ? "" : ", " + where);
    }
    return host_.facts(r);
}

ChatLinkTool::Row ChatLinkTool::row(size_t at) {
    Row out;
    if (at >= view_.rows.size() || !list_) return out;
    const uint32_t i = view_.rows[at];
    const LinkRow& r = list_->rows()[i];
    shown_at_[i] = at;
    out.key = i;
    out.kind = r.kind;
    out.name = name_of(i);
    out.mark = static_cast<int>(LinkList::mark(r, out.name));
    out.about = about(r);
    // Among all kinds, what these are does not show by itself.
    if (query_.kind < 0 && r.kind != chat::kItemLinks && r.kind != chat::kRecipeLinks && r.kind != chat::kMapPointLinks)
        out.about = chat::link_kinds()[r.kind].name + (out.about.empty() ? "" : ": " + out.about);
    out.id = std::to_string(r.id);
    out.link = list_->link(r);
    out.users = r.users ? format_count(r.users) : "";
    if (out.name.empty() && !waiting_.contains(i)) {
        const auto [type, id] = named_by(r);
        if (id && !host_.name(type, id)) {   // nobody asked for it yet
            waiting_[i] = 0;
            want_.push_back({type, id});
            if (!name_timer_) impl_->worker.set_timer(kNameTimer, kNameMs);
            name_timer_ = true;
        }
    }
    return out;
}

std::vector<uint32_t> ChatLinkTool::icon_files(const LinkRow& r) const {
    if (!host_.map_ready() || r.kind == chat::kMapPointLinks) return {};
    const auto [type, id] = named_by(r);
    return id ? host_.files(type, id) : std::vector<uint32_t>();
}

const ChatLinkTool::Icon* ChatLinkTool::icon(size_t at, int side) {
    if (at >= view_.rows.size() || !list_) return nullptr;
    const uint32_t i = view_.rows[at];
    return icon_of(i, side, [&] { return icon_files(list_->rows()[i]); });
}

const ChatLinkTool::Icon* ChatLinkTool::icon_of(uint32_t i, int side, const std::function<std::vector<uint32_t>()>& files_of) {
    if (std::exchange(icon_side_, side) != side) {
        icons_ = char_editor::RecentCache<Icon>{icons_.limit()};
        wanted_icons_.clear();
    }
    if (const Icon* there = icons_.find(i)) return there;
    std::vector<uint32_t> files = files_of();
    if (files.empty()) return nullptr;
    std::erase_if(wanted_icons_, [&](const auto& w) { return w.first == i; });
    wanted_icons_.emplace_back(i, std::move(files));
    if (wanted_icons_.size() > kIconsWaiting) wanted_icons_.erase(wanted_icons_.begin());
    if (!decoding_ && !icon_timer_) {
        icon_timer_ = true;
        impl_->worker.set_timer(kIconTimer, kIconMs);
    }
    return nullptr;
}

void ChatLinkTool::next_icons() {
    icon_timer_ = false;
    if (decoding_ || wanted_icons_.empty()) return;
    // The newest first: they are what is on show.
    const size_t n = std::min(kIconsAtOnce, wanted_icons_.size());
    std::vector<std::pair<uint32_t, std::vector<uint32_t>>> now(wanted_icons_.end() - static_cast<std::ptrdiff_t>(n), wanted_icons_.end());
    wanted_icons_.resize(wanted_icons_.size() - n);
    decoding_ = true;
    impl_->worker.post(kIconJob, host_.dat_path(), [this, now = std::move(now), read = host_.read_icon, side = icon_side_, generation = read_gen_](Gw2Dat* dat) -> ToolWorker::Done {
        auto icons = std::make_shared<std::vector<std::pair<uint32_t, Icon>>>();
        for (const auto& [row, files] : now) {
            Icon icon;
            try {
                icon = read(dat, files, side);
            } catch (const std::exception&) {   // it stays without a picture
            }
            icons->emplace_back(row, std::move(icon));
        }
        return [this, icons, side, generation] {
            decoding_ = false;
            if (generation == read_gen_ && side == icon_side_) {
                bool parts = false;
                for (auto& [row, icon] : *icons) {
                    icons_.put(row, std::move(icon));
                    parts |= (row & kPartKey) != 0;
                    if (const auto at = shown_at_.find(row); at != shown_at_.end() && on_row) on_row(at->second);
                }
                if (parts) emit(Parts);
            }
            next_icons();
        };
    });
}

void ChatLinkTool::timer(UINT_PTR id) {
    if (id == kIconTimer) return next_icons();
    if (id == kProgressTimer) {
        if (!reading_) return;
        impl_->worker.set_timer(kProgressTimer, kProgressMs);
        return emit(Status);
    }
    if (id == kNameTimer) {
        name_timer_ = false;
        if (!want_.empty()) host_.want_names(std::exchange(want_, {}));
        std::vector<size_t> came;
        bool more = false;
        for (auto it = waiting_.begin(); it != waiting_.end();) {
            if (it->second >= kNameLooks) {   // not asked for again until the names are gathered anew
                ++it;
                continue;
            }
            const auto [type, object] = named_by(list_->rows()[it->first]);
            const auto name = host_.name(type, object);
            if (!name) {
                more |= ++it->second < kNameLooks;
                ++it;
                continue;
            }
            if (!name->empty()) {
                late_[it->first] = *name;
                if (const auto at = shown_at_.find(it->first); at != shown_at_.end()) came.push_back(at->second);
                if (it->first == picked_link_) show_picked();
            }
            it = waiting_.erase(it);
        }
        bool part_came = false;
        for (auto& [what, looks] : waiting_parts_) {
            if (looks >= kNameLooks) continue;
            const auto name = host_.name(what.first, what.second);
            part_came |= name && !name->empty();
            looks = name ? kNameLooks : looks + 1;
            more |= looks < kNameLooks;
        }
        if (more) impl_->worker.set_timer(kNameTimer, kNameMs);
        name_timer_ = more;
        if (part_came) show_other();
        if (on_row)
            for (size_t at : came) on_row(at);
        return;
    }
    if (id != kWatchTimer) return;
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
    if (host_.archive() != archive_) return read();
    if (!list_ || reading_ || naming_) return;
    if (host_.names_epoch() != epoch_ || host_.maps_serial() != maps_serial_) {
        waiting_.clear();
        waiting_parts_.clear();
        gather();
        return;
    }
    // The pictures and what a skin is come from the content map: later than the list, the first time.
    if (const bool ready = host_.map_ready(); ready != map_was_ready_) {
        map_was_ready_ = ready;
        if (!ready) return;
        emit(Rows);
        show_picked();
        show_other();
    }
}

// ------------------------------------------------------- the row picked --

void ChatLinkTool::pick(int at) {
    picked_row_ = at >= 0 && static_cast<size_t>(at) < view_.rows.size() ? at : -1;
    const int64_t link = picked_row_ < 0 ? -1 : static_cast<int64_t>(view_.rows[static_cast<size_t>(picked_row_)]);
    const bool other = link != picked_link_;
    if (other) {
        build_ = {};
        picked_.picture = {};
    }
    picked_link_ = link;
    show_picked();
    if (other) emit(Boxes);
}

const char* favorite_kind_of_link(int kind) {
    static const std::array<const char*, chat::kLinkKinds> kinds{favorite::kItem, favorite::kSkill, favorite::kRecipe, favorite::kSkin, favorite::kAchievement,
                                                                 favorite::kMapPoint, favorite::kTrait, collectible_favorite_kind(collect::Kind::Outfit)};
    return kinds[static_cast<size_t>(kind)];
}

std::optional<character::FavoriteThing> ChatLinkTool::picked_thing() const {
    if (picked_link_ < 0 || !list_ || !picked_.any || picked_.other) return std::nullopt;
    const LinkRow& r = list_->rows()[static_cast<size_t>(picked_link_)];
    const std::vector<uint32_t> files = icon_files(r);
    return favorite_thing(favorite_kind_of_link(r.kind), favorite_id(r.id), name_of(static_cast<uint32_t>(picked_link_)), files.empty() ? 0 : files.front());
}

void ChatLinkTool::show_favorite(const std::string& kind, int64_t id) {
    wait_.ask(kind, id);
    show_waiting();
}

void ChatLinkTool::show_waiting() {
    if (!links_) return;
    const auto want = wait_.take();
    if (!want) return;
    int at = -1;
    for (int k = 0; k < static_cast<int>(chat::kLinkKinds) && at < 0; ++k)
        if (want->first == favorite_kind_of_link(k)) at = list_->find(k, favorite_number(want->second));
    if (at < 0) {
        wait_.missing(*want);
        return emit(Status);
    }
    const auto row = std::ranges::find(view_.rows, static_cast<uint32_t>(at));
    if (row != view_.rows.end() && !listing_) {
        pick(static_cast<int>(row - view_.rows.begin()));
        return emit(Rows | Reveal);
    }
    typed_.clear();
    query_.search = {};
    query_.kind = query_.mark = -1;
    ++link_gen_;
    picked_link_ = at;   // list() finds its row
    build_ = {};
    picked_.picture = {};
    reveal_ = true;
    emit(Typed | Top);
    list();
    emit(Boxes);
}

// "Item (12): Bolt of Silk, Bolt of Wool, Bolt of Linen and more", a kind to a line; each name once.
std::string ChatLinkTool::used_by(const LinkRow& r) const {
    std::string out;
    size_t other = 0, kinds = 0;
    const auto users = list_->users(r);
    for (size_t i = 0; i < users.size();) {
        size_t end = i;
        while (end < users.size() && users[end].type == users[i].type) ++end;
        const char* kind = cschema::known_content_type_name(users[i].type);
        if (!kind || kinds == kUserKinds) {
            other += end - i;
            i = end;
            continue;
        }
        ++kinds;
        out += (out.empty() ? "" : "\n") + std::string(kind) + " (" + format_count(end - i) + ")";
        std::vector<std::string> names;
        size_t u = i;
        for (; u < end && u < i + 200 && names.size() < kUserNames; ++u) {
            if (!users[u].data_id) continue;
            // A recipe is called after its item, here as in the list.
            std::pair<uint32_t, uint32_t> of{users[u].type, users[u].id};
            if (users[u].type == chat::link_kinds()[chat::kRecipeLinks].type)
                if (const int recipe = list_->find(chat::kRecipeLinks, users[u].id); recipe >= 0) of = named_by(list_->rows()[static_cast<size_t>(recipe)]);
            const std::string name = host_.name(of.first, of.second).value_or(std::string());
            if (name.empty() || std::ranges::find(names, name) != names.end()) continue;
            out += (names.empty() ? ": " : ", ") + name;
            names.push_back(name);
        }
        if (!names.empty() && u < end) out += " and more";
        i = end;
    }
    if (other) out += (out.empty() ? "Other game data (" : "\nOther game data (") + format_count(other) + ")";
    return out;
}

void ChatLinkTool::show_picked() {
    const unsigned generation = ++pick_gen_;
    ripper::ImageRgba kept = std::move(picked_.picture);   // the same row again
    picked_ = {};
    model_file_ = picture_file_ = 0;
    if (query_.search.by == LinkSearch::By::OtherLink && query_.search.link.ok) return show_other();
    if (picked_link_ < 0 || !list_) return emit(Detail);
    const auto i = static_cast<uint32_t>(picked_link_);
    const LinkRow& r = list_->rows()[i];
    const std::string name = name_of(i);
    const LinkMark mark = LinkList::mark(r, name);
    picked_.any = true;
    picked_.item = r.kind == chat::kItemLinks;
    picked_.mark = static_cast<int>(mark);
    picked_.line = std::string(chat::link_kinds()[r.kind].name) + " " + std::to_string(r.id);
    picked_.title = name.empty() ? picked_.line : name;
    picked_.about = about(r);
    picked_.wiki = {wiki_kind_of(chat::link_kinds()[r.kind].type), r.id, name, r.kind == chat::kRecipeLinks ? r.target : 0};
    picked_.meaning = chat::link_mark_meaning(mark);
    if (mark == LinkMark::Test) {
        if (const std::string_view folder = chat::test_folder(list_->folder(r)); !folder.empty())
            picked_.meaning += " It is in their folder \"" + std::string(folder) + "\".";
    } else if (mark == LinkMark::Locked && r.text == LinkRow::kUnknownText) {
        picked_.meaning = "A game update moved the names, so this version cannot read it.";
    } else if (r.kind == chat::kRecipeLinks && name.empty()) {
        picked_.meaning = "The item it makes has no name that can be read.";
    }
    if (mark == LinkMark::Locked && r.kind != chat::kTraitLinks && r.kind != chat::kMapPointLinks)
        picked_.meaning += " " + menu_place("tools.download-names") + " may find it.";
    picked_.used_by = used_by(r);
    picked_.can_map = r.kind == chat::kMapPointLinks && r.target;

    const std::vector<uint32_t> files = icon_files(r);
    std::vector<uint32_t> pictures;
    for (uint32_t f : files) {
        const FileKind k = host_.file_kind(f);
        if (k == FileKind::Model && !model_file_) model_file_ = f;
        if (k == FileKind::Picture) pictures.push_back(f);
    }
    if (!pictures.empty()) picture_file_ = pictures.front();
    if (!model_file_ && r.kind == chat::kItemLinks && host_.map_ready())
        for (uint32_t f : host_.given_files(r.id))
            if (host_.file_kind(f) == FileKind::Model) {
                model_file_ = f;
                break;
            }
    picked_.can_model = model_file_ != 0;
    picked_.can_picture = picture_file_ != 0;
    apply_build();
    if (!kept.px.empty()) {
        picked_.picture = std::move(kept);
        picked_.state = PictureState::Ready;
        return emit(Detail);
    }
    if (pictures.empty()) return emit(Detail);
    picked_.state = PictureState::Loading;
    emit(Detail);
    impl_->worker.post(kPictureJob, host_.dat_path(),
                       [this, generation, pictures, read = host_.read_picture](Gw2Dat* dat) -> ToolWorker::Done {
        auto picture = std::make_shared<ripper::ImageRgba>();
        try {
            *picture = read(dat, pictures);
        } catch (const std::exception&) {   // it stays without a picture
        }
        return [this, generation, picture] {
            if (generation != pick_gen_) return;
            picked_.picture = std::move(*picture);
            picked_.state = picked_.picture.px.empty() ? PictureState::None : PictureState::Ready;
            emit(Detail);
        };
    });
}

void ChatLinkTool::set_build(const Build& build) {
    if (build == build_ || !picked_.item) return;
    build_ = build;
    apply_build();
    emit(Detail);
}

// The link of the row picked, for an item with what the builder says.
void ChatLinkTool::apply_build() {
    const LinkRow& r = list_->rows()[static_cast<size_t>(picked_link_)];
    picked_.link = list_->link(r);
    picked_.parts.clear();
    picked_.wrong.clear();
    picked_.notes.clear();
    if (query_.search.by == LinkSearch::By::Link && !query_.search.link.refused.empty()) picked_.notes = "The game does not take the link you pasted. " + query_.search.link.refused;
    for (const std::string& n : chat::link_notes(chat::decode(picked_.link))) picked_.notes += (picked_.notes.empty() ? "" : "\n") + n;
    if (query_.search.by == LinkSearch::By::Link && !key_notes_.empty()) picked_.notes += (picked_.notes.empty() ? "" : "\n") + key_notes_;
    if (!picked_.item || build_ == Build{}) return;

    chat::ItemLink item;
    item.item = r.id;
    const auto wrong = [&](std::string why) {
        if (picked_.wrong.empty()) picked_.wrong = std::move(why);
        return uint32_t(0);
    };
    const std::string quantity = trimmed(build_.quantity);
    if (const auto n = quantity.empty() ? std::optional<uint32_t>(1) : number(quantity); n && *n >= 1 && *n <= 250)
        item.quantity = static_cast<uint8_t>(*n);
    else
        wrong("The number of items goes from 1 to 250.");

    const auto part = [&](const std::string& typed, uint8_t kind, const std::string& label) -> uint32_t {
        const std::string text = trimmed(typed);
        if (text.empty()) return 0;
        const std::string what = lower(chat::link_kinds()[kind].name);
        std::optional<uint32_t> id = number(text);
        if (!id) {
            const LinkSearch s = parse_link_search(text);
            if (s.by != LinkSearch::By::Link || s.kind != kind)
                return wrong(label + ": type the number or the link of " + (kind == chat::kItemLinks ? "an " : "a ") + what + ".");
            id = s.id;
        }
        const int row = list_->find(kind, *id);
        if (row < 0) return wrong(label + ": there is no " + what + " " + std::to_string(*id) + ".");
        if (kind == chat::kItemLinks && list_->rows()[static_cast<size_t>(row)].what != kUpgradeType)
            return wrong(label + ": item " + std::to_string(*id) + " is not an upgrade.");
        const std::string name = name_of(static_cast<uint32_t>(row));
        picked_.parts += (picked_.parts.empty() ? "" : "\n") + label + ": " + (name.empty() ? what + " " + std::to_string(*id) : name);
        return *id;
    };
    item.skin = part(build_.skin, chat::kSkinLinks, "Skin");
    item.upgrade1 = part(build_.upgrade1, chat::kItemLinks, "Upgrade 1");
    item.upgrade2 = part(build_.upgrade2, chat::kItemLinks, "Upgrade 2");
    picked_.link = picked_.wrong.empty() ? chat::encode_item(item) : std::string();
}

// --------------------------------------------- a link without a list --

// The name of an object a link names: as in the list, or as the app calls it. It is asked for
// when nobody did yet.
std::string ChatLinkTool::part_name(uint32_t type, uint32_t id) {
    if (type == chat::kMapType) {
        const auto map = maps_.find(id);
        return map == maps_.end() ? std::string() : map->second;
    }
    for (size_t k = 0; k < chat::kLinkKinds && links_; ++k) {
        if (chat::link_kinds()[k].type != type) continue;
        if (const int row = list_->find(k, id); row >= 0)
            if (std::string name = name_of(static_cast<uint32_t>(row)); !name.empty()) return name;
    }
    if (const auto name = host_.name(type, id)) return *name;
    if (waiting_parts_.emplace(std::pair{type, id}, 0).second) {
        want_.push_back({type, id});
        if (!name_timer_) impl_->worker.set_timer(kNameTimer, kNameMs);
        name_timer_ = true;
    }
    return {};
}

chat::LinkWords ChatLinkTool::words() {
    chat::LinkWords w;
    w.facts = facts_.get();
    w.name = [this](uint32_t type, uint32_t id) { return part_name(type, id); };
    w.text = [this](uint32_t text) {
        const auto it = texts_.find(text);
        return it == texts_.end() ? std::string() : it->second;
    };
    w.all = [this](uint32_t type) {
        for (size_t k = 0; k < chat::kLinkKinds && links_; ++k) {
            if (chat::link_kinds()[k].type != type) continue;
            std::vector<std::pair<uint32_t, std::string>> out;
            const auto [first, end] = list_->of_kind(k);
            for (size_t i = first; i < end; ++i) out.emplace_back(list_->rows()[i].id, name_of(static_cast<uint32_t>(i)));
            return out;
        }
        return host_.all_names(type);
    };
    return w;
}

void ChatLinkTool::show_other() {
    const chat::Decoded& link = query_.search.link;
    if (query_.search.by != LinkSearch::By::OtherLink || !link.ok) {
        if (parts_.empty()) return;
        parts_.clear();
        picked_ = {};
        picked_part_ = -1;
        return emit(Parts | Detail);
    }
    ++pick_gen_;
    const std::string wrong = std::move(picked_.wrong);
    picked_ = {};
    picked_.any = picked_.other = true;
    picked_.wrong = wrong;
    chat::LinkWords w = words();
    std::vector<chat::TextAsk> asks;
    w.text = [&](uint32_t text) {
        const auto it = texts_.find(text);
        if (it != texts_.end()) return it->second;
        if (list_ && asked_texts_.insert(text).second) asks.push_back({text, 0});
        return std::string();
    };
    // Its own texts first, with their keys.
    for (const chat::TextPiece& t : link.texts)
        if (list_ && t.kind == chat::TextPiece::Kind::Text && !texts_.contains(t.text) && (asked_texts_.insert(t.text).second || t.key)) asks.push_back({t.text, t.key});
    parts_ = chat::link_parts(link, w);
    picked_.title = chat::link_title(link, w);
    picked_.line = link.type;
    if (!link.texts.empty()) picked_.about = parts_.front().value;   // whole: its line shows one row of it
    picked_.link = chat::without_keys(link);
    picked_.can_look = host_.open_look && link.header == chat::kWardrobeLink && link.look &&
                       std::any_of(link.look->slots.begin(), link.look->slots.end(), [](const chat::LookLink::Slot& s) { return s.skin != 0; });
    for (const std::string& n : chat::link_notes(link)) picked_.notes += (picked_.notes.empty() ? "" : "\n") + n;
    if (picked_part_ >= static_cast<int>(parts_.size())) picked_part_ = -1;
    if (!asks.empty()) ask_texts(std::move(asks));
    emit(Parts | Detail | Status);
}

// Reads texts for the link on show. One that comes with a key is tried once for each paste.
void ChatLinkTool::ask_texts(std::vector<chat::TextAsk> asks) {
    impl_->worker.post(0, host_.dat_path(), [this, asks = std::move(asks), read = host_.read_texts, generation = read_gen_](Gw2Dat* dat) -> ToolWorker::Done {
        auto got = std::make_shared<std::vector<chat::TextAnswer>>();
        try {
            *got = read(dat, asks);
        } catch (const std::exception&) {   // they stay unknown
        }
        return [this, got, generation] {
            if (generation != read_gen_) return;
            bool more = false;
            for (chat::TextAnswer& a : *got)
                if (a.state == chat::TextAnswer::State::Open) more |= texts_.insert_or_assign(a.text, std::move(a.words)).second;
            if (more) show_other();
        };
    });
}

// The keys of the item link that was pasted: each is for one text of that item.
void ChatLinkTool::take_keys() {
    const chat::Decoded& link = query_.search.link;
    const auto item = chat::item_of(link);
    if (!item || !link.has_keys() || !key_notes_.empty() || !facts_) return;
    std::vector<chat::ItemKey> keys = chat::item_keys(link, [&](chat::ItemText what) { return chat::item_text_number(*list_, *facts_, *item, what); });
    if (keys.empty()) return;
    impl_->worker.post(0, host_.dat_path(), [this, keys = std::move(keys), read = host_.read_texts, generation = link_gen_](Gw2Dat* dat) -> ToolWorker::Done {
        std::vector<chat::TextAsk> asks;
        for (const chat::ItemKey& k : keys) asks.push_back(k.ask);
        auto got = std::make_shared<std::vector<chat::TextAnswer>>();
        try {
            *got = read(dat, asks);
        } catch (const std::exception&) {   // said below: they could not be read
        }
        got->resize(keys.size());
        auto notes = std::make_shared<std::string>();
        for (size_t i = 0; i < keys.size(); ++i) *notes += (i ? "\n" : "") + chat::key_words(keys[i].what, (*got)[i]);
        return [this, got, notes, generation] {
            if (generation != link_gen_) return;
            for (chat::TextAnswer& a : *got)
                if (a.state == chat::TextAnswer::State::Open) texts_.insert_or_assign(a.text, std::move(a.words));
            key_notes_ = *notes;
            emit(Rows);
            show_picked();
        };
    });
}

std::vector<std::string> ChatLinkTool::starts() {
    std::vector<std::string> out;
    for (const chat::LinkStart& s : chat::link_starts()) out.push_back(s.name);
    return out;
}

void ChatLinkTool::start_link(size_t start) {
    if (start >= chat::link_starts().size()) return;
    search(chat::link_starts()[start].link);
    emit(Typed);
    pick_part(0);
}

ChatLinkTool::Part ChatLinkTool::part(size_t at) const {
    Part out;
    if (at >= parts_.size()) return out;
    const chat::LinkPart& p = parts_[at];
    out.label = p.label;
    out.value = p.value;
    out.empty = p.empty;
    out.hidden = p.hidden && !p.empty;
    out.can_change = p.change >= 0;
    out.depth = p.depth;
    if (const auto key = part_keys_.find({p.type, p.id}); key != part_keys_.end()) out.key = key->second;
    for (size_t i = 0; i < 4 && p.has_dyes; ++i)
        if (!p.dye_names[i].empty()) out.dyes.push_back({p.dye_names[i], host_.dye_rgb(p.dyes[i])});
    return out;
}

const ChatLinkTool::Icon* ChatLinkTool::part_icon(size_t at, int side) {
    if (at >= parts_.size() || parts_[at].type == chat::LinkPart::kNoType || !host_.map_ready()) return nullptr;
    const std::pair what{parts_[at].type, parts_[at].id};
    const uint32_t key = part_keys_.emplace(what, kPartKey | static_cast<uint32_t>(part_keys_.size())).first->second;
    return icon_of(key, side, [&] { return host_.files(what.first, what.second); });
}

void ChatLinkTool::pick_part(int at) {
    picked_part_ = at >= 0 && static_cast<size_t>(at) < parts_.size() && parts_[static_cast<size_t>(at)].change >= 0 ? at : -1;
    picked_.wrong.clear();
    emit(Parts | Detail | Boxes);
}

ChatLinkTool::Edit ChatLinkTool::edit() const {
    Edit out;
    if (picked_part_ < 0) return out;
    const chat::LinkPart& p = parts_[static_cast<size_t>(picked_part_)];
    out.any = true;
    out.label = p.label;
    out.hint = chat::change_hint(query_.search.link, p.change);
    out.dyes = p.has_dyes;
    size_t last = 0;
    for (size_t i = 0; i < 4 && p.has_dyes; ++i)
        if (!p.dye_names[i].empty()) last = i + 1;
    for (size_t i = 0; i < last; ++i) out.dye_names += (i ? ", " : "") + (p.dye_names[i].empty() ? std::string("none") : p.dye_names[i]);
    out.shown = !p.hidden;
    out.can_hide = query_.search.link.look.has_value();
    return out;
}

void ChatLinkTool::changed_link(const chat::LinkChange& change) {
    if (change.link.empty()) {
        picked_.wrong = change.wrong;
        return emit(Detail);
    }
    const int line = parts_[static_cast<size_t>(picked_part_)].change;
    search(change.link);
    const auto again = std::ranges::find(parts_, line, &chat::LinkPart::change);
    pick_part(again == parts_.end() ? -1 : static_cast<int>(again - parts_.begin()));
    emit(Typed);
}

void ChatLinkTool::change(const std::string& typed) {
    if (picked_part_ >= 0) changed_link(chat::change_part(query_.search.link, parts_[static_cast<size_t>(picked_part_)].change, typed, words()));
}

void ChatLinkTool::change_dyes(const std::string& typed) {
    if (picked_part_ >= 0) changed_link(chat::change_dyes(query_.search.link, parts_[static_cast<size_t>(picked_part_)].change, typed, words()));
}

void ChatLinkTool::change_all(const std::string& typed, const std::string& dyes) {
    if (!trimmed(typed).empty()) {
        change(typed);
        if (!picked_.wrong.empty()) return;
    }
    if (edit().dyes && dyes != edit().dye_names) change_dyes(dyes);
}

void ChatLinkTool::show_part(bool shown) {
    if (picked_part_ >= 0) changed_link(chat::change_shown(query_.search.link, parts_[static_cast<size_t>(picked_part_)].change, shown));
}

void ChatLinkTool::open_model() {
    if (model_file_ && host_.archive() == archive_) host_.open_file(model_file_);
}

void ChatLinkTool::open_picture() {
    if (picture_file_ && host_.archive() == archive_) host_.open_file(picture_file_);
}

void ChatLinkTool::open_object() {
    if (const auto o = picked_object()) host_.open_object(o->id);
}

std::optional<ChatLinkTool::PickedObject> ChatLinkTool::picked_object() const {
    if (picked_link_ < 0 || !list_ || host_.archive() != archive_) return std::nullopt;
    const chat::LinkRow& row = list_->rows()[static_cast<size_t>(picked_link_)];
    return PickedObject{chat::link_kinds()[row.kind].type, list_->object(row)};
}

void ChatLinkTool::open_look() {
    if (picked_.can_look && host_.archive() == archive_) host_.open_look(*query_.search.link.look);
}

void ChatLinkTool::open_map() {
    if (!picked_.can_map || host_.archive() != archive_) return;
    if (host_.open_map(list_->rows()[static_cast<size_t>(picked_link_)].target)) return;
    picked_.wrong = "This map's file is not known yet. Try again in a moment.";
    emit(Detail);
}

// ---------------------------------------------------------------- lines --

float ChatLinkTool::progress() const {
    return reading_ && packs_total_ ? std::min(1.0f, static_cast<float>(*impl_->packs) / static_cast<float>(packs_total_)) : -1.0f;
}

std::string ChatLinkTool::status() const {
    if (picked_.other && !reading_ && !naming_) return error_.empty() ? picked_.line : error_;
    if (reading_) {
        std::string out = "Reading the game's content";
        if (packs_total_) out += ", " + std::to_string(std::min(impl_->packs->load(), packs_total_)) + " of " + std::to_string(packs_total_);
        return out + "...";
    }
    if (naming_ && !links_) return "Reading the names...";
    if (!links_ || !error_.empty()) return error_;
    if (!wait_.gone().empty()) return wait_.gone();
    std::string out = format_count(view_.rows.size()) + (view_.rows.size() == 1 ? " link" : " links");
    if (view_.rows.size() != list_->rows().size()) out += " of " + format_count(list_->rows().size());
    return out;
}

std::string ChatLinkTool::empty_text() const {
    if (query_.search.by == LinkSearch::By::OtherLink && !query_.search.link.ok) return "This is not a chat link that can be read.";
    if (!error_.empty()) return error_;
    if (busy()) return "Reading the links...";
    using By = LinkSearch::By;
    const LinkSearch& s = query_.search;
    if (s.by == By::OtherLink) return {};   // its lines are on show
    if (s.by == By::Link)
        return "The game files have no " + lower(chat::link_kinds()[static_cast<size_t>(s.kind)].name) + " " + std::to_string(s.id) + ".";
    return "No link matches.";
}

} // namespace castlemist::ui::shell
