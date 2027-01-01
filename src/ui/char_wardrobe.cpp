/// @file
/// @brief Character Creation's wardrobe (castlemist/ui/char_wardrobe.h). The matching and the
///        search follow upstream castlemist's wardrobe.h (92f9ed7, Ridwan Hidayatullah, MIT).

#include "castlemist/ui/char_wardrobe.h"

#include "detail/app_state.h"
#include "detail/entry_picture.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <utility>

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/ui/char_editor.h"
#include "castlemist/ui/shell_windows.h"

namespace castlemist::ui::char_editor {

namespace {

constexpr int kMatchJob = 1, kIconJob = 2;
constexpr UINT_PTR kIconTimer = 1, kNamesTimer = 2;
constexpr UINT kIconRestMs = 15;      // the rows of one frame are asked for together
constexpr UINT kNamesEveryMs = 3000;
constexpr size_t kIconsAtOnce = 12;

constexpr uint32_t bit(Slot s) { return 1u << static_cast<int>(s); }

struct WeaponKind {
    uint8_t part;
    const char* name;
    uint32_t slots;
};
constexpr uint32_t kMain = bit(Slot::MainHand), kOff = bit(Slot::OffHand);
// The weapon type in a skin's record (docs/research/gw2-armor-skins-and-dyes.md). 9 and 22 up
// have no name in the API: what only NPCs hold.
constexpr WeaponKind kWeapons[] = {
    {0, "Sword", kMain | kOff},  {1, "Hammer", kMain},       {2, "Longbow", kMain},
    {3, "Short bow", kMain},     {4, "Axe", kMain | kOff},   {5, "Dagger", kMain | kOff},
    {6, "Greatsword", kMain},    {7, "Mace", kMain | kOff},  {8, "Pistol", kMain | kOff},
    {10, "Rifle", kMain},        {11, "Scepter", kMain},     {12, "Staff", kMain},
    {13, "Focus", kOff},         {14, "Torch", kOff},        {15, "Warhorn", kOff},
    {16, "Shield", bit(Slot::Shield)}, {17, "Bundle", kMain}, {18, "Bundle", kMain},
    {19, "Spear", kMain},        {20, "Harpoon gun", kMain}, {21, "Trident", kMain}};

const WeaponKind* weapon_kind(const cmap::SkinFacts& f) {
    if (f.type != cmap::SkinFacts::kWeapon) return nullptr;
    for (const WeaponKind& w : kWeapons)
        if (w.part == f.part) return &w;
    return nullptr;
}

std::string lower(std::string_view s) {
    std::wstring w = utf8_to_wide(std::string(s));
    if (!w.empty()) CharLowerBuffW(w.data(), static_cast<DWORD>(w.size()));
    return wide_to_utf8(w);
}

std::vector<std::string> words(const std::string& s) {
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        const size_t from = s.find_first_not_of(" \t\r\n", i);
        if (from == std::string::npos) break;
        i = std::min(s.find_first_of(" \t\r\n", from), s.size());
        out.push_back(s.substr(from, i - from));
    }
    return out;
}

// Holds the shared content map for as long as a job that reads it exists, run or not.
struct MapReader {
    MapReader() { acquire_content_map_reader(); }
    ~MapReader() { release_content_map_reader(); }
    MapReader(const MapReader&) = delete;
    MapReader& operator=(const MapReader&) = delete;
};

bool have_map() { return !content_map_building() && content_map_current(); }

// @p models: the lone files looked at so far. Reading some 400 heads again for every list is most of its time.
std::vector<WardrobeSkin> all_skins(Gw2Dat* dat, std::map<uint32_t, bool>& models) {
    const auto is_model = [&](uint32_t file) {
        if (const auto it = models.find(file); it != models.end()) return it->second;
        return dat && (models[file] = is_model_file(*dat, file));
    };
    std::vector<WardrobeSkin> out;
    out.reserve(cmap::skin_facts().size());
    for (const auto& [id, facts] : cmap::skin_facts()) {
        if (!wardrobe_slots(facts)) continue;
        WardrobeSkin s;
        s.skin = id;
        s.facts = facts;
        s.token = cmap::skin_token(id);
        s.name = content_name_copy(cmap::CONTENT_TYPE_SKIN, id).value_or(std::string());
        const std::vector<uint32_t>& files = cmap::resolve_all(cmap::CONTENT_TYPE_SKIN, id);
        s.files.assign(files.begin(), files.begin() + static_cast<ptrdiff_t>(std::min<size_t>(files.size(), 3)));
        // The model comes first, then the icon. One file alone (some 400 skins) can be either.
        if (facts.type != cmap::SkinFacts::kArmor)
            s.model = files.size() > 1 || (files.size() == 1 && is_model(files.front()));
        out.push_back(std::move(s));
    }
    for (const auto& [id, skins] : cmap::outfits()) {
        WardrobeSkin s;
        s.skin = id;
        s.outfit = true;
        const auto coat = std::find_if(skins.begin(), skins.end(), [](uint32_t skin) {
            const auto it = cmap::skin_facts().find(skin);
            return it != cmap::skin_facts().end() && wardrobe_slots(it->second) == bit(Slot::Chest);
        });
        if (coat != skins.end()) s.token = cmap::skin_token(*coat);
        s.name = content_name_copy(cmap::CONTENT_TYPE_OUTFIT, id).value_or(std::string());
        s.files = cmap::resolve_all(cmap::CONTENT_TYPE_OUTFIT, id);
        out.push_back(std::move(s));
    }
    return out;
}

} // namespace

