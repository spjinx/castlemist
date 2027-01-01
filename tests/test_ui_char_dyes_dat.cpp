/// @file
/// @brief The dye helper's rules (ui/char_dyes.h) against a real Gw2.dat: every armor piece on every body, and sets put
///        on characters on the Game 1:1 surface and taken back, frame by frame.
///
/// CM_CHAR_EDITOR_SHOTS=<folder> keeps the frames. CM_DYE_RULES=<file> gets a line for each skin on each body with the
/// channels it offers, and one for each outfit, to compare with the API's dye_slots.
///
/// Built only with external/bgfx. Skips without GW2_TEST_DAT / GW2_TEST_TEMPLATE or a hardware D3D11 device.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/character/resolver.h"
#include "castlemist/format/content_map.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/character_rig.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/ripper/armor_preview.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ui/char_dyes.h"
#include "castlemist/ui/char_editor.h"

#include <d3d11.h>
#include <windows.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace bv = castlemist::gw2bgfxview;
namespace ce = castlemist::ui::char_editor;
namespace ch = castlemist::character;
namespace cmap = castlemist::cmap;
using ce::Slot;
using ce::SourceKind;

namespace {

constexpr int kW = 640, kH = 640;
constexpr size_t kBmpBytes = 54 + size_t(kW) * kH * 4;

Gw2Dat& dat_or_skip() {
    static Gw2Dat dat;
    static bool tried = false, ok = false;
    if (!tried && !::castlemist::test::gate_data_free()) {
        tried = true;
        const char* env = std::getenv("GW2_TEST_DAT");
        if (env && *env) {
            if (FILE* f = std::fopen(env, "rb")) {
                std::fclose(f);
                try {
                    load_dat_file(dat, env);
                    ok = !dat.mft_data_list.empty();
                } catch (const std::exception&) {
                    ok = false;
                }
            }
        }
    }
    if (!ok) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!::castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    return dat;
}

bool have_device() {
    ID3D11Device* dev = nullptr;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev,
                                 nullptr, nullptr)))
        return false;
    dev->Release();
    return true;
}

