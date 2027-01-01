/// @file
/// @brief Dyes on the whole character (ui/char_dyes.h) and the dye helper (ui/shell_dye_helper.h), without an archive:
///        which channel takes which dye, own colours, the skin's channel, the nearest dyes, sets, one step back.

#include "test_framework.h"

#include "castlemist/format/content_map.h"
#include "castlemist/ripper/armor_preview.h"
#include "castlemist/ui/char_dyes.h"
#include "castlemist/ui/shell_dye_helper.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <set>

using namespace castlemist::ui::char_editor;
using castlemist::character::ManifestDye;
using castlemist::composite::CompositeFileData;
namespace cmap = castlemist::cmap;
namespace colour = castlemist::colour;
namespace sh = castlemist::ui::shell;

namespace {

// Dye Remover and five more, each with another shift for cloth, leather and metal. None has fur's.
cmap::Palette palette() {
    cmap::Palette p;
    p.base = {128, 26, 26};
    for (uint32_t id = 1; id <= 6; ++id) {
        cmap::PaletteColor c;
        c.id = id;
        for (int m = 0; m < 3; ++m) {
            cmap::ColorShift s;
            s.hue = static_cast<float>(id * 50);
            s.saturation = 1;
            s.lightness = 1 + 0.2f * static_cast<float>(m);
            s.contrast = 1;
            c.materials.push_back(s);
        }
        p.colors.push_back(c);
    }
    return p;
}

CompositeFileData piece(std::array<uint32_t, 4> masks, uint32_t materials = 0, uint8_t flags = 0) {
    CompositeFileData fd;
    fd.mask_dye = masks;
    fd.dye_flags = materials;
    fd.flags = flags;
    return fd;
}

DyeThing worn(Slot slot, const CompositeFileData& fd, std::array<uint32_t, 4> own) {
    const cmap::Palette p = palette();
    DyeThing t;
    t.slot = slot;
    DyePart part;
    part.slot = slot;
    part.piece = fd;
    part.own = own_dyes(p, fd, own);
    part.now = part.own;
    t.parts.push_back(part);
    settle(t);
    return t;
}

// "2:cloth 4:metal": the dyes by channel, a hyphen for none.
std::string text(const std::vector<ManifestDye>& dyes) {
    std::string out;
    for (int c = 0; c < 4; ++c) {
        const auto it = std::find_if(dyes.begin(), dyes.end(), [&](const ManifestDye& d) { return d.slot == c; });
        out += (c ? " " : "") + (it == dyes.end() ? std::string("-") : std::to_string(it->color_id) + ":" + it->material);
    }
    return out;
}

} // namespace

CM_TEST(char_dyes, a_channel_has_a_dye_when_it_has_a_mask) {
    const CompositeFileData gap = piece({10, 0, 12, 0}), bark = piece({10, 11, 0, 0}, 0, kChannel1IsSkin), other = piece({10, 0, 0, 0}, 0, 0x5);
    CHECK(offers_dye(gap, 0) && !offers_dye(gap, 1) && offers_dye(gap, 2) && !offers_dye(gap, 3));
    CHECK(!offers_dye(bark, 0) && offers_dye(bark, 1));   // channel 1 has the skin's colour
    CHECK(offers_dye(other, 0));                          // other flags do not matter
    CHECK(!offers_dye(gap, -1) && !offers_dye(gap, 4));
    const DyeThing t = worn(Slot::Chest, bark, {});
    CHECK(t.skin_channel && !t.offered[0] && t.offered[1] && !t.offered[2]);
    CHECK(!worn(Slot::Chest, gap, {}).skin_channel);
}