std::vector<uint32_t> icon_order(std::vector<uint32_t> files) {
    if (files.size() > 1) std::swap(files[0], files[1]);
    return files;
}

std::vector<uint32_t> skin_icon_files(uint32_t skin) {
    std::vector<uint32_t> files = cmap::resolve_all(cmap::CONTENT_TYPE_SKIN, skin);
    if (files.size() > 3) files.resize(3);   // race variants follow
    return icon_order(std::move(files));
}

WardrobeIcon read_icon(Gw2Dat& dat, const std::vector<uint32_t>& files, int side) {
    for (uint32_t f : files)
        if (ripper::ImageRgba p = draw_file_icon(dat, f, side); !p.px.empty()) return {p.w, p.h, std::move(p.px)};
    return {};
}

bool is_bundle(const cmap::SkinFacts& f) { return f.type == cmap::SkinFacts::kWeapon && (f.part == 17 || f.part == 18); }

uint32_t wardrobe_slots(const cmap::SkinFacts& f) {
    if (f.type == cmap::SkinFacts::kBack) return bit(Slot::Back);
    if (f.type == cmap::SkinFacts::kArmor) {
        // cmap::SkinFacts::part; the breather (4) goes on the head too.
        constexpr Slot kArmor[] = {Slot::Chest, Slot::Legs, Slot::Gloves, Slot::Head, Slot::Head, Slot::Boots, Slot::Shoulders};
        return f.part < std::size(kArmor) ? bit(kArmor[f.part]) : 0u;
    }
    const WeaponKind* w = weapon_kind(f);
    return w ? w->slots : 0u;
}

std::vector<WardrobeRow> match_wardrobe(const std::vector<WardrobeSkin>& skins, const WardrobePieces& race) {
    std::vector<WardrobeRow> rows;
    rows.reserve(skins.size());
    for (const WardrobeSkin& s : skins) {
        WardrobeRow r;
        r.slots = s.outfit ? bit(Slot::Outfit) : wardrobe_slots(s.facts);
        if (!r.slots) continue;
        r.skin = s.skin;
        r.name = s.name;
        r.key = lower(s.name);
        r.facts = s.facts;
        // The icon is the second file, the first of a skin whose record names no model.
        r.icons = s.outfit ? s.files : icon_order(s.files);
        r.outfit = s.outfit;
        if (s.outfit) {
            r.fits = s.token && race.pieces.count({s.token, static_cast<int>(Slot::Chest)});
            r.model = r.fits || (s.token && race.any_tokens.count(s.token));
        } else if (s.facts.type == cmap::SkinFacts::kArmor) {
            r.fits = false;
            for (int slot = 0; slot < castlemist::render::character::kSlotCount; ++slot)
                if (r.slots & (1u << slot)) r.fits = r.fits || (s.token && race.pieces.count({s.token, slot}));
            r.model = r.fits || (s.token && race.any_tokens.count(s.token));
        } else {
            r.fits = r.model = s.model && !s.files.empty();
        }
        rows.push_back(std::move(r));
    }
    std::sort(rows.begin(), rows.end(), [](const WardrobeRow& a, const WardrobeRow& b) {
        if (a.key.empty() != b.key.empty()) return b.key.empty();
        return a.key != b.key ? a.key < b.key : a.skin < b.skin;
    });
    return rows;
}

