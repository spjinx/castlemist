/// @file
/// @brief The armor sets behind the shell's window (castlemist/ui/shell_armor.h).

#include "castlemist/ui/shell_armor.h"

#include "detail/app_state.h"
#include "detail/dye_list.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <cctype>
#include <exception>
#include <filesystem>
#include <sstream>

#include "castlemist/exportgltf/texture_issues.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/look.h"
#include "castlemist/ripper/thumbnail.h"
#include "castlemist/ripper/vrchat.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_tools.h"
#include "castlemist/ui/shell_windows.h"

namespace castlemist::ui::shell {
namespace {

namespace ar = castlemist::armor;
namespace ch = castlemist::character;
namespace rp = castlemist::ripper;

constexpr int kPreviewJob = 1, kLoadJob = 2, kIconJob = 3;   // ToolWorker keys: the newest replaces a queued one
constexpr UINT_PTR kRestTimer = 1, kNamesTimer = 2;
constexpr size_t kIconLimit = 512;
constexpr const char* kNoFile = "Open Gw2.dat first (File > Open).";
constexpr const char* kMapBuilding = "The content map is being built. This happens once and takes a few minutes.";

// The page's rows: the land slots as a set page lists them, then the aquatic helm.
constexpr std::array<uint8_t, ArmorTool::kSlots> kRowSlots = {ar::Helm,     ar::Shoulders, ar::Coat,       ar::Gloves,
                                                              ar::Leggings, ar::Boots,     ar::HelmAquatic};
constexpr const char* kSlotLabels[ArmorTool::kSlots] = {"Helm", "Shoulders", "Coat", "Gloves", "Leggings", "Boots", "Aquatic helm"};

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string counted(size_t n, const char* one, const char* many) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s + " " + (n == 1 ? one : many);
}

std::string piece_label(const ar::Piece& p) {
    return !p.name.empty() ? p.name : !p.code.empty() ? p.code : "Skin " + std::to_string(p.skin_id);
}

std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : ", ") + s;
    return out;
}

// Holds the shared content map for as long as a job that reads it exists, run or not.
struct MapReader {
    MapReader() { acquire_content_map_reader(); }
    ~MapReader() { release_content_map_reader(); }
    MapReader(const MapReader&) = delete;
    MapReader& operator=(const MapReader&) = delete;
};

// ---- what a worker runs ----------------------------------------------------------------

ArmorTool::Composed compose_set(const ArmorTool::Work& w) {
    ArmorTool::Composed out;
    auto model = std::make_shared<ModelPreview>();
    rp::AssemblyOptions opt = w.assembly.options;
    opt.game_materials = true;   // for the view's Shader mode
    const rp::AssemblyReport report = rp::assemble_character_model(w.assembly.manifest, w.dat_path, *model, opt);
    if (!report.ok) {
        out.error = report.error;
        return out;
    }
    rp::glow_into_diffuse(*model);
    fit_model_bounds(*model);   // an assembled model comes without its bounds
    // "under the Coat (its hideFlags)": a long coat takes the shoulders' place, as in the game.
    for (const rp::AssemblyPart& p : report.parts)
        if (p.status == "hidden" && p.reason.starts_with("under the ")) out.hidden[p.name] = "U" + p.reason.substr(1, p.reason.find(" (") - 1);
    out.model = std::move(model);
    return out;
}

// What an export's message ends with: textures that could not be read or saved, and warnings.
// A material that names no texture for a slot lost nothing, so those are not counted here.
std::string export_notes(const rp::AssemblyReport& r) {
    std::string out;
    std::vector<exportgltf::TextureIssue> lost = r.missingTextures;
    std::erase_if(lost, [](const exportgltf::TextureIssue& i) { return i.reason == extract::MissingTextureReason::NoSource; });
    if (!lost.empty()) out += " " + exportgltf::texture_issue_summary(lost);
    for (const std::string& w : r.warnings) out += " " + w;
    return out;
}

ArmorTool::Written write_set(const ArmorTool::Work& w, ArmorTool::Export kind, const std::string& target) {
    ArmorTool::Written out;
    // The aquatic helm is never worn with the land helm: only the pieces export writes it.
    const auto worn = std::count_if(w.assembly.manifest.pieces.begin(), w.assembly.manifest.pieces.end(),
                                    [](const ch::ManifestPiece& p) { return p.slot != ar::slot_name(ar::HelmAquatic); });
    const std::string pieces = counted(static_cast<size_t>(worn), "armor piece", "armor pieces");
    if (kind == ArmorTool::Export::VRChat) {
        rp::VrchatOptions vrc;
        if (w.job) {
            vrc.progress = w.job.get();
            vrc.cancel = w.job->cancel_flag();
        }
        const rp::VrchatReport r = rp::export_vrchat(w.assembly.manifest, w.dat_path, target, w.assembly.options, vrc);
        out.ok = r.ok && !(r.fbx.empty() && w.job && w.job->cancelled());
        if (!out.ok) out.message = r.error;
        else if (!r.fbx.empty()) out.message = "Saved " + r.fbx + " with " + pieces + ". The setup notes are beside it.";
        else out.message = "Saved " + r.glb + " with " + pieces + ". There is no .fbx: " + r.blender;
        if (out.ok) out.message += export_notes(r.assembly);
        return out;
    }
    std::vector<std::string> covered;
    const bool one_file = kind == ArmorTool::Export::Character;
    const rp::AssemblyReport r =
        one_file ? ar::export_set_glb(w.assembly, w.dat_path, target, &covered)
                 : rp::assemble_character_separate(w.assembly.manifest, w.dat_path, target, w.assembly.options);
    out.ok = r.ok;
    if (!r.ok) {
        out.message = r.error;
        return out;
    }
    if (one_file) {
        out.message = "Saved " + target + " with " + pieces + ".";
        if (!covered.empty())
            out.message += " The body under the armor is in the file too. If skin shows through, hide " + joined(covered) + ".";
    } else {
        std::set<std::string> files;
        for (const rp::AssemblyPart& p : r.parts)
            if (!p.file.empty()) files.insert(p.file);
        out.message = "Saved " + counted(files.size(), "file", "files") + " in " + target + ".";
    }
    out.message += export_notes(r);
    return out;
}

} // namespace