CM_TEST(char_dyes, a_set_goes_on_every_piece_by_channel) {
    const cmap::Palette p = palette();
    const uint32_t mixed = 1u << 0 | 2u << 2 | 0u << 4 | 3u << 6;   // leather, metal, cloth, fur
    const std::vector<DyeThing> all = {
        worn(Slot::Head, piece({1, 1, 1, 1}, mixed), {6, 6, 6, 6}),
        worn(Slot::Chest, piece({1, 0, 1, 0}), {5, 0, 0, 0}),                    // a gap
        worn(Slot::Legs, piece({1, 1, 0, 0}, 0, kChannel1IsSkin), {6, 5, 0, 0}),  // bark
        worn(Slot::Boots, piece({0, 0, 0, 0}), {}),                               // nothing to dye
    };
    const Editor::Picks picks = set_picks(p, all, {2, 3, 4, 5});
    CHECK_EQ(picks.slot_dyes.size(), size_t{3});
    CHECK(picks.outfit_dyes.empty() && picks.skins.empty());
    CHECK_EQ(text(picks.slot_dyes.at(Slot::Head)), std::string("2:leather 3:metal 4:cloth 5:fur"));
    CHECK_EQ(text(picks.slot_dyes.at(Slot::Chest)), std::string("2:cloth - 4:cloth -"));   // by channel, not by place
    CHECK_EQ(text(picks.slot_dyes.at(Slot::Legs)), std::string("6:cloth 3:cloth - -"));     // the skin's channel stays
}

CM_TEST(char_dyes, an_empty_channel_gives_each_piece_its_own_colour) {
    const cmap::Palette p = palette();
    std::vector<DyeThing> all = {worn(Slot::Head, piece({1, 1, 0, 0}), {6, 0, 0, 0}), worn(Slot::Chest, piece({1, 1, 0, 0}), {5, 4, 0, 0})};
    for (DyeThing& t : all) t.parts[0].now = in_set(p, t, t.parts[0], {2, 2, 2, 2});
    const Editor::Picks picks = set_picks(p, all, {0, 3, 0, 0});
    CHECK_EQ(text(picks.slot_dyes.at(Slot::Head)), std::string("6:cloth 3:cloth - -"));
    CHECK_EQ(text(picks.slot_dyes.at(Slot::Chest)), std::string("5:cloth 3:cloth - -"));
    // A piece that names none has Dye Remover's; picking Dye Remover is the same as none.
    const Editor::Picks none = set_picks(p, all, {1, 0, 0, 0});
    CHECK_EQ(text(none.slot_dyes.at(Slot::Head)), std::string("6:cloth 1:cloth - -"));
    CHECK_EQ(text(none.slot_dyes.at(Slot::Chest)), std::string("5:cloth 4:cloth - -"));
    // A dye the archive does not have: its own.
    CHECK_EQ(text(set_picks(p, all, {99, 0, 0, 0}).slot_dyes.at(Slot::Head)), std::string("6:cloth 1:cloth - -"));
}

CM_TEST(char_dyes, a_material_without_a_shift_takes_cloths) {
    const cmap::Palette p = palette();
    const auto cloth = dye_on(p, 3, 0, 0), metal = dye_on(p, 3, 0, 2), fur = dye_on(p, 3, 0, 3);
    CHECK(cloth && metal && fur);
    if (!cloth || !metal || !fur) return;
    CHECK(cloth->rgb != metal->rgb);
    CHECK(cloth->rgb == fur->rgb);
    CHECK_EQ(fur->material, std::string("fur"));
    CHECK_FALSE(dye_on(p, 99, 0, 0).has_value());
}