std::vector<uint32_t> find_in_wardrobe(const std::vector<WardrobeRow>& rows, Slot slot, std::string_view query) {
    return find_in_wardrobe(rows, slot < Slot::Count ? bit(slot) : 0u, query);
}

std::vector<uint32_t> find_in_wardrobe(const std::vector<WardrobeRow>& rows, uint32_t slots, std::string_view query) {
    std::vector<uint32_t> fit, unfit, bundles;
    const std::vector<std::string> want = words(lower(query));
    const bool named = std::any_of(rows.begin(), rows.end(),
                                   [&](const WardrobeRow& r) { return (r.slots & slots) && !r.key.empty(); });
    for (uint32_t i = 0; i < rows.size(); ++i) {
        const WardrobeRow& r = rows[i];
        if (!(r.slots & slots) || (want.empty() && !r.fits)) continue;
        const bool number = want.size() == 1 && want.front() == std::to_string(r.skin);
        const bool bundle = is_bundle(r.facts);
        if (!number && bundle) {   // few have a name: they are found by "bundle" too
            const std::string key = r.key + " bundle";
            if (!std::all_of(want.begin(), want.end(), [&](const std::string& w) { return key.find(w) != std::string::npos; }))
                continue;
        } else if (!number) {
            if (named ? r.key.empty() : !want.empty()) continue;
            if (!std::all_of(want.begin(), want.end(), [&](const std::string& w) { return r.key.find(w) != std::string::npos; }))
                continue;
        }
        (bundle ? bundles : r.fits ? fit : unfit).push_back(i);
    }
    fit.insert(fit.end(), unfit.begin(), unfit.end());
    std::stable_partition(bundles.begin(), bundles.end(), [&](uint32_t i) { return rows[i].fits; });
    fit.insert(fit.end(), bundles.begin(), bundles.end());
    return fit;
}

std::vector<WardrobeRow> infusion_rows(const infusion::Table& table, const std::string& race,
                                       const std::function<std::string(uint32_t)>& name) {
    static const uint64_t kEyes[] = {castlemist::model::tokenizeBoneName("eyel"), castlemist::model::tokenizeBoneName("eyer")};
    std::vector<WardrobeRow> rows;
    const size_t split = std::min(race.find_first_of("FM", 1), race.size());
    const int who = infusion::race_index(race.substr(0, split));
    for (const infusion::Infusion& i : table.list) {
        const infusion::Effects& e = i.effects(who, race.substr(split) == "Male");
        WardrobeRow r;
        r.infusion = true;
        r.slots = kInfusionBit;
        r.skin = i.item;
        r.name = infusion::shared_name(i, name);
        if (r.name.empty()) r.name = "Infusion " + std::to_string(i.item);
        r.key = lower(r.name);
        if (i.icon) r.icons = {i.icon};
        r.fits = !e.empty();
        bool eyes = false, around = false;
        for (const infusion::Attached& a : e.attached)
            (std::find(std::begin(kEyes), std::end(kEyes), a.at) != std::end(kEyes) ? eyes : around) = true;
        const char* what = around ? "The effect around the body" : "The glow of the eyes";
        r.detail = e.on_surface() ? "Changes the body" : around ? "Effect around the body" : "Glowing eyes";
        if (eyes || around)
            r.hint = std::string(what) + (e.on_surface() ? " is not shown, and exports leave it out."
                                                         : " is all it does. It is not shown, and exports leave it out.");
        rows.push_back(std::move(r));
    }
    std::sort(rows.begin(), rows.end(), [](const WardrobeRow& a, const WardrobeRow& b) { return a.key != b.key ? a.key < b.key : a.skin < b.skin; });
    for (size_t i = rows.size(); i-- > 1;)   // two looks can share a name
        if (rows[i].key == rows[i - 1].key) rows[i].name += " (" + std::to_string(rows[i].skin) + ")";
    WardrobeRow none;
    none.infusion = true;
    none.slots = kInfusionBit;
    none.name = "None";
    none.key = "none";
    none.detail = "The character as it is";
    rows.insert(rows.begin(), std::move(none));
    return rows;
}