/// One row of the full list: a set, or one name of a set that has several.
struct ArmorTool::Entry {
    const ar::ArmorSet* set = nullptr;
    std::string variant;   ///< "" for a set with one name
    std::string label;
    std::string search;    ///< everything the search looks in, in lower case
};

struct ArmorTool::Impl {
    std::shared_ptr<const ar::Catalogue> cat;
    std::shared_ptr<const composite::Composite> comp;
    std::vector<Entry> entries;    // point into cat
    std::vector<uint32_t> shown;   // the listed entries
    int current = -1;              // the entry on show
    std::string dat;               // the archive the list was read from
    bool loading = false;          // a read of the list is queued or running
    bool has_model = false;        // the preview shows a model
    std::string model_body;        // the body it stands on: the view stays while that does
    unsigned preview_gen = 0;
    char_editor::RecentCache<Icon> icons{kIconLimit};   // by skin
    std::vector<uint32_t> icons_asked;   // the skins of the newest icon job
    unsigned icon_gen = 0;               // counts the archives: an older one's icons are dropped
    ToolWorker worker;             // last: its results use everything above
    ToolWorker icon_worker;        // of its own, so icons never wait for a preview
};

ArmorTool::Host ArmorTool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.ensure_map = [](HWND notify) {
        switch (ensure_content_map(notify)) {
        case CmapEnsure::Ready: return Map::Ready;
        case CmapEnsure::Building:
        case CmapEnsure::Started: return Map::Building;
        case CmapEnsure::NeedDat: return Map::NeedDat;
        case CmapEnsure::NeedIndex: return Map::NeedIndex;
        case CmapEnsure::InUse: break;
        }
        return Map::InUse;
    };
    h.map_ready = [] { return !content_map_building() && content_map_current(); };
    h.compose = compose_set;
    h.write = write_set;
    h.get_names = [] {
        if (g_app && g_app->hwnd_main) SendMessageW(g_app->hwnd_main, WM_COMMAND, ID_TOOLS_DOWNLOAD_NAMES, kNamesAsked);
    };
    h.getting_names = [] { return names_download_active(); };
    h.icon_files = char_editor::skin_icon_files;
    h.read_icon = [](Gw2Dat* dat, const std::vector<uint32_t>& files, int side) { return dat ? char_editor::read_icon(*dat, files, side) : Icon{}; };
    return h;
}

ArmorTool::ArmorTool(HWND top, Host host) : impl_(std::make_unique<Impl>()), host_(std::move(host)) {
    if (top) surface_ = ModelSurface::create(top);
    pieces_.resize(kSlots);
    impl_->worker.on_timer = [this](UINT_PTR id) {
        if (id == kRestTimer) return load_preview();
        if (id != kNamesTimer) return;
        if (host_.getting_names && host_.getting_names()) return impl_->worker.set_timer(kNamesTimer, 1000);
        if (host_.map_ready()) load();   // with the names that came
        else start();
    };
    impl_->worker.on_content_map = [this] {
        if (host_.map_ready()) return load();
        why_empty_ = "The content map could not be built. Click Try again.";
        set_status(why_empty_);
        emit(Sets);
    };
    impl_->worker.on_archive = [this](bool another) {
        if (another) archive_changed();
        else if (!loaded()) start();   // it waited for the index
    };
    fill_page();
    fill_dyes();
}

ArmorTool::~ArmorTool() = default;

void ArmorTool::emit(unsigned changes) {
    if (on_change) on_change(changes);
}

void ArmorTool::set_status(std::string s) {
    status_ = std::move(s);
    emit(Status);
}

bool ArmorTool::loaded() const { return impl_->cat != nullptr; }

const std::vector<std::string>& ArmorTool::races() {
    static const std::vector<std::string> v = {"Asura", "Charr", "Human", "Norn", "Sylvari"};
    return v;
}

const ArmorTool::Entry* ArmorTool::entry() const {
    return impl_->current >= 0 ? &impl_->entries[static_cast<size_t>(impl_->current)] : nullptr;
}

const ar::ArmorSet* ArmorTool::current() const { return entry() ? entry()->set : nullptr; }

const ar::SetSlot* ArmorTool::slot_of(int row) const {
    return current() && row >= 0 && row < kSlots ? current()->slot(kRowSlots[static_cast<size_t>(row)]) : nullptr;
}

std::string ArmorTool::title() const {
    const Entry* e = entry();
    return e ? e->label + " (" + ar::weight_name(e->set->weight) + ")" : std::string();
}

std::string ArmorTool::race_key() const { return races()[static_cast<size_t>(race_)] + (female_ ? "Female" : "Male"); }
std::string ArmorTool::body_name() const { return races()[static_cast<size_t>(race_)] + (female_ ? " Female" : " Male"); }

// ---- reading the sets --------------------------------------------------------------------

