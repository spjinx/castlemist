/// @file
/// @brief Tools > Shaders in the game program (castlemist/ui/shell_exe_shaders.h): its list, search
///        and order, and the window's model over a made-up program and archive.

#include "test_framework.h"

#include "asset_manifest_fixture.h"
#include "castlemist/ui/shell_exe_shaders.h"
#include "exe_shader_fixture.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>

namespace {
namespace fs = std::filesystem;
namespace fx = exe_fixture;
using namespace castlemist;
using namespace castlemist::ui::shell;
using Rows = std::vector<uint32_t>;

struct Scratch {
    fs::path root = fs::current_path() / ("cm_ui_exe_shaders_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Scratch() { CHECK(fs::create_directory(root)); }
    ~Scratch() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    fs::path file(const char* name, const fx::Bytes& bytes) const {
        const fs::path p = root / name;
        std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        return p;
    }
};

fx::Bytes read_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

bool pump_until(const std::function<bool()>& done, int budget_ms = 10000) {
    const DWORD start = GetTickCount();
    while (!done()) {
        if (GetTickCount() - start > static_cast<DWORD>(budget_ms)) return false;
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(2);
    }
    return true;
}
bool settled(const ExeShaderTool& t) {
    return pump_until([&] { return !t.reading() && !t.comparing() && !t.saving(); });
}

struct App {
    fs::path program, kept;
    std::string dat;
    uint64_t archive = 1;
    std::optional<Rows> materials;
    std::vector<ExeMaterial> opened;
    ExeShaderTool::Host host() {
        ExeShaderTool::Host h;
        h.dat_path = [this] { return dat; };
        h.archive = [this] { return archive; };
        h.program = [this] { return program; };
        h.keep_program = [this](const fs::path& p) { kept = p; };
        h.materials = [this] { return materials; };
        h.open_material = [this](uint32_t base, int shader) { opened.push_back({base, shader}); };
        return h;
    }
};

// The program's shaders, as it lists them: a vertex one, the water one, the renamed one, a compute one.
enum : uint32_t { kVertex = 0, kWater = 1, kRenamed = 2, kCompute = 3 };

bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

} // namespace

CM_TEST(ui_exe_shaders, the_list_filters_searches_and_sorts) {
    const extract::ExeShaders all = extract::read_exe_shaders(fx::program());
    CHECK_EQ(all.shaders.size(), size_t(4));
    if (all.shaders.size() != 4) return;
    ExeQuery q;
    CHECK(list_exe_shaders(all, {}, q) == (Rows{kVertex, kWater, kRenamed, kCompute}));
    q.ascending = false;
    CHECK(list_exe_shaders(all, {}, q) == (Rows{kCompute, kWater, kRenamed, kVertex}));   // equal ones as listed
    q.ascending = true;
    q.tab = 1;
    CHECK(list_exe_shaders(all, {}, q) == (Rows{kWater, kRenamed}));
    q.tab = 2;
    CHECK(list_exe_shaders(all, {}, q) == Rows{kCompute});
    q.tab = kExePictures;
    CHECK(list_exe_shaders(all, {}, q).empty());

    q.tab = kExeAll;
    q.words = extract::exe_shader_words("Pixel WTRPR");
    CHECK(list_exe_shaders(all, {}, q) == Rows{kWater});
    q.words = extract::exe_shader_words("wtrprmp compute");
    CHECK(list_exe_shaders(all, {}, q).empty());

    q.words.clear();
    q.column = ExeColumn::Times;
    q.ascending = false;
    CHECK_EQ(list_exe_shaders(all, {}, q)[0], uint32_t(kWater));   // three times
    q.column = ExeColumn::Materials;
    CHECK_EQ(list_exe_shaders(all, {{}, {}, {}, {{7, 0}}}, q)[0], uint32_t(kCompute));
    CHECK(list_exe_shaders(all, {}, q) == (Rows{kVertex, kWater, kRenamed, kCompute}));   // not known yet
    // Shaders without a guess come last both ways.
    q.column = ExeColumn::Use;
    CHECK(list_exe_shaders(all, {}, q).back() != kWater);
    q.ascending = true;
    CHECK(list_exe_shaders(all, {}, q).back() != kWater);
}

CM_TEST(ui_exe_shaders, the_window_lists_and_describes_the_program) {
    const Scratch s;
    App app;
    app.program = s.file("Game.exe", fx::program());
    ExeShaderTool t(app.host());
    unsigned seen = 0;
    t.on_change = [&](unsigned c) { seen |= c; };
    t.start();
    CHECK(t.reading());
    CHECK(settled(t));
    CHECK(seen & ExeShaderTool::Rows);
    CHECK_FALSE(t.failed());
    CHECK_EQ(t.row_count(), size_t(4));
    CHECK_EQ(t.tabs().size(), size_t(5));
    CHECK_EQ(t.tabs()[2].label, std::string("Pixel"));
    CHECK_EQ(t.tabs()[2].count, size_t(2));
    CHECK_EQ(t.status(), std::string("4 different shaders in Game.exe, 6 copies in all. 1 more is for OpenGL or Vulkan and not listed."));
    CHECK_EQ(t.save_all_label(), std::string("Save all 4..."));

    const ExeShaderTool::Row row = t.row(kWater);
    CHECK_EQ(row.kind, std::string("Pixel"));
    CHECK_EQ(row.use, std::string("Water, Reflections, Fog"));
    CHECK_EQ(row.names, std::string("wtrprmp, FogColorFar, ssReflect"));
    CHECK_EQ(row.times, std::string("3"));
    CHECK_EQ(row.materials, std::string());
    CHECK_EQ(t.row(99).id, std::string());

    CHECK_FALSE(t.picked().any);
    t.pick(kWater);
    CHECK_EQ(t.picked().title, "Pixel shader " + row.id);
    CHECK(has(t.picked().facts, "12 instructions"));
    CHECK_EQ(t.picked().use, std::string("Likely use: Water, Reflections, Fog"));
    CHECK(has(t.picked().why, "From its names: Water: wtrprmp"));
    CHECK_EQ(t.picked().passes, std::string());   // no template, no passes
    CHECK_EQ(t.picked().places, std::string("3 times in the program, 1 of them in its built-in shader files."));
    CHECK_EQ(t.picked().materials, std::string());   // no archive was asked
    CHECK_EQ(t.file_name(), "pixel_" + row.id);

    // The pick stays while it is listed, and its details stay when it is not.
    t.search("wtr");
    CHECK_EQ(t.row_count(), size_t(1));
    CHECK_EQ(t.picked_row(), 0);
    CHECK_EQ(t.tabs()[0].count, size_t(1));
    CHECK_EQ(t.save_all_label(), std::string("Save the one listed..."));
    t.search("histparams");
    CHECK_EQ(t.picked_row(), -1);
    CHECK_EQ(t.picked().shader, int(kWater));
    t.search("zzz");
    CHECK_EQ(t.empty_text(), std::string("No shader matches."));
    CHECK_EQ(t.save_all_label(), std::string());
    t.search("");
    t.sort_by(ExeColumn::Times);
    CHECK_FALSE(t.ascending());          // the most first
    CHECK_EQ(t.picked_row(), 0);
    t.sort_by(ExeColumn::Times);
    CHECK(t.ascending());
    CHECK_EQ(t.picked_row(), 3);
    t.pick(-1);
    CHECK_FALSE(t.picked().any);
}

CM_TEST(ui_exe_shaders, the_pictures_have_a_tab) {
    const Scratch s;
    App app;
    app.program = s.file("Game.exe", fx::program());
    ExeShaderTool t(app.host());
    t.start();
    CHECK(settled(t));
    t.pick(kWater);
    t.pick_tab(kExePictures);
    CHECK_EQ(t.row_count(), size_t(1));
    CHECK_EQ(t.picked_row(), -1);        // the shader picked is no picture
    CHECK_EQ(t.row(0).names, std::string("2 x 1"));
    t.pick(0);
    CHECK(t.picked().is_picture);
    CHECK_EQ(t.picked().shader, -1);
    CHECK(t.picked().picture.valid());
    CHECK_EQ(t.picked().picture.width, 2);
    CHECK_EQ(t.file_name(), std::string("picture_1"));
    t.save_picked(s.root / "p.png", false);
    CHECK(read_file(s.root / "p.png") == fx::png());
    t.pick_tab(kExeAll);
    CHECK_EQ(t.picked_row(), -1);
}

CM_TEST(ui_exe_shaders, the_same_shader_in_a_material_is_found) {
    const Scratch s;
    App app;
    app.program = s.file("Game.exe", fx::program());
    app.dat = (s.root / "made-up.dat").string();
    // Files 3 to 5: other shaders only, then the water one behind a vertex one, then no material at all.
    cm_test_manifest::write_archive(app.dat, {{10, fx::material_around({material_fixture::pixel_blob()})},
                                              {11, fx::material_around({material_fixture::vertex_blob(), fx::rebuilt(fx::water_blob())})},
                                              {12, {1, 2, 3}}});
    ExeShaderTool t(app.host());
    t.start();
    CHECK(pump_until([&] { return !t.reading(); }));
    t.pick(kWater);
    CHECK_FALSE(t.comparing());                      // the list of files is not ready
    CHECK_EQ(t.picked().materials, std::string());
    app.materials = Rows{3, 4, 5, 999};              // 999 is not in the archive
    CHECK(pump_until([&] { return !t.picked().materials.empty(); }));
    CHECK_EQ(t.picked().materials, std::string("The very same code is in 1 shader file of your Gw2.dat:"));
    CHECK_EQ(t.picked().files.size(), size_t(1));
    CHECK_EQ(t.row(kWater).materials, std::string("1"));
    CHECK_EQ(t.row(kRenamed).materials, std::string());
    if (!t.picked().files.empty()) CHECK_EQ(t.picked().files[0].base, 4u);
    t.open_material(0);
    t.open_material(5);
    CHECK_EQ(app.opened.size(), size_t(1));
    t.pick(kRenamed);
    CHECK_EQ(t.picked().materials, std::string("No shader file in your Gw2.dat has the same code."));

    // Read again: the one picked stays, and says nothing about materials until they are compared again.
    t.pick(kWater);
    std::optional<std::string> at_once;
    t.on_change = [&](unsigned) {
        if (!t.reading() && !at_once) at_once = t.picked().materials;
    };
    t.start();
    CHECK(pump_until([&] { return at_once.has_value(); }));
    CHECK_EQ(at_once.value_or("?"), std::string());
    CHECK(settled(t));
    CHECK_EQ(t.picked().materials, std::string("The very same code is in 1 shader file of your Gw2.dat:"));
    t.on_change = {};

    // Another archive: everything is read and compared again.
    app.archive = 2;
    app.materials = Rows{3};
    t.open_material(0);                              // the old ids mean nothing there
    CHECK_EQ(app.opened.size(), size_t(1));
    CHECK(pump_until([&] { return has(t.picked().materials, "No shader file"); }));
    CHECK_EQ(t.picked().shader, int(kWater));
    CHECK_EQ(t.row(kWater).materials, std::string());
}

CM_TEST(ui_exe_shaders, a_file_without_shaders_says_so) {
    const Scratch s;
    App app;
    ExeShaderTool t(app.host());
    t.start();
    CHECK(settled(t));
    CHECK(t.failed());
    CHECK_EQ(t.empty_text(), std::string("Choose the game's program file, Gw2-64.exe, to see its shaders."));
    CHECK_EQ(t.status(), std::string());
    app.dat = "somewhere.dat";
    t.start();
    CHECK(settled(t));
    CHECK(has(t.empty_text(), "not beside the open Gw2.dat"));

    t.choose(s.file("plain.exe", {'M', 'Z', 1, 2, 3}));
    CHECK(settled(t));
    CHECK(t.failed());
    CHECK_FALSE(t.empty_text().empty());
    CHECK(app.kept.empty());             // only a program with shaders is remembered
    CHECK_EQ(t.save_all_label(), std::string());
    t.choose(s.file("Game.exe", fx::program()));
    CHECK(settled(t));
    CHECK_FALSE(t.failed());
    CHECK(app.kept == s.root / "Game.exe");
    CHECK_EQ(t.row_count(), size_t(4));
}

CM_TEST(ui_exe_shaders, one_or_all_are_saved) {
    const Scratch s;
    App app;
    app.program = s.file("Game.exe", fx::program());
    ExeShaderTool t(app.host());
    t.start();
    CHECK(settled(t));
    t.pick(kWater);
    t.save_picked(s.root / "w.dxbc", false);
    CHECK_EQ(t.status(), std::string("Saved w.dxbc."));
    const auto code = t.shaders()->shaders[kWater].code();
    CHECK(read_file(s.root / "w.dxbc") == fx::Bytes(code.begin(), code.end()));
    t.save_picked(s.root / "w.txt", true);
    const auto text = read_file(s.root / "w.txt");
    CHECK(has(std::string(text.begin(), text.end()), "wtrprmp"));
    t.save_picked(s.root / "no such folder" / "w.txt", true);
    CHECK(has(t.status(), "w.txt could not be saved"));

    t.pick_tab(1);
    t.save_all(s.root);
    CHECK(t.saving());
    CHECK(settled(t));
    CHECK(has(t.status(), "Saved 2 shaders (5 files) in "));
    const fs::path to = s.root / "gw2-exe-shaders";
    CHECK(read_file(to / (t.file_name() + ".dxbc")) == read_file(s.root / "w.dxbc"));
    size_t files = 0;
    for ([[maybe_unused]] const auto& e : fs::directory_iterator(to)) ++files;
    CHECK_EQ(files, size_t(5));          // two of each, and the table
}

namespace {
// Stands in for the graphics card: remembers what it was asked for.
struct Painter {
    std::mutex m;
    std::vector<render::ShaderPictureAsk> asked;
    int partner = -1;
    bool moves = false;
    bool as_asked = false;   // as large as asked for, not 2 pixels
    ExeShaderPictures::Paint paint() {
        return [this](const ExeShaderPictures::All&, const render::ShaderPictureAsk& a) {
            const std::lock_guard lock(m);
            asked.push_back(a);
            render::ShaderPicture p;
            p.size = as_asked ? a.size : 2;
            p.rgba.assign(size_t(p.size) * size_t(p.size) * 4, uint8_t(a.shader + 1));
            p.kind = render::ShaderPictureKind::Varied;
            p.views = {"On screen", "Alpha"};
            p.view = a.view.empty() ? "On screen" : a.view;
            p.shape = a.shape == render::StandInShape::Best ? render::StandInShape::Sphere : a.shape;
            p.partner = partner;
            p.moves = moves;
            return p;
        };
    }
    std::vector<uint32_t> small() {
        const std::lock_guard lock(m);
        std::vector<uint32_t> out;
        for (const auto& a : asked)
            if (a.size == ExeShaderPictures::kSmall) out.push_back(a.shader);
        return out;
    }
    size_t count() {
        const std::lock_guard lock(m);
        return asked.size();
    }
    render::ShaderPictureAsk last() {
        const std::lock_guard lock(m);
        return asked.empty() ? render::ShaderPictureAsk{} : asked.back();
    }
};
void pump(int ms) {
    pump_until([] { return false; }, ms);
}
} // namespace

// "Save all" puts each shader's picture beside its files, with the same name.
CM_TEST(ui_exe_shaders, all_are_saved_with_their_pictures) {
    const Scratch s;
    App app;
    app.program = s.file("Game.exe", fx::program());
    Painter painter;
    auto host = app.host();
    host.paint = [&, paint = painter.paint()](const ExeShaderPictures::All& all, const render::ShaderPictureAsk& a) {
        render::ShaderPicture p = paint(all, a);
        if (a.shader == 0) p.kind = render::ShaderPictureKind::Nothing;   // the first draws nothing
        return p;
    };
    ExeShaderTool t(host);
    t.start();
    CHECK(settled(t));
    const size_t all = t.row_count();
    t.save_all(s.root);
    CHECK(t.saving());
    t.pick(1);                                       // the window goes on
    CHECK_EQ(t.picked_row(), 1);
    CHECK(settled(t));
    const std::string n = std::to_string(all);
    CHECK(has(t.status(), ("Saved " + n + " shaders (" + std::to_string(2 * all + 1) + " files) and " + std::to_string(all - 1) + " pictures in ").c_str()));
    CHECK(has(t.status(), "1 shader has no picture of its own."));
    size_t pictures = 0;
    for (const auto& e : fs::directory_iterator(s.root / "gw2-exe-shaders"))
        if (e.path().extension() == ".png") {
            ++pictures;
            CHECK(fs::exists(fs::path(e.path()).replace_extension(".dxbc")));
            CHECK(fs::exists(fs::path(e.path()).replace_extension(".txt")));
        }
    CHECK_EQ(pictures, all - 1);
}

CM_TEST(ui_exe_shaders, saving_can_be_stopped) {
    const Scratch s;
    App app;
    app.program = s.file("Game.exe", fx::program());
    Painter painter;
    auto host = app.host();
    host.paint = painter.paint();
    ExeShaderTool t(host);
    t.start();
    CHECK(settled(t));
    bool stopped = false;
    t.on_change = [&](unsigned) {
        if (t.pictures().saving().done == 1 && !stopped) {
            stopped = true;
            t.stop_saving();
        }
    };
    t.save_all(s.root);
    CHECK(settled(t));
    CHECK(stopped);
    CHECK(has(t.status(), "Stopped. Saved "));
    CHECK(has(t.status(), " and 1 picture in "));
    pump(50);
    size_t pictures = 0;
    for (const auto& e : fs::directory_iterator(s.root / "gw2-exe-shaders")) pictures += e.path().extension() == ".png";
    CHECK(pictures <= 2);                            // and the one in hand
}

CM_TEST(ui_exe_shaders, small_pictures_come_for_the_rows_on_show_first) {
    Painter fake;
    ExeShaderPictures p(fake.paint());
    std::vector<uint32_t> told;
    p.on_small = [&](uint32_t s) { told.push_back(s); };
    p.set_shaders(std::make_shared<const extract::ExeShaders>(extract::read_exe_shaders(fx::program())));
    CHECK(p.small(kVertex) == nullptr);
    Sleep(120);                              // scrolled on: two more rows, together
    CHECK(p.small(kCompute) == nullptr);
    CHECK(p.small(kWater) == nullptr);
    CHECK(p.small(99) == nullptr);
    p.show(kRenamed);
    CHECK(p.drawing());
    pump(60);
    CHECK_EQ(fake.count(), size_t(0));       // nobody can see it
    p.set_order({kVertex, kWater, kRenamed, kCompute});
    p.set_awake(true);
    CHECK(pump_until([&] { return p.small_count() == 4; }));
    // The one picked, then the rows asked for last from the top, then those before, then the rest.
    CHECK(fake.asked[0].size == ExeShaderPictures::kLarge && fake.asked[0].shader == kRenamed);
    CHECK(fake.small() == (std::vector<uint32_t>{kCompute, kWater, kVertex, kRenamed}));
    CHECK(told == fake.small());
    CHECK_FALSE(p.drawing());
    CHECK(p.small(kWater) && p.small(kWater)->rgba[0] == kWater + 1);
    pump(60);
    CHECK_EQ(fake.count(), size_t(5));       // each once
    // Another program: all of them go.
    p.set_shaders(nullptr);
    CHECK_EQ(p.small_count(), size_t(0));
    CHECK(p.small(kWater) == nullptr);
    CHECK_FALSE(p.drawing());

    ExeShaderPictures none(nullptr);
    none.set_shaders(std::make_shared<const extract::ExeShaders>(extract::read_exe_shaders(fx::program())));
    none.set_awake(true);
    none.show(kWater);
    CHECK_FALSE(none.drawing());
}

// A grid draws them larger than the small ones: those asked for are painted as large as that.
CM_TEST(ui_exe_shaders, a_grids_pictures_are_painted_as_large_as_they_are_drawn) {
    Painter fake;
    fake.as_asked = true;
    ExeShaderPictures p(fake.paint());
    p.set_shaders(std::make_shared<const extract::ExeShaders>(extract::read_exe_shaders(fx::program())));
    p.set_awake(true);
    p.set_side(54);   // 36 points at 150 %: the small one is large enough
    CHECK(p.small(kWater) == nullptr);
    CHECK(pump_until([&] { return p.small_count() == 1; }));
    CHECK_EQ(p.small(kWater)->size, ExeShaderPictures::kSmall);
    // A card of 110 points, at 100 % and at 150 %.
    for (const int side : {110, 165}) {
        p.set_side(side);
        CHECK_EQ(p.fine_count(), size_t(0));             // those of the size before are gone
        CHECK_EQ(p.small(kWater)->size, ExeShaderPictures::kSmall);   // until the larger one is there
        CHECK(pump_until([&] { return p.fine_count() == 1; }));
        CHECK(p.small(kWater)->size >= side && p.small(kWater)->size < side + 32);
        const size_t asked = fake.count();
        p.set_side(side + 1);                            // a window made a little larger asks for nothing
        CHECK(p.small(kWater)->size >= side + 1);
        CHECK_EQ(fake.count(), asked);
    }
    // One that was never there comes once, large, and is the small one too.
    const size_t asked = fake.count();
    CHECK(p.small(kVertex) == nullptr);
    CHECK(pump_until([&] { return p.small_count() == 2; }));
    CHECK_EQ(fake.count(), asked + 1);
    p.set_side(36);
    CHECK_EQ(p.small(kVertex)->size, ExeShaderPictures::kSmall);
    CHECK_EQ(p.small(kVertex)->rgba.size(), size_t(ExeShaderPictures::kSmall) * ExeShaderPictures::kSmall * 4);
    CHECK_EQ(fake.count(), asked + 1);
}

// Only the last large ones are kept.
CM_TEST(ui_exe_shaders, the_large_ones_of_a_grid_have_a_limit) {
    Painter fake;
    fake.as_asked = true;
    auto all = std::make_shared<extract::ExeShaders>();
    all->shaders.resize(60);
    ExeShaderPictures p(fake.paint());
    p.set_shaders(all);
    p.set_awake(true);
    p.set_side(512);
    const size_t most = ExeShaderPictures::kFineBytes / (512 * 512 * 4);
    CHECK(most < 60);
    for (uint32_t i = 0; i < 60; ++i) {
        p.small(i);
        if (i) p.small(0);   // on show all the time
        CHECK(pump_until([&] { return p.small_count() == i + 1; }));
        CHECK(p.fine_count() <= most);
    }
    CHECK_EQ(p.fine_count(), most);
    CHECK_EQ(p.small(0)->size, 512);
    CHECK_EQ(p.small(59)->size, 512);
    CHECK_EQ(p.small(1)->size, ExeShaderPictures::kSmall);   // and asked for again
}

CM_TEST(ui_exe_shaders, the_picked_ones_picture_takes_a_shape_a_view_and_a_clock) {
    Painter fake;
    fake.moves = true;
    ExeShaderPictures p(fake.paint());
    p.set_shaders(std::make_shared<const extract::ExeShaders>(extract::read_exe_shaders(fx::program())));
    p.set_awake(true);
    p.show(kWater);
    CHECK(p.shapes().empty());
    CHECK(pump_until([&] { return !p.drawing(); }));
    CHECK_EQ(p.shapes().size(), size_t(6));          // the whole screen too: no partner
    p.pick_shape(render::StandInShape::Box);
    CHECK(pump_until([&] { return p.picture().shape == render::StandInShape::Box; }));
    p.pick_view("Alpha");
    CHECK(pump_until([&] { return p.picture().view == "Alpha"; }));
    p.tick(3.5);
    CHECK(pump_until([&] { return fake.last().seconds == 3.5; }));
    CHECK(fake.last().shape == render::StandInShape::Box);
    CHECK_EQ(fake.last().view, std::string("Alpha"));
    pump(20);
    // Hidden: the clock stands still.
    p.set_awake(false);
    const size_t before = fake.count();
    p.tick(4);
    pump(60);
    CHECK_EQ(fake.count(), before);
    p.set_awake(true);
    // Another shader starts with its best shape again.
    p.show(kVertex);
    CHECK(p.drawing());
    CHECK(pump_until([&] { return !p.drawing(); }));
    CHECK(fake.last().shape == render::StandInShape::Best);
    CHECK_EQ(p.shapes().size(), size_t(5));

    const Scratch s;
    std::string why;
    CHECK(p.save(s.root / "p.png", why));
    CHECK(read_file(s.root / "p.png").size() > 40);
    p.show(-1);
    CHECK_FALSE(p.save(s.root / "none.png", why));
}

// Asking for the next step at once, always, still lets the list have its pictures.
CM_TEST(ui_exe_shaders, a_moving_picture_leaves_time_for_the_small_ones) {
    Painter fake;
    fake.moves = true;
    ExeShaderPictures p(fake.paint());
    p.set_shaders(std::make_shared<const extract::ExeShaders>(extract::read_exe_shaders(fx::program())));
    p.show(kWater);
    double clock = 1;
    p.on_picture = [&] { p.tick(clock += 1); };
    p.on_small = [&](uint32_t) { p.tick(clock += 1); };
    p.set_order({kVertex, kWater, kRenamed, kCompute});
    p.set_awake(true);
    CHECK(pump_until([&] { return p.small_count() == 4; }, 3000));
    const size_t before = fake.count();
    CHECK(pump_until([&] { return fake.count() > before + 5; }, 3000));   // and it goes on moving
}

CM_TEST(ui_exe_shaders, the_partner_is_one_click_away) {
    const Scratch s;
    Painter fake;
    fake.partner = kVertex;
    App app;
    app.program = s.file("Game.exe", fx::program());
    ExeShaderTool::Host h = app.host();
    h.paint = fake.paint();
    ExeShaderTool t(std::move(h));
    t.start();
    CHECK(settled(t));
    t.pictures().set_awake(true);
    CHECK_EQ(t.shader_at(1), int(kWater));
    CHECK_EQ(t.shader_at(9), -1);
    t.pick_tab(1);
    t.search("wtr");
    CHECK_EQ(t.row_of(kWater), 0);
    CHECK_EQ(t.row_of(kVertex), -1);
    t.pick(0);
    t.pick_partner();                                // not known yet
    CHECK_EQ(t.picked().shader, int(kWater));
    CHECK(pump_until([&] { return !t.pictures().drawing(); }));
    t.save_picture(s.root / "look.png");
    CHECK_EQ(t.status(), std::string("Saved look.png."));
    t.pick_partner();
    CHECK_EQ(t.picked().shader, int(kVertex));       // listed again, without the search
    CHECK_EQ(t.tab(), kExeAll);
    CHECK_EQ(t.typed(), std::string());
    CHECK_EQ(t.picked_row(), t.row_of(kVertex));
    t.pick_tab(kExePictures);
    CHECK_EQ(t.shader_at(0), -1);
    CHECK_EQ(t.row_of(kVertex), -1);
}

CM_TEST(ui_exe_shaders, a_pass_gives_a_use_where_the_names_do_not) {
    const Scratch s;
    App app;
    fx::Bytes f = {'M', 'Z', 0x90, 0};
    fx::junk(f, 40);
    fx::add(f, material_fixture::amat());
    fx::junk(f, 9);
    app.program = s.file("Game.exe", f);
    ExeShaderTool::Host h = app.host();
    h.packfile = [] { return std::make_shared<const nlohmann::json>(material_fixture::material_template()); };
    ExeShaderTool t(std::move(h));
    t.start();
    CHECK(settled(t));
    t.pick_tab(1);
    CHECK_EQ(t.row_count(), size_t(1));
    CHECK(has(t.row(0).use, "Mixing colors"));
    t.pick(0);
    CHECK(has(t.picked().use, "Likely use: "));
    CHECK(has(t.picked().why, "From the names in the game's own shader files: "));
    CHECK_EQ(t.picked().passes, std::string("Passes in the game's own shader files: base, blend."));
}