CM_TEST(char_dyes, an_outfit_takes_one_set_for_all_its_pieces) {
    const cmap::Palette p = palette();
    DyeThing outfit;
    outfit.slot = Slot::Outfit;
    for (const auto& [slot, fd] : std::map<Slot, CompositeFileData>{{Slot::Chest, piece({1, 1, 0, 0})}, {Slot::Legs, piece({1, 0, 1, 0}, 2)}, {Slot::Boots, piece({1, 0, 0, 0}, 0, kChannel1IsSkin)}}) {
        DyePart part;
        part.slot = slot;
        part.piece = fd;
        part.own = part.now = own_dyes(p, fd, {6, 5, 4, 0});
        outfit.parts.push_back(part);
    }
    settle(outfit);
    CHECK(outfit.offered[0] && outfit.offered[1] && outfit.offered[2] && !outfit.offered[3] && !outfit.skin_channel);
    const Editor::Picks picks = set_picks(p, {outfit}, {2, 0, 3, 3});
    CHECK(picks.slot_dyes.empty());   // the armor under it stays as it is
    CHECK_EQ(text(picks.outfit_dyes.at(Slot::Chest)), std::string("2:cloth 5:cloth - -"));
    CHECK_EQ(text(picks.outfit_dyes.at(Slot::Legs)), std::string("2:metal - 3:cloth -"));
    CHECK_EQ(text(picks.outfit_dyes.at(Slot::Boots)), std::string("6:cloth - - -"));
    // An outfit with three channels, and a piece that has a mask for a fourth: that one keeps its own colour.
    CHECK(outfit_channels(89) == 3 && outfit_channels(9) == 4);
    DyeThing three = worn(Slot::Outfit, piece({1, 1, 1, 1}), {6, 5, 4, 3});
    three.channels = 3;
    settle(three);
    CHECK(three.offered[2] && !three.offered[3]);
    CHECK_EQ(text(set_picks(p, {three}, {2, 2, 2, 2}).outfit_dyes.at(Slot::Outfit)), std::string("2:cloth 2:cloth 2:cloth 3:cloth"));
}

CM_TEST(char_dyes, a_back_item_takes_dyes_up_to_its_first_gap) {
    const cmap::Palette p = palette();
    DyeThing back;
    back.slot = Slot::Back;
    DyePart part;
    part.slot = Slot::Back;
    part.own = {*dye_on(p, 6, 0, 1), *dye_on(p, 5, 1, 0), *dye_on(p, 4, 3, 0)};   // none on channel 3
    part.now = part.own;
    back.parts.push_back(part);
    settle(back);
    CHECK(back.offered[0] && back.offered[1] && !back.offered[2] && !back.offered[3]);
    CHECK_EQ(text(set_picks(p, {back}, {2, 0, 3, 3}).slot_dyes.at(Slot::Back)), std::string("2:leather 5:cloth - 4:cloth"));
    back.parts[0].own.clear();
    back.parts[0].now.clear();
    settle(back);
    CHECK(set_picks(p, {back}, {2, 2, 2, 2}).slot_dyes.empty());   // takes no dye
}

CM_TEST(char_dyes, one_channel_leaves_the_others) {
    const cmap::Palette p = palette();
    DyeThing t = worn(Slot::Chest, piece({1, 1, 1, 0}), {6, 5, 4, 0});
    t.parts[0].now = in_set(p, t, t.parts[0], {2, 2, 2, 0});
    CHECK_EQ(text(channel_picks(p, t, 1, 3).slot_dyes.at(Slot::Chest)), std::string("2:cloth 3:cloth 2:cloth -"));
    CHECK_EQ(text(channel_picks(p, t, 1, 0).slot_dyes.at(Slot::Chest)), std::string("2:cloth 5:cloth 2:cloth -"));
    CHECK(channel_picks(p, t, 3, 3).slot_dyes.empty());   // no such channel
}