void ArmorTool::start() {
    if (busy()) return;
    std::string why = kNoFile;
    if (!host_.dat_path().empty())
        switch (host_.ensure_map(impl_->worker.window())) {
        case Map::Ready: return load();
        case Map::Building: why = kMapBuilding; break;
        case Map::NeedDat: break;
        case Map::NeedIndex: why = needs_index(); break;
        case Map::InUse: why = "The content map is in use. Click Try again in a moment."; break;
        }
    why_empty_ = why;
    set_status(why);
    emit(Sets);
}

// The sets are the old archive's. The search, the race and the dyes stay, and so does the set on show
// when the open archive has it.
void ArmorTool::archive_changed() {
    Impl& im = *impl_;
    if (entry()) kept_key_ = entry()->set->key, kept_variant_ = entry()->variant;
    im.entries.clear();
    im.shown.clear();
    im.current = -1;
    im.cat.reset();
    im.comp.reset();
    im.dat.clear();
    row_ = -1;
    hidden_.clear();
    why_empty_ = "Reading the armor sets...";
    fill_page();
    emit(Sets | Page);
    request_preview(true);
    start();
}

void ArmorTool::load() {
    if (impl_->loading) return;   // a second one would take the place of the first
    impl_->loading = true;
    ++busy_;
    why_empty_ = "Reading the armor sets...";
    set_status(why_empty_);
    emit(Sets);
    const std::filesystem::path names = std::filesystem::path(cmap_cache_path()).replace_filename(L"content_names.tsv");
    auto reader = std::make_shared<MapReader>();
    impl_->worker.post(kLoadJob, host_.dat_path(), [this, names, reader, path = host_.dat_path(), archive = archive_generation()](Gw2Dat* dat) mutable -> ToolWorker::Done {
        std::shared_ptr<ar::Catalogue> cat;
        std::shared_ptr<const composite::Composite> comp;
        std::string error;
        try {
            cat = std::make_shared<ar::Catalogue>(ar::group(ar::inputs_from_content_map(ar::read_skin_names(names))));
            if (dat) {
                if (std::optional<composite::Composite> c = rp::load_composite(*dat, &error))
                    comp = std::make_shared<const composite::Composite>(std::move(*c));
            } else {
                error = "Gw2.dat could not be opened";
            }
        } catch (const std::exception& e) {
            cat.reset();
            error = e.what();
        }
        reader.reset();
        return [this, path = std::move(path), archive, cat = std::move(cat), comp = std::move(comp), error = std::move(error)] {
            --busy_;
            impl_->loading = false;
            if (path != host_.dat_path() || archive != archive_generation()) return start();   // another one was opened meanwhile
            if (!cat || cat->sets.empty()) {
                why_empty_ = "No armor sets were found. " +
                             (error.empty() ? "The content map may be out of date: see " + menu_place("tools.data-status") + "." : error);
                set_status(why_empty_);
                emit(Sets);
                return;
            }
            set_catalogue(cat, comp);
            if (!comp) set_status("The list of armor models could not be read: " + error);
        };
    });
}

void ArmorTool::set_catalogue(std::shared_ptr<const ar::Catalogue> sets, std::shared_ptr<const composite::Composite> comp) {
    Impl& im = *impl_;
    const std::string key = entry() ? entry()->set->key : kept_key_, variant = entry() ? entry()->variant : kept_variant_;
    kept_key_.clear();
    im.entries.clear();
    im.shown.clear();
    im.current = -1;
    if (im.dat != host_.dat_path()) {
        im.icons = char_editor::RecentCache<Icon>(kIconLimit);
        im.icons_asked.clear();
        ++im.icon_gen;
    }
    im.dat = host_.dat_path();
    im.cat = std::move(sets);
    im.comp = std::move(comp);
    for (const ar::ArmorSet& s : im.cat->sets) {
        const std::string common = lower(s.key + "\n" + s.code + "\n" + ar::weight_name(s.weight));
        if (s.variants.empty()) {
            Entry e{&s, {}, s.label(), common + "\n" + lower(s.label())};
            for (const std::string& n : s.other_names) e.search += "\n" + lower(n);
            for (const ar::SetSlot& sl : s.slots) {
                e.search += "\n" + lower(sl.primary.name);
                for (const ar::Piece& p : sl.alternates) e.search += "\n" + lower(p.name);
            }
            im.entries.push_back(std::move(e));
        }
        // A set with several names is listed under each: a norn player looks for "Sheepskin".
        for (const ar::Variant& v : s.variants) {
            Entry e{&s, v.name, v.name, common + "\n" + lower(v.name)};
            for (size_t i = 0; i < s.slots.size() && i < v.skins.size(); ++i) {
                if (s.slots[i].primary.skin_id == v.skins[i]) e.search += "\n" + lower(s.slots[i].primary.name);
                for (const ar::Piece& p : s.slots[i].alternates)
                    if (p.skin_id == v.skins[i]) e.search += "\n" + lower(p.name);
            }
            im.entries.push_back(std::move(e));
        }
    }
    // Game names first, from A to Z, then the sets that only have a hidden code.
    std::stable_sort(im.entries.begin(), im.entries.end(), [](const Entry& a, const Entry& b) {
        const bool ca = a.set->display_name.empty(), cb = b.set->display_name.empty();
        if (ca != cb) return cb;
        const std::string la = lower(a.label), lb = lower(b.label);
        return la != lb ? la < lb : a.set->weight < b.set->weight;
    });
    for (size_t i = 0; i < im.entries.size(); ++i)
        if (!key.empty() && im.entries[i].set->key == key && im.entries[i].variant == variant) im.current = static_cast<int>(i);
    all_dyes_.clear();
    if (host_.map_ready())
        if (const cmap::Palette* p = rp::dye_palette())
            for (const cmap::PaletteColor* c : dyes_by_colour(*p)) {
                const auto rgb = rp::dye_swatch(*p, *c, 0);
                const std::string n = rp::color_name(c->id);
                all_dyes_.push_back(DyeCell{c->id, uint32_t(rgb[0]) << 16 | uint32_t(rgb[1]) << 8 | rgb[2],
                                            n.empty() ? "Dye " + std::to_string(c->id) : n});
            }
    filter_dyes();
    refill();
    fill_page();
    fill_dyes();
    set_status(names_missing() ? "There are no names for the sets, so they show their hidden codes. Click Get names."
               : entry()       ? ""
                               : "Pick a set to see it.");
    emit(Page | Dyes | Palette);
    request_preview(true);   // or no model, when the set on show is gone
    show_waiting();
}