struct Surface {
    HWND wnd = nullptr;
    bool up = false;
    ~Surface() {
        if (up) bv::shutdown();
        if (wnd) DestroyWindow(wnd);
    }
    void start() {
        CHECK(bv::available());
        if (!have_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
        WNDCLASSA wc{};
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.lpszClassName = "cm_test_char_dyes";
        RegisterClassA(&wc);
        wnd = CreateWindowExA(0, wc.lpszClassName, "char dyes test", WS_POPUP, 0, 0, kW, kH, nullptr, nullptr,
                              wc.hInstance, nullptr);
        CHECK(wnd != nullptr);
        _putenv_s("GW2_GAME11_TIME", "1.5");
        up = bv::initialize(wnd);
        _putenv_s("GW2_GAME11_TIME", "");
        CHECK(up);
        bv::on_resize(kW, kH);
    }
};

/// Pixels whose colour differs between two frames.
int differ(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    int n = 0;
    for (size_t i = 54; i + 3 < a.size() && i + 3 < b.size(); i += 4)
        n += a[i] != b[i] || a[i + 1] != b[i + 1] || a[i + 2] != b[i + 2];
    return n;
}

/// The content map from the cntc packs by fileId, cleared at scope end when built here.
struct ContentMap {
    bool own = !castlemist::cmap::built();
    explicit ContentMap(Gw2Dat& dat) {
        if (!own) return;
        std::vector<MftData> packs;
        std::vector<uint32_t> file_ids;
        for (uint32_t fid = 1282861; fid >= 1282830; --fid) {
            const uint32_t base = get_by_base_id(dat, fid);
            if (!base || base > dat.mft_data_list.size()) SKIP_NO_DATA("cntc fileId " + std::to_string(fid) + " is not in this Gw2.dat");
            packs.push_back(dat.mft_data_list[base - 1]);
            file_ids.push_back(fid);
        }
        castlemist::cmap::build(dat.file_info.file_path, packs, file_ids, nullptr);
    }
    ~ContentMap() {
        if (own) castlemist::cmap::clear();
    }
};

int race_named(ce::Editor& ed, const char* name) {
    const std::vector<std::string>& races = ed.races();
    for (size_t i = 0; i < races.size(); ++i)
        if (races[i] == name) return (int)i;
    return -1;
}

std::vector<uint8_t> quiet_frame(const std::string& keep_as = {}) {
    const char* keep = std::getenv("CM_CHAR_EDITOR_SHOTS");
    const bool kept = keep && *keep && !keep_as.empty();
    const std::filesystem::path path = kept ? std::filesystem::path(keep) / (keep_as + ".bmp")
                                            : std::filesystem::temp_directory_path() / ("cm_random_" + std::to_string(GetCurrentProcessId()) + ".bmp");
    CHECK(bv::save_screenshot(path.string().c_str()));
    std::ifstream in(path, std::ios::binary);
    std::vector<uint8_t> bmp((std::istreambuf_iterator<char>(in)), {});
    in.close();
    std::error_code ec;
    if (!kept) std::filesystem::remove(path, ec);
    CHECK_EQ(bmp.size(), kBmpBytes);
    return bmp;
}

std::string put(ce::Editor& ed, Gw2Dat& dat, const ce::Editor::Picks& picks) {
    std::string error;
    const auto change = ed.plan_change(picks, error);
    if (!change) return "no plan: " + error;
    ed.begin_change(change, ce::Editor::read(dat, *change));
    while (ed.change_next(error)) {}
    return error;
}

std::string back(ce::Editor& ed, Gw2Dat& dat, const std::shared_ptr<const ce::Editor::State>& to) {
    std::string error;
    const auto way = ed.plan_state(to);
    if (!way) return "no way back";
    ed.begin_change(way, ce::Editor::read(dat, *way));
    while (ed.change_next(error)) {}
    return error;
}

void wear(ce::Editor& ed, Slot slot, uint32_t skin, SourceKind kind = SourceKind::Skin) {
    ce::SlotRequest rq;
    rq.kind = kind;
    rq.text = std::to_string(skin);
    std::string error;
    if (!ed.apply(slot, rq, error)) ::castlemist::test::fail(__FILE__, __LINE__, std::to_string(skin) + ": " + error);
}

/// The dye ids a part shows, by channel; 0 = none.
std::array<uint32_t, 4> ids(const std::vector<ch::ManifestDye>& dyes) {
    std::array<uint32_t, 4> out{};
    for (const ch::ManifestDye& d : dyes) out[static_cast<size_t>(d.slot)] = d.color_id;
    return out;
}

const char* const kBodies[] = {"AsuraMale", "AsuraFemale", "CharrMale", "CharrFemale", "HumanMale", "HumanFemale", "NornMale", "NornFemale", "SylvariMale", "SylvariFemale"};

} // namespace