std::string wardrobe_detail(const WardrobeRow& r, const std::string& race) {
    if (r.infusion) return r.fits ? r.detail : "Does nothing on " + race;
    if (!r.fits) return r.model ? "Not made for " + race : r.facts.type == cmap::SkinFacts::kArmor ? "No piece for any race" : "No model found";
    if (r.outfit) return "Outfit";
    if (r.facts.type == cmap::SkinFacts::kBack) return "Back item";
    if (const WeaponKind* w = weapon_kind(r.facts)) return w->name;
    constexpr const char* kWeights[] = {"Clothing", "Light", "Medium", "Heavy"};
    return r.facts.weight < std::size(kWeights) ? kWeights[r.facts.weight] : "";
}

std::string wardrobe_name(const WardrobeRow& r) {
    return r.name.empty() ? (r.outfit ? "Outfit " : "Skin ") + std::to_string(r.skin) : r.name;
}

CharWardrobe::CharWardrobe(Gw2Dat& dat) : dat_(dat), worker_(std::make_unique<ToolWorker>()) {
    worker_->on_content_map = [this] { match(); };
    worker_->on_timer = [this](UINT_PTR id) {
        if (id == kIconTimer) return next_icons();
        if (id != kNamesTimer) return;
        downloading_ = names_download_active();
        if (downloading_) worker_->set_timer(kNamesTimer, kNamesEveryMs);
        match();
    };
}

CharWardrobe::~CharWardrobe() = default;

std::string CharWardrobe::note() const {
    switch (state_) {
    case State::NoRace: return "Build a race first.";
    case State::NoIndex: return "The list needs the index. Build it in " + castlemist::ui::shell::menu_place("tools.setup") + ", then press Rebuild here.";
    case State::NoMap: return "Reading the game's item data. This runs once after a game update.";
    case State::Loading: return "Making the list...";
    case State::NoNames:
        return downloading_ ? "Downloading names. They show up here as they come in."
                            : "Skins have no names yet. Download them once to search by name.";
    default: return downloading_ ? "Downloading names. More skins show up as they come in." : "";
    }
}

void CharWardrobe::load(const Editor& editor) {
    have_race_ = editor.live();
    pieces_ = editor.pieces();
    match();
}

void CharWardrobe::load(std::optional<WardrobePieces> race) {
    have_race_ = race.has_value();
    pieces_ = race ? std::move(*race) : WardrobePieces{};
    match();
}