bool ArmorTool::names_missing() const {
    return loaded() && !impl_->cat->sets.empty() &&
           std::all_of(impl_->cat->sets.begin(), impl_->cat->sets.end(), [](const ar::ArmorSet& s) { return s.display_name.empty(); });
}

void ArmorTool::get_names() {
    if (!host_.get_names) return;
    host_.get_names();
    if (host_.getting_names && !host_.getting_names()) return set_status("The names could not be downloaded.");
    set_status("Downloading the game's names. The list changes when they are here.");
    impl_->worker.set_timer(kNamesTimer, 1000);
}

// ---- the list ----------------------------------------------------------------------------

size_t ArmorTool::set_count() const { return impl_->shown.size(); }

ArmorTool::SetRow ArmorTool::set_row(size_t row) const {
    if (row >= impl_->shown.size()) return {};
    const Entry& e = impl_->entries[impl_->shown[row]];
    return SetRow{e.label, ar::weight_name(e.set->weight), std::max(e.set->land_pieces(), e.set->slots.empty() ? 0 : 1),
                  e.set->display_name.empty()};
}

std::string ArmorTool::count_text() const {
    if (!loaded()) return {};
    const std::string all = counted(impl_->entries.size(), "set", "sets");
    const std::string some = counted(impl_->shown.size(), "", "");   // "339 "
    return some + "of " + all;
}

std::string ArmorTool::empty_text() const {
    if (!loaded()) return why_empty_;
    return full_only_ ? "No full set matches. Turn off \"Full sets only\" to see the rest." : "No set matches.";
}

void ArmorTool::set_filter(const std::string& text) {
    if (text == filter_) return;
    filter_ = text;
    if (loaded()) refill();
}

void ArmorTool::set_weight(int weight) {
    if (weight == weight_ || weight > ar::Heavy) return;
    weight_ = weight;
    if (loaded()) refill();
}

void ArmorTool::set_full_only(bool on) {
    if (on == full_only_) return;
    full_only_ = on;
    if (loaded()) refill();
}

// The rows the filters leave. The set on show stays on show, listed or not; the view stays
// on its entries.
void ArmorTool::refill() {
    Impl& im = *impl_;
    std::vector<std::string> words;
    std::istringstream in(lower(filter_));
    for (std::string w; in >> w;) words.push_back(w);
    const std::vector<uint32_t> before = std::move(im.shown);
    const anchor::View view = view_of ? view_of() : anchor::View{0, 26, 0};
    im.shown.clear();
    for (size_t i = 0; i < im.entries.size(); ++i) {
        const Entry& e = im.entries[i];
        if (weight_ >= 0 && e.set->weight != weight_) continue;
        if (full_only_ && !e.set->complete()) continue;
        if (!std::all_of(words.begin(), words.end(), [&](const std::string& w) { return e.search.find(w) != std::string::npos; }))
            continue;
        im.shown.push_back(static_cast<uint32_t>(i));
    }
    const anchor::Result a =
        anchor::reanchor(before, im.shown, im.current >= 0 ? static_cast<uint32_t>(im.current) : anchor::kNoKey, view);
    row_ = a.selected_row;
    scroll_ = a.scroll;
    emit(Sets);
}

int ArmorTool::find_row(const std::string& name, int weight) const {
    const std::string want = lower(name);
    for (size_t i = 0; i < impl_->shown.size(); ++i) {
        const Entry& e = impl_->entries[impl_->shown[i]];
        if (lower(e.label) == want && (weight < 0 || e.set->weight == weight)) return static_cast<int>(i);
    }
    return -1;
}

std::optional<character::FavoriteThing> ArmorTool::picked_thing() const {
    const Entry* e = entry();
    if (!e) return std::nullopt;
    uint32_t icon = 0;
    if (host_.icon_files && host_.map_ready && host_.map_ready())
        for (const PieceRow& p : pieces_)
            if (!icon && p.skin)
                if (const std::vector<uint32_t> files = host_.icon_files(p.skin); !files.empty()) icon = files.front();
    return favorite_thing(favorite::kArmorSet, id_of(*e), title(), icon);
}

int64_t ArmorTool::id_of(const Entry& e) { return favorite_id_of_words(e.variant.empty() ? e.set->key : e.set->key + "\n" + e.variant); }

void ArmorTool::show_favorite(const std::string& kind, int64_t id) {
    wait_.ask(kind, id);
    show_waiting();
}