CM_TEST(char_dyes, the_nearest_dye_depends_on_the_material) {
    const cmap::Palette p = palette();
    const std::vector<DyeColour> book = dye_book(p);
    CHECK_EQ(book.size(), size_t{5});   // without Dye Remover
    for (const DyeColour& d : book)
        for (size_t m = 0; m < 3; ++m) {
            MaterialShare one{};
            one[m] = 1;
            const std::vector<DyeMatch> found = nearest_dyes(book, d.rgb[m], one);
            CHECK_EQ(found.size(), book.size());
            CHECK_EQ(book[found[0].at].id, d.id);
            CHECK(found[0].apart < 0.001);
            for (size_t i = 1; i < found.size(); ++i) CHECK(found[i - 1].apart <= found[i].apart);
        }
    CHECK_EQ(std::string(closeness(0.5)), std::string("Almost the same"));
    CHECK_EQ(std::string(closeness(60)), std::string("Far off"));
    // A piece of each kind: what counts is how many parts have the material.
    const std::vector<DyeThing> all = {worn(Slot::Head, piece({1, 0, 0, 0}, 2), {}), worn(Slot::Chest, piece({1, 0, 0, 0}, 2), {}), worn(Slot::Legs, piece({1, 1, 0, 0}), {})};
    CHECK(materials_of(all, 0) == (MaterialShare{1, 0, 2, 0}));
    CHECK_EQ(main_material(materials_of(all, 0)), 2);
    CHECK(materials_of(all, 3) == (MaterialShare{1, 0, 0, 0}));   // no piece has it: cloth
}

CM_TEST(char_dyes, sets_from_one_dye) {
    // A book with every colour: a wheel at five lightnesses, and greys.
    std::vector<DyeColour> book;
    const auto add = [&](colour::Lab lab) {
        DyeColour d;
        d.id = 100 + static_cast<uint32_t>(book.size());
        d.rgb.fill(colour::to_rgb(lab));
        d.lab.fill(colour::to_lab(d.rgb[0]));
        book.push_back(d);
        return d.id;
    };
    uint32_t blue = 0;
    for (int l = 10; l <= 90; l += 20)
        for (int a = 0; a < 360; a += 15) {
            const uint32_t id = add({static_cast<double>(l), 30 * std::cos(a * 3.14159265 / 180), 30 * std::sin(a * 3.14159265 / 180)});
            if (l == 50 && a == 270) blue = id;
        }
    const uint32_t grey = add({50, 0, 0});
    for (int l = 5; l <= 95; l += 10) add({static_cast<double>(l), 0, 0});
    const std::array<MaterialShare, 4> cloth{{{1, 0, 0, 0}, {1, 0, 0, 0}, {1, 0, 0, 0}, {1, 0, 0, 0}}};
    const std::vector<ReadySet> sets = sets_from(book, blue, cloth);
    CHECK_EQ(sets.size(), size_t{3});
    for (const ReadySet& s : sets) {
        CHECK_EQ(s.dyes[0], blue);
        CHECK_EQ(std::set<uint32_t>(s.dyes.begin(), s.dyes.end()).size(), size_t{4});   // no dye twice
    }
    if (sets.size() == 3) {
        const auto lab = [&](uint32_t id) { return find_dye(book, id)->lab[0]; };
        const double l = lab(blue).l;
        CHECK(lab(sets[0].dyes[1]).l < l - 10 && lab(sets[0].dyes[2]).l > l + 10);   // darker, lighter
        CHECK(lab(sets[1].dyes[1]).b > 15);                                          // across from blue: yellow
    }
    CHECK_EQ(sets_from(book, grey, cloth).size(), size_t{2});   // a grey has no neighbours on the wheel
    CHECK(sets_from(book, 7, cloth).empty());
    // A picture's colours: the nearest dye for each, no dye twice, and the rest starts over.
    const DyeSet two = set_of(book, {find_dye(book, blue)->rgb[0], find_dye(book, grey)->rgb[0]}, cloth);
    CHECK(two == (DyeSet{blue, two[1], blue, two[1]}));
    CHECK(std::abs(find_dye(book, two[1])->lab[0].l - 50) < 1);
    CHECK(set_of(book, {}, cloth) == DyeSet{});
}

// ---- the helper --------------------------------------------------------------------------

namespace {

/// A character made of two pieces, whose changes go on when done() is called.
struct FakeCharacter {
    cmap::Palette colours = palette();
    std::vector<DyeThing> things = {worn(Slot::Chest, piece({1, 1, 0, 0}), {6, 5, 0, 0}), worn(Slot::Legs, piece({1, 1, 1, 0}, 0, kChannel1IsSkin), {6, 5, 4, 0})};
    std::vector<std::vector<DyeThing>> before, after;
    std::optional<Editor::Picks> coming;
    int puts = 0;

