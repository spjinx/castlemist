/// @file
/// @brief Tools > Guild emblem: the controller (castlemist/ui/shell_emblem.h).

#include "castlemist/ui/shell_emblem.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "castlemist/exportgltf/png_cache.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/ripper/armor_preview.h"
#include "castlemist/ripper/look.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_tools.h"
#include "castlemist/ui/shell_windows.h"
#include "detail/app_state.h"
#include "detail/dye_list.h"
#include "detail/tool_worker.h"

namespace castlemist::ui::shell {

namespace rp = castlemist::ripper;
namespace ch = castlemist::character;

namespace {

constexpr int kDrawJob = 1, kTilesJob = 2, kModelJob = 3;   // a newer one takes the place of one that waits
constexpr size_t kTilesAtOnce = 24;

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

ImagePixels pixels(std::vector<uint8_t> rgba, int size) {
    ImagePixels p;
    p.width = p.height = size;
    p.rgba = std::make_shared<const std::vector<uint8_t>>(std::move(rgba));
    return p;
}

std::unique_ptr<ch::HttpClient> quiet_client() {
    ch::HttpRules rules;
    rules.agent = "Mozilla/5.0";
    rules.total_ms = 20000;
    rules.max_body = 1024 * 1024;
    rules.anonymous = true;
    return std::make_unique<ch::WinHttpClient>(rules);
}

/// @p bytes on the open clipboard.
bool put(UINT format, const std::vector<uint8_t>& bytes) {
    if (!format || bytes.empty()) return false;
    const HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes.size());
    if (!h) return false;
    if (void* p = GlobalLock(h)) {
        std::memcpy(p, bytes.data(), bytes.size());
        GlobalUnlock(h);
        if (SetClipboardData(format, h)) return true;   // the clipboard owns it now
    }
    GlobalFree(h);
    return false;
}

} // namespace

// ---- pure ------------------------------------------------------------------------------------

bool emblem_id_matches(uint32_t id, const std::string& typed) {
    std::string want;
    for (const char c : typed)
        if (c != ' ' && c != '#') want += c;
    return std::to_string(id).starts_with(want);
}

rp::Emblem random_emblem(const rp::EmblemLists& lists, const std::vector<uint32_t>& dyes, char_editor::Dice& dice) {
    rp::Emblem e;
    if (!lists.complete() || dyes.empty()) return e;
    e.background = dice.one_of(lists.backgrounds).id;
    e.foreground = dice.one_of(lists.foregrounds).id;
    for (uint32_t& c : e.colors) c = dice.one_of(dyes);
    return e;
}

std::vector<uint8_t> dib_v5(const std::vector<uint8_t>& rgba, int width, int height) {
    if (width <= 0 || height <= 0) return {};
    const size_t row = static_cast<size_t>(width) * 4, rows = static_cast<size_t>(height), size = row * rows;
    if (rgba.size() < size) return {};
    BITMAPV5HEADER h{};
    h.bV5Size = sizeof h;
    h.bV5Width = width;
    h.bV5Height = height;
    h.bV5Planes = 1;
    h.bV5BitCount = 32;
    h.bV5Compression = BI_BITFIELDS;
    h.bV5SizeImage = static_cast<DWORD>(size);
    h.bV5RedMask = 0x00FF0000;
    h.bV5GreenMask = 0x0000FF00;
    h.bV5BlueMask = 0x000000FF;
    h.bV5AlphaMask = 0xFF000000;
    h.bV5CSType = LCS_sRGB;
    h.bV5Intent = LCS_GM_IMAGES;
    std::vector<uint8_t> out(sizeof h + size);
    std::memcpy(out.data(), &h, sizeof h);
    for (size_t y = 0; y < rows; ++y) {
        const uint8_t* s = &rgba[(rows - 1 - y) * row];
        uint8_t* d = &out[sizeof h + y * row];
        for (size_t x = 0; x < row; x += 4) d[x] = s[x + 2], d[x + 1] = s[x + 1], d[x + 2] = s[x], d[x + 3] = s[x + 3];
    }
    return out;
}