void ArmorTool::show_waiting() {
    if (!loaded()) return;
    const auto want = wait_.take();
    if (!want) return;
    const Impl& im = *impl_;
    const auto it = std::ranges::find_if(im.entries, [&](const Entry& e) { return id_of(e) == want->second; });
    if (it == im.entries.end()) {
        wait_.missing(*want);
        return set_status(wait_.gone());
    }
    const auto at = static_cast<uint32_t>(it - im.entries.begin());
    const auto row = [&] { return static_cast<int>(std::ranges::find(im.shown, at) - im.shown.begin()); };
    if (static_cast<size_t>(row()) == im.shown.size()) {
        filter_.clear();
        weight_ = -1;
        full_only_ = false;
        refill();
    }
    select_set(row(), true);
    emit(Sets | Page);
    if (on_shown) on_shown(row());
}

// Whether the set's piece with this skin is for the race (a piece with no mark is for all).
static bool made_for(const ar::ArmorSet& set, uint32_t skin, uint8_t bit) {
    for (const ar::SetSlot& s : set.slots) {
        if (s.primary.skin_id == skin) return !s.primary.races || (s.primary.races & bit);
        for (const ar::Piece& p : s.alternates)
            if (p.skin_id == skin) return !p.races || (p.races & bit);
    }
    return true;
}

void ArmorTool::select_set(int row, bool at_once) {
    Impl& im = *impl_;
    if (row < 0 || row >= static_cast<int>(im.shown.size())) return;
    const int next = static_cast<int>(im.shown[static_cast<size_t>(row)]);
    row_ = row;
    if (next == im.current) {
        // A click on the set on show: one that still waits for the keyboard's rest loads now.
        if (at_once && !preview_busy_ && !im.has_model) request_preview(true);
        return;
    }
    im.current = next;
    off_.clear();
    choices_.clear();
    hidden_.clear();
    aquatic_ = false;
    // The body the user picked, unless the set has nothing for it: then one it was made for.
    const Entry& e = *entry();
    race_ = wanted_race_;
    female_ = wanted_female_;
    std::string moved;
    if (fit_count(e, race_, female_) == 0) {
        int best = 0;
        for (int r = 0; r < static_cast<int>(races().size()); ++r)
            for (const bool f : {wanted_female_, !wanted_female_})
                if (const int n = fit_count(e, r, f); n > best) best = n, race_ = r, female_ = f;
        if (best > 0)
            moved = e.label + " is not made for " + races()[static_cast<size_t>(wanted_race_)] +
                    (race_ == wanted_race_ ? wanted_female_ ? " Female" : " Male" : "") + ", so you see it on " + body_name() + ".";
    }
    if (body_type() >= static_cast<int>(body_types().size())) physique_ = -1;
    fill_page();
    fill_dyes();
    if (!busy()) status_ = moved;
    emit(Page | Dyes | Status);
    request_preview(at_once);
}

// How many land pieces of the set are made for this body, of those it would wear.
int ArmorTool::fit_count(const Entry& e, int race, bool female) const {
    const std::string name = races()[static_cast<size_t>(race)];
    const uint8_t bit = ar::race_bit(name);
    const ar::Variant* v = e.variant.empty() ? nullptr : e.set->variant(e.variant);
    if (v && v->races && !(v->races & bit)) return 0;
    if (!host_.map_ready()) return 1;   // not known yet: stay on the body picked
    ar::SetRequest r;
    r.race = name;
    r.gender = female ? "Female" : "Male";
    r.variant = e.variant;
    const ar::SetAssembly worn = ar::set_assembly(*e.set, r, impl_->comp.get());
    return static_cast<int>(std::count_if(worn.manifest.pieces.begin(), worn.manifest.pieces.end(), [&](const ch::ManifestPiece& p) {
        return p.slot != ar::slot_name(ar::HelmAquatic) && made_for(*e.set, p.skin_id, bit);
    }));
}

// ---- the set on show -----------------------------------------------------------------------

ar::SetRequest ArmorTool::request() const {
    ar::SetRequest r;
    r.race = races()[static_cast<size_t>(race_)];
    r.gender = female_ ? "Female" : "Male";
    r.physique = physique_;
    if (const Entry* e = entry()) r.variant = e->variant;
    r.choices = choices_;
    r.aquatic = aquatic_;
    if (dyed()) {
        std::array<ar::SetDye, 4> d;
        for (size_t c = 0; c < 4; ++c) d[c].color_id = dye_ids_[c];
        r.dyes = d;
    }
    return r;
}

ar::SetAssembly ArmorTool::every_piece() const {
    ar::SetRequest r = request();
    r.aquatic = true;
    return ar::set_assembly(*current(), r, impl_->comp.get());
}

std::optional<ArmorTool::Work> ArmorTool::work() const {
    if (!entry() || !host_.map_ready() || host_.dat_path() != impl_->dat) return std::nullopt;
    Work w;
    w.request = request();
    w.assembly = ar::set_assembly(*current(), w.request, impl_->comp.get());
    std::erase_if(w.assembly.manifest.pieces, [&](const ch::ManifestPiece& p) {
        return std::any_of(off_.begin(), off_.end(), [&](uint8_t s) { return p.slot == ar::slot_name(s); });
    });
    w.dat_path = host_.dat_path();
    return w;
}