    sh::DyeHost host() {
        sh::DyeHost h;
        h.palette = [this] { return &colours; };
        h.things = [this] { return things; };
        h.busy = [this] { return coming.has_value(); };
        h.put = [this](const Editor::Picks& p) { coming = p, ++puts; };
        h.undo = [this] { after.push_back(things), things = before.back(), before.pop_back(); };
        h.redo = [this] { before.push_back(things), things = after.back(), after.pop_back(); };
        h.can_undo = [this] { return !before.empty(); };
        h.can_redo = [this] { return !after.empty(); };
        return h;
    }
    void done() {
        before.push_back(things);
        for (DyeThing& t : things)
            if (const auto it = coming->slot_dyes.find(t.slot); it != coming->slot_dyes.end()) t.parts[0].now = it->second;
        coming.reset();
    }
    std::string now(size_t i) const { return text(things[i].parts[0].now); }
};

} // namespace

CM_TEST(dye_helper, the_set_goes_on_in_one_step_and_back_in_one) {
    using Kind = sh::DyeHelper::Box::Kind;
    FakeCharacter who;
    sh::DyeHelper h(who.host());
    h.poll();
    CHECK_EQ(h.rows().size(), size_t{3});
    CHECK(h.rows()[0].boxes[0].kind == Kind::Own && h.rows()[0].boxes[2].kind == Kind::Own && h.rows()[0].boxes[3].kind == Kind::None);
    CHECK(h.rows()[2].boxes[0].kind == Kind::Skin && h.rows()[1].boxes[0].own);
    h.pick(2);
    h.select(0, 1);
    h.pick(3);
    CHECK_EQ(who.puts, 0);   // a draft
    CHECK(h.rows()[0].boxes[1].kind == Kind::Dye);
    h.put_on();
    CHECK_EQ(who.puts, 1);
    who.done();
    h.poll();
    CHECK_EQ(who.now(0), std::string("2:cloth 3:cloth - -"));
    CHECK_EQ(who.now(1), std::string("6:cloth 3:cloth 4:cloth -"));
    CHECK_FALSE(h.rows()[1].boxes[0].own);
    h.undo();
    h.poll();
    CHECK_EQ(who.now(0), std::string("6:cloth 5:cloth - -"));
    CHECK_EQ(who.now(1), std::string("6:cloth 5:cloth 4:cloth -"));
    CHECK_FALSE(h.can_undo());
    h.redo();
    h.poll();
    CHECK_EQ(who.now(0), std::string("2:cloth 3:cloth - -"));
    h.redo();   // nothing more
    CHECK(h.can_undo());
}

CM_TEST(dye_helper, a_single_piece_after_the_set) {
    FakeCharacter who;
    sh::DyeHelper h(who.host());
    h.poll();
    h.use_ready(0);   // no dye picked yet: nothing
    CHECK(h.set() == DyeSet{});
    h.pick(2);
    h.put_on();
    h.select(2, 0);   // the skin's channel cannot be picked: the next one
    CHECK_EQ(h.channel(), 1);
    h.pick(4);        // asked for while the set is still on its way
    CHECK_EQ(who.puts, 1);
    who.done();
    h.poll();
    CHECK_EQ(who.puts, 2);
    who.done();
    h.poll();
    CHECK_EQ(who.now(0), std::string("2:cloth 5:cloth - -"));
    CHECK_EQ(who.now(1), std::string("6:cloth 4:cloth 4:cloth -"));
    h.own_colour();
    who.done();
    h.poll();
    CHECK_EQ(who.now(1), std::string("6:cloth 5:cloth 4:cloth -"));
    CHECK_EQ(h.row(), 2);
    who.things.pop_back();   // the piece came off
    h.stale();
    h.poll();
    CHECK_EQ(h.row(), 0);
    who.things.clear();
    h.stale();
    h.poll();
    CHECK(h.rows().empty());
    h.pick(2);
    h.put_on();
    CHECK_EQ(who.puts, 3);
}