GuildAnswer ask_guild(ch::HttpClient& http, const std::string& name) {
    const std::string api = "https://api.guildwars2.com/v2/guild/";
    const auto problem = [](const ch::HttpResponse& r) -> std::string {
        if (r.status == 200) return {};
        if (r.status == 0) return "The game's website did not answer. Are you online?";
        if (r.status == 429) return "The game's website asks to wait. Try again in a minute.";
        if (r.status == 404) return "The game's website does not know this guild.";
        return "The game's website cannot answer now. Try again later.";
    };
    const ch::HttpResponse found = http.get(api + "search?name=" + ch::url_encode(name), {});
    if (std::string p = problem(found); !p.empty()) return {std::nullopt, std::move(p)};
    const std::string id = rp::guild_id_from_search(found.body);
    if (id.empty()) return {std::nullopt, "No guild has this name. Type the full name, without the tag."};
    const ch::HttpResponse guild = http.get(api + id, {});
    if (std::string p = problem(guild); !p.empty()) return {std::nullopt, std::move(p)};
    std::optional<rp::Emblem> e = rp::emblem_from_guild(guild.body);
    if (!e) return {std::nullopt, "This guild has no emblem yet."};
    return {std::move(e), {}};
}

// ---- the tool --------------------------------------------------------------------------------

std::function<std::optional<std::wstring>(HWND, const std::wstring&)> EmblemTool::ask = [](HWND owner, const std::wstring& file) {
    return pick_save_file(owner, L"Save the emblem", L"PNG picture (*.png)\0*.png\0All files\0*.*\0", L"png", file);
};

EmblemTool::Host EmblemTool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.generation = [] { return archive_generation(); };
    h.ensure_dyes = [](HWND notify) -> std::string {
        switch (ensure_content_map(notify)) {
        case CmapEnsure::Ready: return {};
        case CmapEnsure::Building:
        case CmapEnsure::Started: return "Reading the game's dyes. The first time takes a minute...";
        case CmapEnsure::NeedDat: return needs_dat();
        case CmapEnsure::NeedIndex: return "The dyes show when this is done: " + needs_index();
        case CmapEnsure::InUse: break;
        }
        return "The game's dyes are in use. Close this window and open it again in a moment.";
    };
    h.palette = [](uint32_t id) { return id ? castlemist::cmap::palette(id) : rp::dye_palette(); };
    h.lists = [](Gw2Dat* dat) { return dat ? rp::load_emblem_lists(*dat) : rp::EmblemLists{}; };
    h.layers = [](Gw2Dat* dat, const rp::EmblemImage* bg, const rp::EmblemImage* fg, int size, rp::EmblemLayers& out) {
        return dat && rp::load_emblem_layers(*dat, bg, fg, size, out);
    };
    h.http = quiet_client;
    h.seed = static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    return h;
}

EmblemTool::EmblemTool(HWND top, Host host)
    : top_(top), host_(std::move(host)), worker_(std::make_unique<ToolWorker>()), dice_(host_.seed) {
    worker_->on_content_map = [this] {
        if (waiting_) read_dyes();
    };
    worker_->on_archive = [this](bool) {
        if (waiting_) read_dyes();   // the index came; tick() sees another archive
    };
}

EmblemTool::~EmblemTool() = default;

void EmblemTool::say(std::string text) {
    status_ = std::move(text);
    emit(Status);
}

bool EmblemTool::busy() const { return worker_->pending() > 0 || drawn_ != asked_; }

void EmblemTool::tick() {
    if (generation_ != host_.generation()) start();
}

void EmblemTool::start() {
    generation_ = host_.generation();
    lists_ = {};
    for (size_t i = 0; i < 2; ++i) tiles_[i].clear(), shown_[i].clear();
    colors_.clear();
    all_dyes_.clear();
    shown_dyes_.clear();
    game_dyes_.clear();
    before_.clear();
    if (emblem_.any() && !first_.any()) first_ = emblem_;   // of another archive: made again from this one
    emblem_ = {};
    picture_ = {};
    raw_.reset();
    on_ = 0;
    model_.reset();
    dressed_ = false;
    if (surface_) surface_->set_model(nullptr);
    waiting_ = false;
    const std::string dat = host_.dat_path();
    status_ = dat.empty() ? needs_dat() : "Reading the emblems...";
    emit(All);
    if (dat.empty()) return;
    worker_->post(0, dat, [this, gen = generation_, lists = host_.lists](Gw2Dat* d) -> ToolWorker::Done {
        auto got = std::make_shared<rp::EmblemLists>(lists(d));
        return [this, gen, got] {
            if (gen != generation_) return;
            if (!got->complete()) return say("The emblems were not found in this Gw2.dat.");
            lists_ = std::move(*got);
            filter(false);
            filter(true);
            read_dyes();
        };
    });
}