void ArmorTool::fill_page() {
    const bool ready = entry() && host_.map_ready();
    const ar::SetAssembly all = ready ? every_piece() : ar::SetAssembly{};
    for (int i = 0; i < kSlots; ++i) {
        const uint8_t slot = kRowSlots[static_cast<size_t>(i)];
        const ar::SetSlot* s = slot_of(i);
        PieceRow row;
        row.slot = kSlotLabels[i];
        if (!s) {
            row.note = entry() ? "Not in this set" : "";
        } else {
            row.in_set = true;
            row.options = 1 + static_cast<int>(s->alternates.size());
            row.name = piece_label(s->primary);
            row.skin = s->primary.skin_id;
            const std::string name = ar::slot_name(slot);
            for (const ch::ManifestPiece& p : all.manifest.pieces)
                if (p.slot == name) row.fits = true, row.name = p.skin_name.empty() ? row.name : p.skin_name, row.skin = p.skin_id;
            row.on = row.fits && (i == kAquaticRow ? aquatic_ : !off_.count(slot));
            if (!ready) row.note = "Waiting for the content map";
            else if (!row.fits) {
                row.note = "No model";
                for (const std::string& m : all.missing)   // "Helm: not made for Charr Female"
                    if (m.starts_with(name + ": not made for ")) row.note = "Not made" + m.substr(name.size() + 10);
            } else if (!row.on) row.note = "Off";
            else if (i == kAquaticRow) row.note = "Only in Export pieces";
            else if (const auto h = hidden_.find(name); h != hidden_.end()) row.note = h->second;
        }
        pieces_[static_cast<size_t>(i)] = std::move(row);
    }
    ask_icons();
}

void ArmorTool::set_icon_side(int side) {
    if (std::exchange(icon_side_, side) == side) return;
    impl_->icons = char_editor::RecentCache<Icon>(kIconLimit);
    impl_->icons_asked.clear();
    ++impl_->icon_gen;
    ask_icons();
}

// The icons the page shows and that are not there yet, in one job.
void ArmorTool::ask_icons() {
    Impl& im = *impl_;
    if (!host_.icon_files || !host_.read_icon || !entry() || !host_.map_ready() || host_.dat_path() != im.dat) return;
    std::vector<uint32_t> skins;
    for (const PieceRow& p : pieces_)
        if (p.skin && !im.icons.find(p.skin)) skins.push_back(p.skin);
    if (skins.empty() || skins == im.icons_asked) return;
    im.icons_asked = skins;
    std::vector<std::pair<uint32_t, std::vector<uint32_t>>> files;
    for (uint32_t skin : skins) files.emplace_back(skin, host_.icon_files(skin));
    im.icon_worker.post(kIconJob, im.dat, [this, gen = im.icon_gen, skins = std::move(skins), files = std::move(files),
                                           read = host_.read_icon, side = icon_side_](Gw2Dat* dat) -> ToolWorker::Done {
        std::vector<std::pair<uint32_t, Icon>> icons;
        for (const auto& [skin, f] : files) {
            Icon icon;
            try {
                icon = read(dat, f, side);
            } catch (const std::exception&) {   // the row stays without one
            }
            icons.emplace_back(skin, std::move(icon));
        }
        return [this, gen, skins, icons = std::move(icons)]() mutable {
            if (gen != impl_->icon_gen) return;
            if (impl_->icons_asked == skins) impl_->icons_asked.clear();
            for (auto& [skin, icon] : icons) impl_->icons.put(skin, std::move(icon));
            emit(Icons);
        };
    });
}

const ArmorTool::Icon* ArmorTool::piece_icon(int row) const {
    if (row < 0 || row >= kSlots || !pieces_[static_cast<size_t>(row)].skin) return nullptr;
    return impl_->icons.find(pieces_[static_cast<size_t>(row)].skin);
}

// Something about the set or its body changed: the page, then the preview.
void ArmorTool::changed_look() {
    fill_page();
    fill_dyes();
    emit(Page | Dyes);
    if (entry()) request_preview(true);
}

void ArmorTool::set_piece_on(int row, bool on) {
    if (row < 0 || row >= kSlots || !pieces_[static_cast<size_t>(row)].fits || pieces_[static_cast<size_t>(row)].on == on) return;
    if (row == kAquaticRow) {   // never worn with the land helm: the preview does not change
        aquatic_ = on;
        fill_page();
        return emit(Page);
    }
    if (on) off_.erase(kRowSlots[static_cast<size_t>(row)]);
    else off_.insert(kRowSlots[static_cast<size_t>(row)]);
    changed_look();
}

std::vector<std::string> ArmorTool::piece_options(int row) const {
    std::vector<std::string> out;
    if (const ar::SetSlot* s = slot_of(row)) {
        out.push_back(piece_label(s->primary));
        for (const ar::Piece& p : s->alternates) out.push_back(piece_label(p));
    }
    return out;
}

int ArmorTool::piece_option(int row) const {
    const ar::SetSlot* s = slot_of(row);
    if (!s || !host_.map_ready()) return -1;
    for (const ch::ManifestPiece& p : every_piece().manifest.pieces) {
        if (p.slot != ar::slot_name(s->slot)) continue;
        if (p.skin_id == s->primary.skin_id) return 0;
        for (size_t i = 0; i < s->alternates.size(); ++i)
            if (p.skin_id == s->alternates[i].skin_id) return static_cast<int>(i) + 1;
    }
    return -1;
}

void ArmorTool::choose_piece(int row, int option) {
    const ar::SetSlot* s = slot_of(row);
    if (!s || option < 0 || option > static_cast<int>(s->alternates.size()) || option == piece_option(row)) return;
    choices_[s->slot] = option == 0 ? s->primary.skin_id : s->alternates[static_cast<size_t>(option) - 1].skin_id;
    changed_look();
}

void ArmorTool::open_piece(int row) {
    const ar::SetSlot* s = slot_of(row);
    if (!s || !impl_->comp || !host_.map_ready()) return;
    for (const ch::ManifestPiece& p : every_piece().manifest.pieces)
        if (p.slot == ar::slot_name(s->slot))
            if (const uint32_t model = ar::piece_model(*impl_->comp, race_key(), p.skin_token)) return navigate_to_file_id(model);
    set_status("This piece has no model to open.");
}