CM_TEST(dye_helper, the_list) {
    FakeCharacter who;
    sh::DyeHelper h(who.host());
    h.poll();
    CHECK_EQ(h.found().size(), size_t{5});
    CHECK(h.found()[0].how_near.empty());
    CHECK_FALSE(h.want_text("blue"));
    CHECK_FALSE(h.wanted().has_value());
    const colour::Rgb8 four = castlemist::ripper::dye_swatch(who.colours, who.colours.colors[3], 0);
    CHECK(h.want_text(colour::to_hex(four)));
    CHECK_EQ(h.found()[0].id, 4u);
    CHECK_EQ(h.found()[0].how_near, std::string("Almost the same"));
    h.set_material(2);
    CHECK(h.found()[0].how_near != "Almost the same" || h.found()[0].rgb != four);
    h.search("no such dye");
    CHECK(h.found().empty());
    h.search("");
    h.want_none();
    CHECK_EQ(h.found().size(), size_t{5});
}

CM_TEST(dye_helper, a_picture) {
    // A .bmp with an alpha channel nobody filled in, as programs put on the clipboard.
    const int w = 1200, h = 20;
    BITMAPFILEHEADER f{};
    BITMAPINFOHEADER i{};
    i.biSize = sizeof i;
    i.biWidth = w;
    i.biHeight = -h;
    i.biPlanes = 1;
    i.biBitCount = 32;
    f.bfType = 0x4D42;
    f.bfOffBits = sizeof f + sizeof i;
    f.bfSize = static_cast<DWORD>(f.bfOffBits + size_t{4} * w * h);
    std::vector<uint8_t> bytes(f.bfSize);
    std::memcpy(bytes.data(), &f, sizeof f);
    std::memcpy(bytes.data() + sizeof f, &i, sizeof i);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint8_t bgra[4] = {static_cast<uint8_t>(x < w / 2 ? 200 : 20), 30, static_cast<uint8_t>(x < w / 2 ? 10 : 220), 0};
            std::memcpy(&bytes[f.bfOffBits + (static_cast<size_t>(y) * w + static_cast<size_t>(x)) * 4], bgra, 4);
        }
    const sh::DyePicture p = sh::read_dye_picture(bytes);
    CHECK_EQ(p.error, std::string());
    CHECK_EQ(p.w, 900);
    CHECK_EQ(p.h, 15);
    CHECK_EQ(p.main.size(), size_t{2});
    CHECK_EQ(int{p.rgba[3]}, 255);
    CHECK(p.rgba[0] == 10 && p.rgba[1] == 30 && p.rgba[2] == 200);
    // The clipboard has the same without the file's header.
    const std::vector<uint8_t> dib(bytes.begin() + sizeof f, bytes.end());
    CHECK(sh::bmp_of_dib(dib) == bytes);
    std::vector<uint8_t> masks = dib;   // three masks after the header
    masks[offsetof(BITMAPINFOHEADER, biCompression)] = BI_BITFIELDS;
    const uint32_t rgb[3] = {0xFF0000, 0xFF00, 0xFF};
    masks.insert(masks.begin() + sizeof i, reinterpret_cast<const uint8_t*>(rgb), reinterpret_cast<const uint8_t*>(rgb + 3));
    CHECK(sh::read_dye_picture(sh::bmp_of_dib(masks)).rgba == p.rgba);
    CHECK(sh::bmp_of_dib({1, 2, 3}).empty());
    CHECK(sh::bmp_of_dib(std::vector<uint8_t>(40, 0xFF)).empty());
    CHECK_FALSE(sh::read_dye_picture({}).error.empty());
    CHECK_FALSE(sh::read_dye_picture({'n', 'o', 'p', 'e'}).error.empty());
}