void EmblemTool::read_dyes() {
    if (!lists_.complete() || !all_dyes_.empty()) return;
    std::string wait = host_.ensure_dyes(worker_->window());
    waiting_ = !wait.empty();
    if (waiting_) return say(std::move(wait));
    const cmap::Palette* all = host_.palette(0);
    if (!all || all->colors.empty()) return say("The game's dyes were not found in this Gw2.dat.");
    for (const cmap::PaletteColor* c : dyes_by_colour(*all)) {
        const auto rgb = rp::dye_swatch(*all, *c, 0);
        const std::string name = rp::color_name(c->id);
        colors_[c->id] = *c;
        all_dyes_.push_back({c->id, uint32_t{rgb[0]} << 16 | uint32_t{rgb[1]} << 8 | rgb[2], name.empty() ? "Dye " + std::to_string(c->id) : name});
    }
    if (const cmap::Palette* p = host_.palette(rp::kEmblemPalette))
        for (const cmap::PaletteColor& c : p->colors)
            if (colors_.contains(c.id)) game_dyes_.push_back(c.id);
    if (game_dyes_.empty()) every_dye_ = true;
    filter_dyes();
    emblem_ = first_.any() ? first_ : random_emblem(lists_, random_dyes(), dice_);
    first_ = {};
    status_.clear();
    emit(All);
    draw();
    read_tiles();
}

size_t EmblemTool::total(bool foreground) const { return (foreground ? lists_.foregrounds : lists_.backgrounds).size(); }

const rp::EmblemImage* EmblemTool::find(bool foreground, uint32_t id) const {
    for (const rp::EmblemImage& i : foreground ? lists_.foregrounds : lists_.backgrounds)
        if (i.id == id) return &i;
    return nullptr;
}

void EmblemTool::filter(bool foreground) {
    std::vector<uint32_t>& out = shown_[foreground];
    out.clear();
    if (!foreground && search_[0].empty() && lists_.complete()) out.push_back(kNone);
    for (const rp::EmblemImage& i : foreground ? lists_.foregrounds : lists_.backgrounds)
        if (emblem_id_matches(i.id, search_[foreground])) out.push_back(i.id);
}

void EmblemTool::set_search(bool foreground, const std::string& text) {
    if (search_[foreground] == text) return;
    search_[foreground] = text;
    filter(foreground);
    emit(Lists);
}

ImagePixels EmblemTool::thumb(bool foreground, uint32_t id) const {
    const auto t = tiles_[foreground].find(id);
    return t == tiles_[foreground].end() ? ImagePixels{} : t->second.picture;
}

rp::ColorMatrix EmblemTool::matrix(uint32_t dye, bool lift) const {
    const auto c = colors_.find(dye);
    return rp::emblem_dye(c == colors_.end() ? cmap::PaletteColor{} : c->second, lift);
}

// The next few small pictures, then the ones after: the big picture gets its turn between them.
void EmblemTool::read_tiles() {
    struct Want {
        bool foreground;
        rp::EmblemImage image;
        std::shared_ptr<rp::EmblemLayers> layers;
    };
    auto want = std::make_shared<std::vector<Want>>();
    for (const bool foreground : {false, true})
        for (const rp::EmblemImage& i : foreground ? lists_.foregrounds : lists_.backgrounds)
            if (want->size() < kTilesAtOnce && !tiles_[foreground][i.id].read) want->push_back({foreground, i, nullptr});
    if (want->empty()) return;
    worker_->post(0, host_.dat_path(), [this, want, gen = generation_, read = host_.layers](Gw2Dat* d) -> ToolWorker::Done {
        for (Want& w : *want) {
            auto l = std::make_shared<rp::EmblemLayers>();
            if (!read(d, w.foreground ? nullptr : &w.image, w.foreground ? &w.image : nullptr, 128, *l)) continue;
            for (std::vector<uint8_t>* p : {&l->background, &l->picture})
                if (!p->empty()) *p = rp::shrink_picture(*p, l->size, kThumb);
            for (std::vector<uint8_t>& m : l->masks) m = rp::shrink_picture(m, l->size, kThumb);
            l->size = kThumb;
            w.layers = std::move(l);
        }
        return [this, want, gen] {
            if (gen != generation_) return;
            for (Want& w : *want) {
                Tile& t = tiles_[w.foreground][w.image.id];
                t.read = true;
                t.layers = std::move(w.layers);
            }
            draw_tiles();
            read_tiles();
        };
    });
}

