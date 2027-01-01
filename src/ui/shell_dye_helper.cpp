/// @file
/// @brief The dye helper's controller (castlemist/ui/shell_dye_helper.h).

#include "castlemist/ui/shell_dye_helper.h"

#include "detail/tool_worker.h"

#include "castlemist/format/sdk_image.h"
#include "castlemist/render/character_rig.h"

#include <algorithm>
#include <cctype>

namespace castlemist::ui::shell {

namespace ce = castlemist::ui::char_editor;

namespace {

constexpr int kShown = 900;                 // a picture's longer side, in memory
constexpr size_t kMainColours = 5;

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

DyePicture read_dye_picture(const std::vector<uint8_t>& file) {
    DyePicture out;
    try {
        std::optional<img::Image> im = file.empty() ? std::nullopt : img::decode(file.data(), file.size(), 16384);
        if (!im || !im->width || !im->height) {
            out.error = "Castlemist cannot read this picture.";
            return out;
        }
        std::vector<uint8_t>& px = im->rgba;
        bool seen = false;
        for (size_t i = 3; i < px.size() && !seen; i += 4) seen = px[i] != 0;
        if (!seen)   // a pasted bitmap often has an alpha channel nobody filled in
            for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
        const int w = static_cast<int>(im->width), h = static_cast<int>(im->height), side = std::max(w, h);
        out.w = side <= kShown ? w : std::max(1, w * kShown / side);
        out.h = side <= kShown ? h : std::max(1, h * kShown / side);
        out.rgba.resize(static_cast<size_t>(out.w) * static_cast<size_t>(out.h) * 4);
        const auto from = [](int i, int n, int all) { return static_cast<int>(static_cast<int64_t>(i) * all / n); };
        for (int y = 0; y < out.h; ++y)
            for (int x = 0; x < out.w; ++x) {   // the mean of the pixels that fall on it
                const int x0 = from(x, out.w, w), x1 = std::max(x0 + 1, from(x + 1, out.w, w));
                const int y0 = from(y, out.h, h), y1 = std::max(y0 + 1, from(y + 1, out.h, h));
                uint64_t sum[3] = {}, alpha = 0;
                for (int sy = y0; sy < y1; ++sy)
                    for (int sx = x0; sx < x1; ++sx) {
                        const uint8_t* p = &px[(static_cast<size_t>(sy) * static_cast<size_t>(w) + static_cast<size_t>(sx)) * 4];
                        for (int c = 0; c < 3; ++c) sum[c] += static_cast<uint64_t>(p[c]) * p[3];
                        alpha += p[3];
                    }
                uint8_t* to = &out.rgba[(static_cast<size_t>(y) * static_cast<size_t>(out.w) + static_cast<size_t>(x)) * 4];
                for (int c = 0; c < 3; ++c) to[c] = alpha ? static_cast<uint8_t>((sum[c] + alpha / 2) / alpha) : uint8_t{0};
                to[3] = static_cast<uint8_t>(alpha / static_cast<uint64_t>((x1 - x0) * (y1 - y0)));
            }
        out.main = colour::main_colours(out.rgba.data(), out.w, out.h, kMainColours);
    } catch (const std::exception&) {
        out = {};
        out.error = "There is not enough memory for this picture.";
    }
    return out;
}

std::optional<colour::Rgb8> screen_colour(POINT at) {
    const HDC screen = GetDC(nullptr);
    if (!screen) return std::nullopt;
    const COLORREF c = GetPixel(screen, at.x, at.y);
    ReleaseDC(nullptr, screen);
    if (c == CLR_INVALID) return std::nullopt;
    return colour::Rgb8{GetRValue(c), GetGValue(c), GetBValue(c)};
}

DyeHelper::DyeHelper(DyeHost host) : host_(std::move(host)), worker_(std::make_unique<ToolWorker>()) {}
DyeHelper::~DyeHelper() = default;

void DyeHelper::changed() {
    if (on_change) on_change();
}

// ---- what is worn ------------------------------------------------------------------------

const ce::DyeThing* DyeHelper::thing() const {
    return row_ > 0 && static_cast<size_t>(row_) <= things_.size() ? &things_[static_cast<size_t>(row_ - 1)] : nullptr;
}

ce::MaterialShare DyeHelper::share(int channel) const {
    if (material_ < 0) return ce::materials_of(things_, channel);
    ce::MaterialShare one{};
    one[static_cast<size_t>(material_)] = 1;
    return one;
}
std::array<ce::MaterialShare, 4> DyeHelper::shares() const { return {share(0), share(1), share(2), share(3)}; }

colour::Rgb8 DyeHelper::swatch(uint32_t dye, int channel) const {
    const ce::DyeColour* d = ce::find_dye(book_, dye);
    return d ? d->rgb[static_cast<size_t>(ce::main_material(ce::materials_of(things_, channel)))] : colour::Rgb8{};
}

void DyeHelper::stale(const std::string& error) {
    stale_ = true;
    if (error.empty()) return;
    status_ = "Not changed: " + error + ".";
    changed();
}

// The rows, from the character. The box selected stays when it is still there.
void DyeHelper::refresh() {
    stale_ = false;
    if (book_.empty())
        if (const cmap::Palette* p = host_.palette()) book_ = ce::dye_book(*p);
    const std::optional<ce::Slot> was = thing() ? std::optional(thing()->slot) : std::nullopt;
    const auto slots = [&] {
        std::vector<ce::Slot> out;
        for (const ce::DyeThing& t : things_) out.push_back(t.slot);
        return out;
    };
    const std::vector<ce::Slot> before = slots();
    things_ = host_.things();
    if (slots() != before) status_.clear();   // dressed in something else: the last word is not of this
    rows_.clear();
    int row = 0;
    if (!things_.empty()) {
        Row all{"All pieces", {}};
        for (size_t c = 0; c < 4; ++c) {
            if (std::none_of(things_.begin(), things_.end(), [&](const ce::DyeThing& t) { return t.offered[c]; })) continue;
            Box& b = all.boxes[c];
            const ce::DyeColour* d = ce::find_dye(book_, set_[c]);
            b.kind = d ? Box::Kind::Dye : Box::Kind::Own;
            if (d) b.name = d->name, b.rgb = swatch(d->id, static_cast<int>(c));
        }
        rows_.push_back(std::move(all));
    }
    for (const ce::DyeThing& t : things_) {
        Row r{castlemist::render::character::slot_label(t.slot), {}};
        for (int c = 0; c < 4; ++c) {
            Box& b = r.boxes[static_cast<size_t>(c)];
            if (c == 0 && t.skin_channel) b.kind = Box::Kind::Skin;
            if (!t.offered[static_cast<size_t>(c)]) continue;
            b.kind = Box::Kind::Dye;
            const auto* now = t.now(c);
            if (!now) continue;
            const auto* own = t.own(c);
            b.rgb = now->rgb;
            b.name = now->color_name;
            b.material = now->material;
            b.own = own && own->color_id == now->color_id;
        }
        rows_.push_back(std::move(r));
        if (was == t.slot) row = static_cast<int>(rows_.size()) - 1;
    }
    settle(row, channel_);
}

// Selects the box, or the first of its row that takes a dye.
void DyeHelper::settle(int row, int channel) {
    row_ = rows_.empty() ? 0 : std::clamp(row, 0, static_cast<int>(rows_.size()) - 1);
    channel_ = std::clamp(channel, 0, 3);
    if (!rows_.empty()) {
        const auto& boxes = rows_[static_cast<size_t>(row_)].boxes;
        const auto takes = [](const Box& b) { return b.kind == Box::Kind::Own || b.kind == Box::Kind::Dye; };
        if (!takes(boxes[static_cast<size_t>(channel_)]))
            if (const auto it = std::find_if(boxes.begin(), boxes.end(), takes); it != boxes.end()) channel_ = static_cast<int>(it - boxes.begin());
    }
    list();
}

void DyeHelper::select(int row, int channel) {
    settle(row, channel);
    changed();
}

std::string DyeHelper::target_text() const {
    if (rows_.empty()) return {};
    const Row& r = rows_[static_cast<size_t>(row_)];
    const Box& b = r.boxes[static_cast<size_t>(channel_)];
    if (b.kind == Box::Kind::None || b.kind == Box::Kind::Skin) return r.name + ": nothing to dye";
    std::string out = r.name + ", channel " + std::to_string(channel_ + 1);
    if (!b.material.empty()) out += " (" + b.material + ")";
    return out + ": " + (b.kind == Box::Kind::Own ? "each piece's own color" : b.name + (b.own ? ", its own color" : ""));
}

// ---- the list ----------------------------------------------------------------------------

void DyeHelper::list() {
    found_.clear();
    ce::MaterialShare by = share(channel_);
    uint32_t worn = set_[static_cast<size_t>(channel_)];
    if (const ce::DyeThing* t = thing()) {
        if (material_ < 0) by = ce::materials_of({*t}, channel_);
        const auto* now = t->now(channel_);
        worn = now ? now->color_id : 0;
    }
    const auto main = static_cast<size_t>(ce::main_material(by));
    std::vector<std::string> words;
    for (size_t i = 0; i < words_.size();) {
        const size_t end = std::min(words_.find(' ', i), words_.size());
        if (end > i) words.push_back(words_.substr(i, end - i));
        i = end + 1;
    }
    const auto add = [&](const ce::DyeColour& d, const char* how_near) {
        const std::string name = lower(d.name);
        if (std::any_of(words.begin(), words.end(), [&](const std::string& w) { return name.find(w) == std::string::npos; })) return;
        found_.push_back({d.id, d.name, how_near, d.rgb[main], {d.rgb[0], d.rgb[1], d.rgb[2]}, d.id == worn});
    };
    if (want_)
        for (const ce::DyeMatch& m : ce::nearest_dyes(book_, *want_, by)) add(book_[m.at], ce::closeness(m.apart));
    else
        for (const ce::DyeColour& d : book_) add(d, "");
}

void DyeHelper::search(const std::string& words) {
    words_ = lower(words);
    list();
    changed();
}

void DyeHelper::set_material(int material) {
    material_ = std::clamp(material, -1, 2);
    if (start_) ready_ = ce::sets_from(book_, start_, shares());
    list();
    changed();
}

// ---- putting on --------------------------------------------------------------------------

// One change at a time: one asked for while another is on its way waits, and is worked out from what is worn then.
void DyeHelper::put(std::function<ce::Editor::Picks()> picks, const std::string& said) {
    waiting_.push_back([this, picks = std::move(picks), said] {
        const ce::Editor::Picks p = picks();
        if (p.slot_dyes.empty() && p.outfit_dyes.empty()) return;
        status_ = said;
        stale_ = true;
        host_.put(p);
    });
    poll();
}

void DyeHelper::poll() {
    if (host_.busy()) return;
    if (stale_) {
        refresh();
        changed();
    }
    if (waiting_.empty()) return;
    const std::function<void()> next = std::move(waiting_.front());
    waiting_.pop_front();
    next();
    changed();
}

void DyeHelper::put_on() {
    const bool own = set_ == ce::DyeSet{};
    put([this, set = set_] {
        const cmap::Palette* p = host_.palette();
        return p ? ce::set_picks(*p, things_, set) : ce::Editor::Picks{};
    }, own ? "Every piece has its own colors." : "The set is on.");
}

void DyeHelper::clear_set() {
    set_ = {};
    status_ = "The set is empty. Put on gives each piece its own colors.";
    refresh();
    changed();
}

void DyeHelper::pick(uint32_t dye) {
    const ce::DyeColour* d = ce::find_dye(book_, dye);
    if (dye && !d) return;
    if (d) {
        start_ = dye;
        ready_ = ce::sets_from(book_, start_, shares());
    }
    if (rows_.empty()) {
        status_ = "Build a character first.";
        return changed();
    }
    if (row_ == 0) {
        set_[static_cast<size_t>(channel_)] = dye;
        status_ = "Press Put on to see the set.";
        refresh();
        return changed();
    }
    const ce::Slot slot = things_[static_cast<size_t>(row_ - 1)].slot;
    put([this, slot, c = channel_, dye] {
        const cmap::Palette* p = host_.palette();
        const auto t = std::find_if(things_.begin(), things_.end(), [&](const ce::DyeThing& x) { return x.slot == slot; });
        return p && t != things_.end() ? ce::channel_picks(*p, *t, c, dye) : ce::Editor::Picks{};
    }, rows_[static_cast<size_t>(row_)].name + ": " + (d ? d->name : "its own color") + ".");
}

void DyeHelper::own_colour() { pick(0); }

void DyeHelper::undo() {
    waiting_.push_back([this] {
        if (!host_.can_undo()) return;
        status_ = "Undone.";
        stale_ = true;
        host_.undo();
    });
    poll();
}
void DyeHelper::redo() {
    waiting_.push_back([this] {
        if (!host_.can_redo()) return;
        status_ = "Redone.";
        stale_ = true;
        host_.redo();
    });
    poll();
}
bool DyeHelper::can_undo() const { return host_.can_undo(); }

// ---- the colour looked for ---------------------------------------------------------------

void DyeHelper::want(colour::Rgb8 rgb) {
    want_ = rgb;
    status_.clear();
    list();
    changed();
}

bool DyeHelper::want_text(const std::string& hex) {
    const std::optional<colour::Rgb8> c = colour::parse_hex(hex);
    if (c) {
        want(*c);
        return true;
    }
    status_ = "Type a color like #A0522D.";
    changed();
    return false;
}

void DyeHelper::want_none() {
    want_.reset();
    list();
    changed();
}

// ---- a picture ---------------------------------------------------------------------------

void DyeHelper::read(std::function<std::vector<uint8_t>()> bytes) {
    const unsigned mine = ++reading_id_;
    reading_ = true;
    status_ = "Reading the picture...";
    changed();
    worker_->run([this, mine, bytes = std::move(bytes)]() -> ToolWorker::Done {
        auto got = std::make_shared<DyePicture>(read_dye_picture(bytes()));
        return [this, mine, got] {
            if (mine != reading_id_) return;   // another was opened since, or it was closed
            reading_ = false;
            status_ = got->error.empty() ? "Click in the picture to pick a color." : got->error;
            if (got->error.empty()) {
                picture_ = std::move(*got);
                ++picture_version_;
            }
            changed();
        };
    });
}

void DyeHelper::open_picture(const std::wstring& path) {
    read([path] { return picture_file_bytes(path); });
}

void DyeHelper::paste_picture(HWND owner) {
    std::vector<uint8_t> bytes = clipboard_picture(owner);
    if (bytes.empty()) {
        status_ = "There is no picture to paste. Copy one first.";
        return changed();
    }
    read([bytes = std::move(bytes)] { return bytes; });
}

void DyeHelper::close_picture() {
    ++reading_id_;
    reading_ = false;
    picture_ = {};
    ++picture_version_;
    status_.clear();
    changed();
}

void DyeHelper::want_in_picture(float x, float y) {
    if (picture_.w <= 0 || picture_.h <= 0) return;
    const int px = std::clamp(static_cast<int>(x * static_cast<float>(picture_.w)), 0, picture_.w - 1);
    const int py = std::clamp(static_cast<int>(y * static_cast<float>(picture_.h)), 0, picture_.h - 1);
    const uint8_t* p = &picture_.rgba[(static_cast<size_t>(py) * static_cast<size_t>(picture_.w) + static_cast<size_t>(px)) * 4];
    if (p[3] >= 8) want({p[0], p[1], p[2]});   // else nothing is there
}

void DyeHelper::want_main(int i) {
    if (i >= 0 && static_cast<size_t>(i) < picture_.main.size()) want(picture_.main[static_cast<size_t>(i)].rgb);
}

void DyeHelper::set_from_picture() {
    if (picture_.main.empty() || rows_.empty()) return;
    std::vector<colour::Rgb8> colours;
    for (const colour::MainColour& m : picture_.main) colours.push_back(m.rgb);
    set_ = ce::set_of(book_, colours, shares());
    row_ = 0;
    status_ = "Press Put on to see the set.";
    refresh();
    changed();
}

// ---- sets that go together ---------------------------------------------------------------

std::string DyeHelper::ready_from() const {
    const ce::DyeColour* d = ce::find_dye(book_, start_);
    return d ? d->name : std::string();
}

void DyeHelper::use_ready(int i) {
    if (i < 0 || static_cast<size_t>(i) >= ready_.size() || rows_.empty()) return;
    set_ = ready_[static_cast<size_t>(i)].dyes;
    row_ = 0;
    status_ = "Press Put on to see the set.";
    refresh();
    changed();
}

} // namespace castlemist::ui::shell