// ---- the body --------------------------------------------------------------------------------

void ArmorTool::body_changed() {
    wanted_race_ = race_;
    wanted_female_ = female_;
    // A swapped piece this body cannot wear goes back to the set's own.
    if (entry() && host_.map_ready() && !choices_.empty()) {
        const ar::SetAssembly worn = every_piece();
        std::erase_if(choices_, [&](const auto& c) {
            if (!made_for(*current(), c.second, ar::race_bit(races()[static_cast<size_t>(race_)]))) return true;
            return std::none_of(worn.manifest.pieces.begin(), worn.manifest.pieces.end(), [&](const ch::ManifestPiece& p) {
                return p.slot == ar::slot_name(c.first) && p.skin_id == c.second;
            });
        });
    }
    if (body_type() >= static_cast<int>(body_types().size())) physique_ = -1;
    if (!busy()) set_status("");
    changed_look();
}

void ArmorTool::set_race(int index) {
    if (index < 0 || index >= static_cast<int>(races().size()) || index == race_) return;
    race_ = index;
    body_changed();
}

void ArmorTool::set_female(bool on) {
    if (on == female_) return;
    female_ = on;
    body_changed();
}

std::vector<std::string> ArmorTool::body_types() const {
    std::vector<std::string> out = {"Default"};
    if (const composite::CompositeRace* r = impl_->comp ? impl_->comp->race(race_key()) : nullptr)
        for (size_t i = 1; i <= r->body_bone_scales.size(); ++i) out.push_back("Body type " + std::to_string(i));
    return out;
}

void ArmorTool::set_body_type(int index) {
    if (index < 0 || index >= static_cast<int>(body_types().size()) || index == body_type()) return;
    physique_ = index - 1;
    changed_look();
}

// ---- the dyes --------------------------------------------------------------------------------

bool ArmorTool::dyed() const {
    return std::any_of(dye_ids_.begin(), dye_ids_.end(), [](uint32_t id) { return id != ar::kDyeOwn; });
}

void ArmorTool::fill_dyes() {
    uint8_t used = 0;
    if (const std::optional<Work> w = work()) {
        if (!impl_->comp) used = 0xF;
        else
            for (const ch::ManifestPiece& p : w->assembly.manifest.pieces)
                used |= ar::piece_dye_channels(*impl_->comp, race_key(), p.skin_token);
    }
    for (size_t c = 0; c < 4; ++c) {
        DyeRow row;
        row.used = (used >> c) & 1;
        row.set = dye_ids_[c] != ar::kDyeOwn;
        row.name = row.set ? "Dye " + std::to_string(dye_ids_[c]) : entry() && !row.used ? "Not used" : "Own color";
        if (row.set)
            for (const DyeCell& d : all_dyes_)
                if (d.id == dye_ids_[c]) row.name = d.name, row.rgb = d.rgb;
        dye_rows_[c] = std::move(row);
    }
}

void ArmorTool::filter_dyes() {
    const std::string want = lower(dye_filter_);
    shown_dyes_.clear();
    for (const DyeCell& d : all_dyes_)
        if (want.empty() || lower(d.name).find(want) != std::string::npos) shown_dyes_.push_back(d);
}

int ArmorTool::palette_current() const {
    if (channel_ < 0) return -1;
    for (size_t i = 0; i < shown_dyes_.size(); ++i)
        if (shown_dyes_[i].id == dye_ids_[static_cast<size_t>(channel_)]) return static_cast<int>(i);
    return -1;
}

void ArmorTool::open_channel(int channel) {
    channel_ = channel == channel_ || channel < 0 || channel > 3 ? -1 : channel;
    emit(Dyes);
}

void ArmorTool::set_dye_filter(const std::string& text) {
    if (text == dye_filter_) return;
    dye_filter_ = text;
    filter_dyes();
    emit(Palette | Dyes);
}

void ArmorTool::pick_dye(int cell) {
    if (channel_ >= 0 && cell >= 0 && cell < static_cast<int>(shown_dyes_.size()))
        set_dye(channel_, shown_dyes_[static_cast<size_t>(cell)].id);
}

void ArmorTool::set_dye(int channel, uint32_t color_id) {
    if (channel < 0 || channel > 3 || dye_ids_[static_cast<size_t>(channel)] == color_id) return;
    dye_ids_[static_cast<size_t>(channel)] = color_id;
    fill_dyes();
    emit(Dyes);
    if (entry()) request_preview(true);
}

void ArmorTool::clear_dyes() {
    if (!dyed()) return;
    dye_ids_.fill(ar::kDyeOwn);
    fill_dyes();
    emit(Dyes);
    if (entry()) request_preview(true);
}

// ---- the preview -----------------------------------------------------------------------------

void ArmorTool::request_preview(bool at_once) {
    if (at_once) {
        impl_->worker.kill_timer(kRestTimer);
        load_preview();
    } else {
        ++impl_->preview_gen;   // whatever is being composed is another set's
        impl_->worker.set_timer(kRestTimer, kRestMs);
    }
}