void EmblemTool::draw_tiles() {
    struct Job {
        bool foreground;
        uint32_t id;
        std::shared_ptr<const rp::EmblemLayers> layers;
        ImagePixels made;
    };
    auto jobs = std::make_shared<std::vector<Job>>();
    const std::array<std::array<uint32_t, 2>, 2> now{{{emblem_.colors[0], 0}, {emblem_.colors[1], emblem_.colors[2]}}};
    for (const bool foreground : {false, true})
        for (const auto& [id, t] : tiles_[foreground])
            if (t.layers && (!t.picture.valid() || t.drawn != now[foreground])) jobs->push_back({foreground, id, t.layers, {}});
    if (jobs->empty()) return;
    const std::array<rp::ColorMatrix, 3> dyes{matrix(emblem_.colors[0], true), matrix(emblem_.colors[1], false), matrix(emblem_.colors[2], false)};   // as the game's own lists
    worker_->post(kTilesJob, {}, [this, jobs, dyes, now, gen = generation_](Gw2Dat*) -> ToolWorker::Done {
        for (Job& j : *jobs) {
            std::vector<uint8_t> rgba = rp::draw_emblem(*j.layers, dyes, 0);
            rp::solid_emblem(rgba);   // a dark background is hard to see as it is
            j.made = pixels(std::move(rgba), kThumb);
        }
        return [this, jobs, now, gen] {
            if (gen != generation_) return;
            for (Job& j : *jobs) {
                Tile& t = tiles_[j.foreground][j.id];
                t.picture = std::move(j.made);
                t.drawn = now[j.foreground];
            }
            emit(Thumbs);
        };
    });
}

void EmblemTool::draw() {
    if (!ready()) return;
    const auto copy_of = [](const rp::EmblemImage* i) { return i ? std::optional<rp::EmblemImage>(*i) : std::nullopt; };
    const std::array<rp::ColorMatrix, 3> dyes{matrix(emblem_.colors[0], false), matrix(emblem_.colors[1], false), matrix(emblem_.colors[2], false)};
    worker_->post(kDrawJob, host_.dat_path(),
                  [this, bg = copy_of(find(false, emblem_.background)), fg = copy_of(find(true, emblem_.foreground)), dyes,
                   flips = emblem_.flips, solid = solid_, under = under_, gen = generation_, ask = ++asked_, read = host_.layers](Gw2Dat* d) -> ToolWorker::Done {
        rp::EmblemLayers layers;
        ImagePixels made;
        std::shared_ptr<const std::vector<uint8_t>> raw;
        if (read(d, bg ? &*bg : nullptr, fg ? &*fg : nullptr, rp::kEmblemSize, layers)) {
            std::vector<uint8_t> rgba = rp::draw_emblem(layers, dyes, flips);
            raw = std::make_shared<const std::vector<uint8_t>>(rgba);
            if (solid) rp::solid_emblem(rgba);
            if (under == EmblemUnder::White) rp::lay_on(rgba, {255, 255, 255});
            if (under == EmblemUnder::Black) rp::lay_on(rgba, {0, 0, 0});
            if (under == EmblemUnder::Grey) rp::lay_on(rgba, {128, 128, 128});
            made = pixels(std::move(rgba), layers.size);
        }
        return [this, made = std::move(made), raw = std::move(raw), gen, ask] {
            drawn_ = ask;
            if (gen != generation_) return;
            picture_ = made;
            raw_ = raw;
            dress_model();
            if (!picture_.valid()) status_ = "This emblem's pictures could not be read.";
            emit(Picture | Status);
        };
    });
}