CM_TEST(char_dyes_dat, the_rules_on_every_piece) {
    Gw2Dat& dat = dat_or_skip();
    ContentMap cmap_(dat);
    const cmap::Palette* palette = castlemist::ripper::dye_palette();
    CHECK(palette != nullptr);
    if (!palette) return;
    int short_colors = 0;
    for (const cmap::PaletteColor& c : palette->colors) short_colors += c.materials.size() < 3;
    std::printf("  %zu dyes, %d without a shift for metal; %zu in the book\n", palette->colors.size(), short_colors, ce::dye_book(*palette).size());
    CHECK_EQ(short_colors, 0);
    ce::Editor ed(dat);
    CHECK_FALSE(ed.races().empty());
    const auto comp = ed.composite_file();
    CHECK(comp != nullptr);
    if (!comp) return;
    std::ofstream out;
    if (const char* file = std::getenv("CM_DYE_RULES"); file && *file) out.open(file);
    for (const char* who : kBodies) {
        const auto* body = comp->race(who);
        CHECK(body != nullptr);
        if (!body) continue;
        int skins = 0, bark = 0, none = 0, gaps = 0, lost = 0;
        for (const cmap::ArmorSkinFacts& a : cmap::armor_skins()) {
            const auto* fd = a.token ? comp->piece(*body, a.token) : nullptr;
            if (!fd) continue;
            ++skins;
            std::string channels;
            bool gap = false, stopped = false;
            for (int c = 0; c < 4; ++c) {
                const bool on = ce::offers_dye(*fd, c);
                gap |= on && stopped;
                stopped |= !on;
                channels += on ? static_cast<char>('0' + ce::dye_material(*fd, c)) : '-';
                lost += on && a.default_dyes[static_cast<size_t>(c)] && !ce::dye_on(*palette, a.default_dyes[static_cast<size_t>(c)], c, 0);
            }
            gaps += gap;
            none += channels == "----";
            bark += fd->mask_dye[0] && !ce::offers_dye(*fd, 0);
            if (out) {
                out << "skin\t" << who << '\t' << a.skin_id << '\t' << channels;
                for (const uint32_t d : a.default_dyes) out << '\t' << d;
                out << '\t' << int{fd->flags} << '\n';
            }
        }
        std::printf("  %-13s %5d skins, %4d with no dye, %4d with a gap, %3d with the skin's colour on channel 1\n", who, skins, none, gaps, bark);
        CHECK(skins > 3000);
        CHECK_EQ(lost, 0);   // every own colour is a dye of the palette
        const std::string race(who);
        if (race.find("Sylvari") == 0) CHECK(bark > 0);
    }
    if (!out) return;
    for (const std::string who : kBodies)
        for (uint32_t id = 1; id < 400; ++id) {
            ce::DyeThing t;
            t.slot = Slot::Outfit;
            t.channels = ce::outfit_channels(id);
            for (const ch::ManifestPiece& p : ch::outfit_pieces(id, *comp, who, ch::CmapAssetLookup{}))
                if (const auto* fd = comp->piece(*comp->race(who), p.skin_token)) {
                    ce::DyePart part;
                    part.piece = *fd;
                    t.parts.push_back(part);
                }
            if (t.parts.empty()) continue;
            ce::settle(t);
            out << "outfit\t" << who << '\t' << id << '\t' << t.offered[0] << t.offered[1] << t.offered[2] << t.offered[3];
            out << '\n';
        }
}