void ArmorTool::load_preview() {
    Impl& im = *impl_;
    const unsigned gen = ++im.preview_gen;
    preview_busy_ = false;
    const auto nothing = [&](std::string why) {
        im.has_model = false;
        im.model_body.clear();
        preview_note_ = std::move(why);
        if (surface_) surface_->set_model(nullptr);
        emit(Preview);
    };
    if (!entry()) return nothing("");
    if (host_.dat_path().empty()) return nothing(kNoFile);
    if (!host_.map_ready()) {
        nothing("The preview waits for the content map.");
        return start();
    }
    if (host_.dat_path() != im.dat) {
        nothing("Reading the armor sets of this Gw2.dat...");
        return start();
    }
    const std::string body = body_name();
    size_t left_out = 0, fits = 0;
    for (int i = 0; i < kAquaticRow; ++i) {
        const PieceRow& p = pieces_[static_cast<size_t>(i)];
        fits += p.fits;
        left_out += p.in_set && !p.fits;
    }
    if (fits == 0) return nothing(title() + " has no piece for " + body + ". Pick another race.");
    if (host_.needs_view && !surface_) return nothing("The 3D view could not be opened on this computer.");
    std::optional<Work> w = work();
    size_t worn = 0;
    for (const ch::ManifestPiece& p : w->assembly.manifest.pieces) worn += p.slot != ar::slot_name(ar::HelmAquatic);
    std::string note = title() + " on " + body + " \xC2\xB7 " + counted(worn, "piece", "pieces");
    if (left_out) note += " \xC2\xB7 " + std::to_string(left_out) + " not made for this body";
    preview_busy_ = true;
    preview_note_ = "Loading " + title() + " on " + body + "...";
    emit(Preview);
    auto reader = std::make_shared<MapReader>();
    im.worker.post(kPreviewJob, {},
                   [this, gen, work = std::move(*w), body, note = std::move(note), run = host_.compose,
                    reader](Gw2Dat*) mutable -> ToolWorker::Done {
                       Composed c;
                       try {
                           c = run(work);
                       } catch (const std::exception& e) {
                           c = Composed{nullptr, e.what(), {}};
                       }
                       reader.reset();
                       return [this, gen, c = std::move(c), body, note = std::move(note)] {
                           if (gen != impl_->preview_gen) return;   // a newer choice is on its way
                           preview_busy_ = false;
                           ++previews_done_;
                           impl_->has_model = c.model != nullptr;
                           if (hidden_ != c.hidden) {
                               hidden_ = c.hidden;
                               fill_page();
                               emit(Page);
                           }
                           if (surface_) surface_->set_model(c.model, c.model && impl_->model_body == body);
                           impl_->model_body = c.model ? body : std::string();
                           preview_note_ = c.model ? note : "No preview: " + (c.error.empty() ? std::string("nothing to show") : c.error);
                           emit(Preview);
                       };
                   });
}

// ---- the exports -----------------------------------------------------------------------------

std::string ArmorTool::export_blocker(Export kind) const {
    if (!entry()) return "Pick a set first.";
    if (host_.dat_path().empty()) return kNoFile;
    if (!host_.map_ready()) return kMapBuilding;
    if (host_.dat_path() != impl_->dat) return "Another Gw2.dat was opened. Pick a set again to read its armor sets.";
    if (busy()) return "Wait for the work in progress to finish.";
    if (std::none_of(pieces_.begin(), pieces_.end(), [](const PieceRow& p) { return p.fits; }))
        return "This set has no piece for this body. Pick another race.";
    if (std::none_of(pieces_.begin(), pieces_.end(), [](const PieceRow& p) { return p.on; }))
        return "Every piece is off. Turn one on first.";
    if (kind != Export::Pieces && std::none_of(pieces_.begin(), pieces_.begin() + kAquaticRow, [](const PieceRow& p) { return p.on; }))
        return "Turn on another piece first. The aquatic helm is only in Export pieces.";
    return {};
}

std::wstring ArmorTool::file_name() const { return file_safe_name(utf8_to_wide(title() + " " + body_name())); }

std::wstring ArmorTool::export_target(Export kind, const std::wstring& chosen) const {
    if (kind == Export::Character) return chosen;
    return chosen + L"\\" + file_name() + (kind == Export::VRChat ? L" (VRChat)" : L"");
}

void ArmorTool::export_set(Export kind, const std::wstring& target) {
    if (const std::string why = export_blocker(kind); !why.empty()) return set_status(why);
    std::optional<Work> w = work();
    // The per-piece and VRChat files go into a folder of the set's own.
    const std::string out = wide_to_utf8(export_target(kind, target));
    ++busy_;
    set_status(kind == Export::VRChat ? "Saving " + title() + " for VRChat. Blender runs in the background..."
                                      : "Saving " + title() + "...");
    auto reader = std::make_shared<MapReader>();
    w->job = begin_export_job(ExportOwner::Armor, (kind == Export::VRChat ? "VRChat export: " : "Armor export: ") + title(), true);
    w->assembly.options.cancel = w->job->cancel_flag();   // the work holds the job
    if (kind != Export::VRChat) w->job->next("Building the character");
    impl_->worker.run([this, kind, out, work = std::move(*w), run = host_.write, reader]() mutable -> ToolWorker::Done {
        Written r;
        try {
            r = run(work, kind, out);
        } catch (const std::exception& e) {   // a full disk or a bad texture must not take the app down
            r = Written{false, e.what()};
        }
        reader.reset();
        const bool cancelled = work.job->cancelled() && !r.ok;
        work.job->finish();
        return [this, kind, out, cancelled, r = std::move(r)] {
            --busy_;
            if (cancelled) return set_status(kind == Export::Character ? "Export cancelled. No file was saved." : "Export cancelled. The folder is not complete: " + out);
            set_status(r.ok ? r.message : "Could not save the set: " + r.message);
        };
    });
}

} // namespace castlemist::ui::shell