void EmblemTool::change_to(const rp::Emblem& now) {
    if (now == emblem_ || !ready()) return;
    const bool dyed = now.colors != emblem_.colors;
    emblem_ = now;
    status_.clear();
    emit(State | Status | (dyed ? unsigned{Dyes} : 0u));
    draw();
    if (dyed) draw_tiles();
}

void EmblemTool::remember() {
    if (before_.size() >= 100) before_.erase(before_.begin());
    before_.push_back(emblem_);
}

void EmblemTool::pick(bool foreground, uint32_t id) {
    if (!find(foreground, id) && (foreground || id != kNone)) return;
    rp::Emblem e = emblem_;
    (foreground ? e.foreground : e.background) = id;
    change_to(e);
}

void EmblemTool::start_with(const rp::Emblem& e) {
    if (!ready()) {
        first_ = e;
    } else if (e.any() && e != emblem_) {
        remember();
        change_to(e);
    }
}

void EmblemTool::flip(rp::EmblemFlip which) {
    rp::Emblem e = emblem_;
    e.flips = static_cast<uint8_t>(e.flips ^ which);
    change_to(e);
}

std::vector<uint32_t> EmblemTool::random_dyes() const {
    if (!game_dyes_.empty()) return game_dyes_;
    std::vector<uint32_t> ids;
    for (const DyeCell& d : all_dyes_) ids.push_back(d.id);
    return ids;
}

void EmblemTool::random() {
    if (!ready()) return;
    remember();
    change_to(random_emblem(lists_, random_dyes(), dice_));
}

void EmblemTool::back() {
    if (before_.empty()) return;
    const rp::Emblem e = before_.back();
    before_.pop_back();
    change_to(e);
    emit(State);   // the same emblem, one step fewer
}

// ---- colors ----------------------------------------------------------------------------------

EmblemTool::DyeCell EmblemTool::color(int channel) const {
    if (channel < 0 || channel > 2) return {};
    const uint32_t id = emblem_.colors[static_cast<size_t>(channel)];
    for (const DyeCell& d : all_dyes_)
        if (d.id == id) return d;
    return {id, 0x801A1A, id ? "Dye " + std::to_string(id) : std::string()};
}

void EmblemTool::set_channel(int channel) {
    if (channel < 0 || channel > 2 || channel == channel_) return;
    channel_ = channel;
    emit(Dyes);
}

void EmblemTool::filter_dyes() {
    const std::string want = lower(dye_search_);
    shown_dyes_.clear();
    const auto add = [&](const DyeCell& d) {
        if (want.empty() || lower(d.name).find(want) != std::string::npos) shown_dyes_.push_back(d);
    };
    if (every_dye_) {
        for (const DyeCell& d : all_dyes_) add(d);
        return;
    }
    for (const uint32_t id : game_dyes_)   // in the game's order
        for (const DyeCell& d : all_dyes_)
            if (d.id == id) add(d);
}

int EmblemTool::dye_current() const {
    const uint32_t id = emblem_.colors[static_cast<size_t>(channel_)];
    for (size_t i = 0; i < shown_dyes_.size(); ++i)
        if (shown_dyes_[i].id == id) return static_cast<int>(i);
    return -1;
}

void EmblemTool::pick_dye(int cell) {
    if (cell < 0 || static_cast<size_t>(cell) >= shown_dyes_.size()) return;
    rp::Emblem e = emblem_;
    e.colors[static_cast<size_t>(channel_)] = shown_dyes_[static_cast<size_t>(cell)].id;
    change_to(e);
}

void EmblemTool::set_dye_search(const std::string& text) {
    if (text == dye_search_) return;
    dye_search_ = text;
    filter_dyes();
    emit(Dyes);
}

void EmblemTool::set_every_dye(bool on) {
    if (on == every_dye_ || (!on && game_dyes_.empty())) return;
    every_dye_ = on;
    filter_dyes();
    emit(Dyes);
}

// ---- the picture -----------------------------------------------------------------------------

void EmblemTool::set_solid(bool on) {
    if (on == solid_) return;
    solid_ = on;
    emit(State);
    draw();
}

void EmblemTool::set_under(EmblemUnder under) {
    if (under == under_) return;
    under_ = under;
    emit(State);
    draw();
}