void CharWardrobe::match() {
    const auto say = [this](State s) {
        const bool changed = s != state_;
        state_ = s;
        if (changed && on_rows) on_rows();
    };
    const unsigned gen = ++generation_;   // a list still being made is the last race's
    if (!have_race_) {
        rows_.clear();
        return say(State::NoRace);
    }
    if (!have_map()) {
        rows_.clear();
        // Notified when it is there; a map no one builds is asked for.
        const CmapEnsure e = ensure_content_map(worker_->window());
        if (e == CmapEnsure::NeedIndex || e == CmapEnsure::NeedDat) return say(State::NoIndex);
        if (!have_map()) return say(State::NoMap);
    }
    if (rows_.empty()) say(State::Loading);   // names that come in later change a list on show
    worker_->post(kMatchJob, dat_.file_info.file_path, [this, gen, pieces = pieces_, models = model_files_, map = std::make_shared<MapReader>()](Gw2Dat* dat) -> ToolWorker::Done {
        auto rows = std::make_shared<std::vector<WardrobeRow>>(match_wardrobe(all_skins(dat, *models), pieces));
        if (const auto table = dat ? infusion::table_of(*dat) : nullptr) {
            std::vector<WardrobeRow> more = infusion_rows(
                *table, pieces.race, [](uint32_t id) { return content_name_copy(cmap::CONTENT_TYPE_ITEM, id).value_or(std::string()); });
            rows->insert(rows->end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
        }
        return [this, gen, rows = std::move(rows)] {
            if (gen != generation_) return;
            // The items' names come in long after the skins': the same list is not put up again, scrolled to its top.
            const bool same = downloading_ && (state_ == State::Ready || state_ == State::NoNames) &&
                              std::equal(rows_.begin(), rows_.end(), rows->begin(), rows->end(), [](const WardrobeRow& a, const WardrobeRow& b) {
                                  return a.skin == b.skin && a.fits == b.fits && a.name == b.name;
                              });
            if (same) return;
            rows_ = std::move(*rows);
            state_ = !rows_.empty() && rows_.front().key.empty() ? State::NoNames : State::Ready;
            if (on_rows) on_rows();
        };
    });
}

void CharWardrobe::download_names() {
    if (!g_app || !g_app->hwnd_main) return;
    PostMessageW(g_app->hwnd_main, WM_COMMAND, ID_TOOLS_DOWNLOAD_NAMES, kNamesAsked);
    downloading_ = true;
    worker_->set_timer(kNamesTimer, kNamesEveryMs);
    if (on_rows) on_rows();
}

const WardrobeIcon* CharWardrobe::icon(const WardrobeRow& row, int side) {
    if (std::exchange(icon_side_, side) != side) {
        icons_ = RecentCache<WardrobeIcon>{kIconLimit};
        wanted_.clear();
    }
    const uint32_t key = row.icon_key();
    if (const WardrobeIcon* there = icons_.find(key)) return there;
    if (row.icons.empty()) return nullptr;
    const auto it = std::find_if(wanted_.begin(), wanted_.end(), [&](const auto& w) { return w.first == key; });
    if (it != wanted_.end()) std::rotate(it, it + 1, wanted_.end());
    else wanted_.emplace_back(key, row.icons);
    if (wanted_.size() > kWantedLimit) wanted_.erase(wanted_.begin());
    if (!decoding_ && !icon_timer_) {
        worker_->set_timer(kIconTimer, kIconRestMs);
        icon_timer_ = true;
    }
    return nullptr;
}

// One handful at a time, the rows asked for last first: a fast scroll never queues what it passed.
void CharWardrobe::next_icons() {
    icon_timer_ = false;
    if (decoding_ || wanted_.empty()) return;
    std::vector<std::pair<uint32_t, std::vector<uint32_t>>> now;
    for (; !wanted_.empty() && now.size() < kIconsAtOnce; wanted_.pop_back()) now.push_back(std::move(wanted_.back()));
    decoding_ = true;
    worker_->post(kIconJob, dat_.file_info.file_path, [this, side = icon_side_, now = std::move(now)](Gw2Dat* dat) -> ToolWorker::Done {
        auto icons = std::make_shared<std::vector<std::pair<uint32_t, WardrobeIcon>>>();
        for (const auto& [skin, files] : now) icons->emplace_back(skin, dat ? read_icon(*dat, files, side) : WardrobeIcon{});
        return [this, side, icons = std::move(icons)] {
            decoding_ = false;
            if (side != icon_side_) return next_icons();
            std::vector<uint32_t> came;
            for (auto& [skin, icon] : *icons) {
                came.push_back(skin);
                icons_.put(skin, std::move(icon));
            }
            next_icons();
            if (on_icons) on_icons(came);
        };
    });
}

} // namespace castlemist::ui::char_editor