CM_TEST(char_dyes_dat, a_set_goes_on_and_back) {
    Gw2Dat& dat = dat_or_skip();
    Surface s;
    s.start();
    ContentMap cmap_(dat);
    const cmap::Palette* palette = castlemist::ripper::dye_palette();
    CHECK(palette != nullptr);
    if (!palette) return;
    const std::vector<ce::DyeColour> book = ce::dye_book(*palette);
    const auto named = [&](const char* name) {
        const auto it = std::find_if(book.begin(), book.end(), [&](const ce::DyeColour& d) { return d.name == name; });
        return it == book.end() ? 0u : it->id;
    };
    // Four that are far apart, also when a name changes.
    ce::DyeSet set{named("Celestial"), named("Midnight Ice"), named("Gold"), named("Cherry")};
    for (size_t i = 0; i < 4; ++i)
        if (!set[i]) set[i] = book[(i * 2 + 1) * book.size() / 8].id;
    ce::Editor ed(dat);
    std::string err;
    using Skins = std::vector<std::pair<Slot, uint32_t>>;
    // Sets everyone knows, and on the sylvari the Drover shoulders, whose first channel is her skin.
    const Skins draconic = {{Slot::Chest, 131}, {Slot::Legs, 132}, {Slot::Shoulders, 138}, {Slot::Boots, 140}, {Slot::Head, 152}, {Slot::Gloves, 246}, {Slot::Back, 10084}};
    const Skins light = {{Slot::Chest, 9}, {Slot::Legs, 10}, {Slot::Shoulders, 29}, {Slot::Boots, 30}, {Slot::Gloves, 39}};
    Skins bark = draconic;
    bark[2].second = 320;
    const struct {
        const char* who;
        Skins armor;
        uint32_t outfit;
    } cases[] = {{"HumanFemale", draconic, 0}, {"CharrMale", draconic, 0}, {"AsuraFemale", light, 0}, {"NornMale", draconic, 9}, {"SylvariFemale", bark, 0}};
    for (const auto& one : cases) {
        std::printf("  ---- %s%s\n", one.who, one.outfit ? " in an outfit" : "");
        CHECK(ed.set_race(race_named(ed, one.who), err));
        ed.set_clip(-1);
        CHECK(ce::dyeable(ed).empty());   // underwear takes no dye
        for (const auto& [slot, skin] : one.armor) wear(ed, slot, skin);
        if (one.outfit) wear(ed, Slot::Outfit, one.outfit, SourceKind::Outfit);
        const std::string at = std::string("dyes-") + one.who;
        const auto first = quiet_frame(at + "-1-first");
        const std::vector<ce::DyeThing> before = ce::dyeable(ed);
        CHECK_EQ(before.size(), one.outfit ? size_t{2} : one.armor.size());
        // Own colours for all, then the set.
        const auto at_first = ed.state();
        CHECK_EQ(put(ed, dat, ce::set_picks(*palette, before, {})), std::string());
        const auto in_own = ed.state();
        const auto own = quiet_frame(at + "-2-own");
        for (const ce::DyeThing& t : ce::dyeable(ed))
            for (const ce::DyePart& p : t.parts)
                for (int c = 0; c < 4; ++c)
                    if (t.offered[static_cast<size_t>(c)]) CHECK_EQ(ids(p.now)[static_cast<size_t>(c)], ids(p.own)[static_cast<size_t>(c)]);
        CHECK_EQ(put(ed, dat, ce::set_picks(*palette, ce::dyeable(ed), set)), std::string());
        const auto in_set = ed.state();
        const auto dyed = quiet_frame(at + "-3-set");
        CHECK(differ(own, dyed) > 2000);
        int channels = 0, skin_channels = 0;
        const std::vector<ce::DyeThing> now = ce::dyeable(ed);
        CHECK_EQ(now.size(), before.size());
        for (size_t i = 0; i < now.size() && i < before.size(); ++i) {
            skin_channels += now[i].skin_channel;
            for (size_t k = 0; k < now[i].parts.size(); ++k)
                for (size_t c = 0; c < 4; ++c) {
                    const uint32_t got = ids(now[i].parts[k].now)[c];
                    const bool has = now[i].parts[k].piece ? ce::offers_dye(*now[i].parts[k].piece, static_cast<int>(c)) : ids(now[i].parts[k].own)[c] != 0;
                    const bool dyed_here = now[i].offered[c] && has;
                    channels += dyed_here;
                    CHECK_EQ(got, dyed_here ? set[c] : ids(before[i].parts[k].now)[c]);
                }
        }
        std::printf("  %zu things, %d channels dyed, %d with the skin's colour; %d pixels differ\n", now.size(), channels, skin_channels, differ(own, dyed));
        CHECK_EQ(skin_channels, std::string(one.who) == "SylvariFemale" ? 1 : 0);
        // One piece alone, then back, back, back.
        const ce::DyeThing& last = now.front();
        int c = 0;
        while (c < 3 && !last.offered[static_cast<size_t>(c)]) ++c;
        CHECK_EQ(put(ed, dat, ce::channel_picks(*palette, last, c, set[3] == set[static_cast<size_t>(c)] ? set[0] : set[3])), std::string());
        CHECK(differ(dyed, quiet_frame(at + "-4-one")) > 20);
        CHECK_EQ(back(ed, dat, in_set), std::string());
        CHECK_EQ(differ(dyed, quiet_frame()), 0);
        CHECK_EQ(back(ed, dat, in_own), std::string());
        CHECK_EQ(differ(own, quiet_frame()), 0);
        CHECK_EQ(back(ed, dat, at_first), std::string());
        CHECK_EQ(differ(first, quiet_frame()), 0);
        if (one.outfit) continue;
        // Another piece since is another step: from after it all the way back.
        CHECK_EQ(put(ed, dat, ce::set_picks(*palette, ce::dyeable(ed), set)), std::string());
        wear(ed, Slot::Chest, one.armor[0].second == 131 ? 9 : 131);
        CHECK_EQ(back(ed, dat, at_first), std::string());
        CHECK(ce::Editor::same(*at_first, *ed.state(), true));
        CHECK_EQ(differ(first, quiet_frame()), 0);
    }
}
