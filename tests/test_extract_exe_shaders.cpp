/// @file
/// @brief The shaders inside the game's program (castlemist/extract/exe_shaders.h) over a
///        made-up program file: found by their form, each once, and saved.

#include "test_framework.h"

#include "exe_shader_fixture.h"

#include "castlemist/extract/exe_shaders.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace {
namespace fs = std::filesystem;
namespace fx = exe_fixture;
using namespace castlemist::extract;

struct Scratch {
    fs::path root = fs::current_path() / ("cm_exe_shaders_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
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

AmatViewUniform named(const char* name) {
    AmatViewUniform u;
    u.name = name;
    u.type = 2;
    return u;
}

} // namespace

CM_TEST(exe_shaders, a_program_gives_each_shader_once) {
    const ExeShaders r = read_exe_shaders(fx::program());
    CHECK(r.ok());
    CHECK_EQ(r.found, size_t(6));
    CHECK_EQ(r.other, size_t(1));
    CHECK_EQ(r.materials, size_t(1));
    CHECK_EQ(r.shaders.size(), size_t(4));
    if (r.shaders.size() != 4) return;

    const ExeShader& vertex = r.shaders[0];
    CHECK(vertex.kind == ExeShaderKind::Vertex);
    CHECK_EQ(vertex.places.size(), size_t(1));
    CHECK_EQ(vertex.in_materials, size_t(1));
    CHECK_EQ(vertex.view.uniforms.size(), size_t(5));
    CHECK_EQ(vertex.view.inputs.size(), size_t(5));

    const ExeShader& water = r.shaders[1];
    CHECK(water.kind == ExeShaderKind::Pixel);
    CHECK_EQ(water.places.size(), size_t(3));      // the one in the material has other hashes
    CHECK_EQ(water.in_materials, size_t(1));
    CHECK(water.view.container_proven);
    CHECK_EQ(water.view.instructions, 12);
    CHECK_EQ(shader_uses_label(water.uses), std::string("Water, Reflections, Fog"));
    CHECK_EQ(water.id.size(), size_t(8));

    // The same code with other names is another shader, and its id says so.
    CHECK_EQ(r.shaders[2].id, water.id + "-2");
    CHECK(r.shaders[2].uses.empty());

    CHECK(r.shaders[3].kind == ExeShaderKind::Compute);
    CHECK_EQ(shader_uses_label(r.shaders[3].uses), std::string("Exposure"));
}

CM_TEST(exe_shaders, the_picture_comes_out_whole) {
    const ExeShaders r = read_exe_shaders(fx::program());
    CHECK_EQ(r.pictures.size(), size_t(1));
    if (r.pictures.empty()) return;
    CHECK_EQ(r.pictures[0].width, 2u);
    CHECK_EQ(r.pictures[0].height, 1u);
    CHECK(r.pictures[0].png == fx::png());
}

// Every place moves with an update: only the form counts.
CM_TEST(exe_shaders, other_places_in_the_file_read_the_same) {
    fx::Bytes moved(4099, 0xcc);
    fx::add(moved, fx::program());
    const ExeShaders a = read_exe_shaders(fx::program()), b = read_exe_shaders(moved);
    CHECK_EQ(a.shaders.size(), b.shaders.size());
    for (size_t i = 0; i < a.shaders.size() && i < b.shaders.size(); ++i) {
        CHECK_EQ(a.shaders[i].id, b.shaders[i].id);
        CHECK_EQ(a.shaders[i].places[0] + 4099, b.shaders[i].places[0]);
    }
}

CM_TEST(exe_shaders, a_file_without_shaders_says_so_in_one_sentence) {
    fx::Bytes plain;
    fx::junk(plain, 5000);
    CHECK_EQ(read_exe_shaders(plain).error, std::string("There are no shaders in this file."));
    CHECK_EQ(read_exe_shaders(fx::Bytes()).error, std::string("There are no shaders in this file."));
    const Scratch s;
    CHECK_EQ(read_exe_shaders(s.root / "none.exe").error, std::string("This file cannot be opened."));
    CHECK_EQ(read_exe_shaders(s.file("empty.exe", {})).error, std::string("There are no shaders in this file."));
}

// A blob cut anywhere is no shader, and reading it stays inside the file.
CM_TEST(exe_shaders, a_shader_cut_short_is_left_out) {
    const fx::Bytes whole = fx::water_blob();
    CHECK_EQ(find_shader_blobs(whole).shaders.size(), size_t(1));
    for (size_t n = 0; n < whole.size(); ++n) {
        const fx::Bytes cut(whole.begin(), whole.begin() + std::ptrdiff_t(n));
        const ShaderBlobs b = find_shader_blobs(cut);
        CHECK(b.shaders.empty() && b.other == 0);
    }
    const fx::Bytes png = fx::png();
    for (size_t n = 0; n < png.size(); ++n) CHECK(read_exe_shaders(fx::Bytes(png.begin(), png.begin() + std::ptrdiff_t(n))).pictures.empty());
}

CM_TEST(exe_shaders, a_material_with_the_same_shader_is_found) {
    const ExeShaders r = read_exe_shaders(fx::program());
    const ExeShaderMatcher matcher(r);
    // The third shader of this material is the program's water, built at another time.
    const auto hits = matcher.find(fx::material_around({material_fixture::pixel_blob(), fx::opengl_blob(), fx::rebuilt(fx::water_blob())}));
    CHECK_EQ(hits.size(), size_t(1));
    if (hits.size() == 1) {
        CHECK_EQ(hits[0].shader, 1u);
        CHECK_EQ(hits[0].number, 1);   // the one for OpenGL is none of the viewer's
    }
    // The same code under another name is not the very same shader.
    CHECK_FALSE(same_shader(fx::water_blob(), fx::renamed_blob()));
    fx::Bytes newer = fx::water_blob();
    newer[3] = 12;   // the blob's version, not the shader's
    CHECK(same_shader(fx::water_blob(), newer));
    CHECK(matcher.find(fx::material_around({material_fixture::pixel_blob()})).empty());
}

CM_TEST(exe_shaders, a_use_is_named_only_when_a_name_proves_it) {
    CHECK(shader_uses({named("ModelColor"), named("ss0"), named("ViewProjection")}).empty());
    const auto sky = shader_uses({named("ss0"), named("skypara"), named("sunDir"), named("skyparb")});
    CHECK_EQ(shader_uses_label(sky), std::string("Sky, Sunlight"));
    CHECK_EQ(sky[0].names.size(), size_t(2));
    CHECK_EQ(shader_uses_label(shader_uses({named("BlurParams")})), std::string("Blur"));
    CHECK_EQ(shader_uses_label(shader_uses({named("ssToneMapLUT")})), std::string("Tone mapping"));
    CHECK_EQ(shader_uses_label(shader_uses({named("WorldToShadowD")})), std::string("Shadows"));
    CHECK(shader_uses({named("Winding")}).empty());
}

CM_TEST(exe_shaders, a_search_looks_at_names_uses_inputs_and_kind) {
    const ExeShaders r = read_exe_shaders(fx::program());
    const auto hits = [&](const std::string& typed) {
        std::string out;
        for (size_t i = 0; i < r.shaders.size(); ++i)
            if (exe_shader_has(r.shaders[i], exe_shader_words(typed))) out += std::to_string(i);
        return out;
    };
    CHECK_EQ(hits(""), std::string("0123"));
    CHECK_EQ(hits("  water "), std::string("1"));
    CHECK_EQ(hits("SSREFLECT"), std::string("1"));
    CHECK_EQ(hits("pixel texcoord"), std::string("12"));
    CHECK_EQ(hits("tangent"), std::string("0"));
    CHECK_EQ(hits("compute exposure"), std::string("3"));
    CHECK_EQ(hits(r.shaders[1].id), std::string("12"));
}

CM_TEST(exe_shaders, saving_writes_the_code_the_text_and_a_table) {
    const Scratch s;
    const ExeShaders r = read_exe_shaders(fx::program());
    size_t steps = 0;
    const ExeShaderSave saved = save_exe_shaders(r, {1, 3}, true, s.root / "out", [&](size_t) { return ++steps, true; });
    CHECK_EQ(saved.error, std::string());
    CHECK_EQ(saved.shaders, size_t(2));
    CHECK_EQ(saved.pictures, size_t(1));
    CHECK_EQ(steps, size_t(2));
    const std::string name = "pixel_" + r.shaders[1].id;
    const fx::Bytes code = read_file(s.root / "out" / (name + ".dxbc"));
    CHECK(code == material_fixture::dxbc(true, 12, {{"TEXCOORD", 0, 0, 3}}, {{"SV_TARGET", 0, 0, 15}}));
    const fx::Bytes text = read_file(s.root / "out" / (name + ".txt"));
    const std::string t(text.begin(), text.end());
    CHECK(t.find("Likely use: Water, Reflections, Fog") != std::string::npos);
    CHECK(t.find("Textures: ssReflect") != std::string::npos);
    CHECK(t.find("ps_5_0") != std::string::npos);
    const fx::Bytes table = read_file(s.root / "out" / "shaders.txt");
    CHECK_EQ(std::ranges::count(table, uint8_t('\n')), std::ptrdiff_t(3));
    CHECK(read_file(s.root / "out" / "picture_1_2x1.png") == fx::png());

    const ExeShaderSave stopped = save_exe_shaders(r, {0, 1, 2}, false, s.root / "stopped", [](size_t done) { return done < 2; });
    CHECK_EQ(stopped.shaders, size_t(2));
    CHECK_FALSE(stopped.error.empty());
}

CM_TEST(exe_shaders, the_program_is_looked_for_beside_the_archive) {
    const Scratch s;
    CHECK(game_program_beside(s.root / "Gw2.dat").empty());
    CHECK(game_program_beside({}).empty());
    const fs::path exe = s.file("Gw2-64.exe", fx::program());
    CHECK(game_program_beside(s.root / "Gw2.dat") == exe);
    CHECK_EQ(read_exe_shaders(exe).found, size_t(6));
}

namespace {
// A program with the made-up material in it, which has a technique, two passes and two pairs.
fx::Bytes program_with_passes() {
    fx::Bytes f = {'M', 'Z', 0x90, 0};
    fx::junk(f, 40);
    fx::add(f, material_fixture::amat());
    fx::junk(f, 7);
    fx::add(f, fx::water_blob());
    fx::junk(f, 9);
    return f;
}
const ExeShader* first_of(const ExeShaders& all, ExeShaderKind kind) {
    for (const ExeShader& s : all.shaders)
        if (s.kind == kind) return &s;
    return nullptr;
}
} // namespace

CM_TEST(exe_shaders, the_programs_materials_give_passes_partners_and_names) {
    const auto tpl = material_fixture::material_template();
    const ExeShaders all = read_exe_shaders(program_with_passes(), &tpl);
    CHECK_EQ(all.shaders.size(), size_t(3));   // the vertex one is in the material twice
    CHECK_EQ(all.materials, size_t(1));
    const ExeShader* v = first_of(all, ExeShaderKind::Vertex);
    const ExeShader* p = first_of(all, ExeShaderKind::Pixel);
    CHECK(v && p);
    if (!v || !p) return;
    // Each different one once: both techniques have the same base.
    CHECK_EQ(p->passes.size(), size_t(3));
    size_t blend = 0;
    for (const ExeShaderPass& x : p->passes) {
        CHECK(x.partner >= 0 && &all.shaders[size_t(x.partner)] == v);
        CHECK_EQ(x.material, 0u);
        if (x.name != "blend") continue;
        ++blend;
        CHECK_EQ(x.render_state, material_fixture::kBlendState);
        CHECK_EQ(x.flags, 0x40u);
        CHECK_EQ(x.variant, 0);
    }
    CHECK_EQ(blend, size_t(1));
    for (const ExeShaderPass& x : v->passes) CHECK(x.partner >= 0 && &all.shaders[size_t(x.partner)] == p);
    CHECK_EQ(p->slots.size(), size_t(1));
    if (!p->slots.empty()) {
        CHECK_EQ(p->slots[0].name, std::string("diffuse"));
        CHECK_EQ(p->slots[0].engine, -1);
    }
    CHECK_EQ(exe_pass_names(*p), std::string("base, blend"));
    CHECK_EQ(exe_pass_names(*p, 1), std::string("base and 1 more"));
    // Its own names say nothing, so its passes do.
    CHECK(p->uses.empty());
    CHECK(exe_shader_use(*p).find("Mixing colors") != std::string::npos);
    CHECK(exe_shader_has(*p, exe_shader_words("blend")));
    CHECK(exe_shader_text(*p).find("a guess from the names of its passes") != std::string::npos);
    // The loose one is in no pass, and its own names come first.
    CHECK(all.shaders[2].passes.empty());
    CHECK_EQ(exe_shader_use(all.shaders[2]), std::string("Water, Reflections, Fog"));

    const ExeShaders without = read_exe_shaders(program_with_passes());
    CHECK_EQ(without.shaders.size(), size_t(3));
    for (const ExeShader& s : without.shaders) CHECK(s.passes.empty() && s.pass_uses.empty());
}

CM_TEST(exe_shaders, pass_and_texture_names_give_a_use) {
    const auto label = [](std::vector<std::string> passes, std::vector<std::string> textures) {
        std::vector<ExeShaderPass> p;
        for (auto& n : passes) p.push_back({n});
        std::vector<ExeShaderSlot> t;
        for (auto& n : textures) t.push_back({0, n, -1});
        return shader_uses_label(pass_uses(p, t));
    };
    CHECK_EQ(label({"depthshadow"}, {}), std::string("Shadows"));
    CHECK_EQ(label({"coloredgedet"}, {}), std::string("Edge finding"));
    CHECK(label({"base"}, {"wipecontrol"}).find("Wipe over a picture") != std::string::npos);
    CHECK_EQ(label({"nobody knows"}, {"diffuse"}), std::string());
    CHECK_EQ(label({}, {}), std::string());
}