void EmblemTool::save() {
    if (!picture_.valid()) return;
    const ImagePixels made = picture_;
    const std::wstring name = L"guild-emblem-" + std::to_wstring(emblem_.background) + L"-" + std::to_wstring(emblem_.foreground) + L".png";
    const std::optional<std::wstring> path = ask(top_, name);
    if (!path) return;
    const std::vector<uint8_t> png = castlemist::exportgltf::encode_png_bytes(made.width, made.height, 4, made.rgba->data());
    std::ofstream f(std::filesystem::path(*path), std::ios::binary);
    f.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    f.close();
    const std::string file = wide_to_utf8(std::filesystem::path(*path).filename().wstring());
    say(!png.empty() && f ? "Saved " + file + "." : "Not saved: " + file + " cannot be written there.");
}

bool EmblemTool::copy() {
    if (!picture_.valid()) return false;
    bool done = false;
    if (OpenClipboard(top_)) {
        EmptyClipboard();
        // Programs that know the PNG format keep the clear parts.
        const std::vector<uint8_t>& rgba = *picture_.rgba;
        done = put(RegisterClipboardFormatW(L"PNG"), castlemist::exportgltf::encode_png_bytes(picture_.width, picture_.height, 4, rgba.data()));
        done = put(CF_DIBV5, dib_v5(rgba, picture_.width, picture_.height)) || done;
        CloseClipboard();
    }
    say(done ? "Copied. Paste it in another program." : "The picture could not be copied.");
    return done;
}

// ---- on a model ------------------------------------------------------------------------------

void EmblemTool::show_on(int which) {
    if (which == on_ || which < 0 || static_cast<size_t>(which) > std::size(rp::kEmblemModels) || !ready()) return;
    on_ = which;
    model_.reset();
    dressed_ = false;
    if (surface_) surface_->set_model(nullptr);
    if (!which) {
        status_.clear();
        return emit(State | Status);
    }
    if (!surface_ && top_ && (surface_ = ModelSurface::create(top_))) surface_->set_grid(false);
    status_ = surface_ || !top_ ? "Reading the model..." : "There is no 3D view: this needs Direct3D 11.";
    emit(State | Status);
    worker_->post(kModelJob, host_.dat_path(), [this, which, file = rp::kEmblemModels[which - 1].file, gen = generation_](Gw2Dat* d) -> ToolWorker::Done {
        ModelLoadOptions opts{true, true};
        opts.clothMeshes = true;   // a cape is nothing but cloth
        std::shared_ptr<ModelPreview> model = d ? load_model_by_fileid(*d, file, opts) : nullptr;
        return [this, which, model, gen] {
            if (gen != generation_ || which != on_) return;
            model_ = model;
            status_ = model ? "" : "This model could not be read.";
            dress_model();
            emit(State | Status);
        };
    });
}

void EmblemTool::dress_model() {
    if (!surface_ || !model_ || !raw_) return;
    rp::put_emblem_on(*model_, *raw_);
    if (dressed_) return surface_->refresh_materials();
    surface_->set_model(model_);
    surface_->set_mode(ModelSurface::Mode::Shader);   // only the game's own shaders draw the emblem
    dressed_ = true;
}

// ---- a guild ---------------------------------------------------------------------------------

void EmblemTool::look_up(const std::string& typed) {
    if (looking_ || !ready()) return;
    const size_t first = typed.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return say("Type a guild name first.");
    looking_ = true;
    status_ = "Asking the game's website...";
    emit(State | Status);
    worker_->run([this, name = typed.substr(first, typed.find_last_not_of(" \t\r\n") - first + 1), make = host_.http]() -> ToolWorker::Done {
        auto answer = std::make_shared<GuildAnswer>();
        try {
            const std::unique_ptr<ch::HttpClient> http = make();
            *answer = ask_guild(*http, name);
        } catch (const std::exception&) {
            *answer = {std::nullopt, "The game's website cannot answer now. Try again later."};
        }
        return [this, answer] {
            looking_ = false;
            if (answer->emblem && ready()) {
                remember();
                change_to(*answer->emblem);
                status_ = "This is the guild's emblem. Back brings yours back.";
            } else {
                status_ = answer->problem;
            }
            emit(State | Status);
        };
    });
}

} // namespace castlemist::ui::shell
