/// @file
/// @brief What comes back from an add-on is untrusted: texts, tables, pictures and .glb files, good and bad.

#include "addon_fixture.h"
#include "test_framework.h"

#include "castlemist/addon/answer.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstring>
#include <functional>

namespace addon = castlemist::addon;
using castlemist::test::AddonFolder;
using nlohmann::json;

namespace {

std::vector<uint8_t> bytes(const std::string& s) { return {s.begin(), s.end()}; }

// A red dot, 1 x 1.
const std::string kPng = [] {
    static const unsigned char raw[] = {
        0x89, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 13, 'I', 'H', 'D', 'R', 0, 0, 0, 1, 0, 0, 0, 1, 8, 2, 0, 0, 0, 0x90, 0x77, 0x53, 0xDE,
        0, 0, 0, 12, 'I', 'D', 'A', 'T', 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0, 0, 3, 1, 1, 0, 0xC9, 0xFE, 0x92, 0xEF,
        0, 0, 0, 0, 'I', 'E', 'N', 'D', 0xAE, 0x42, 0x60, 0x82};
    return std::string(reinterpret_cast<const char*>(raw), sizeof raw);
}();

template <class T>
void put(std::string& s, T v) { s.append(reinterpret_cast<const char*>(&v), sizeof v); }

/// One triangle with a picture on it, moved by its node.
struct Glb {
    json j;
    std::string bin;
    Glb() {
        for (const float f : {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f}) put(bin, f);   // points at 0
        for (const float f : {0.f, 0.f, 1.f, 0.f, 0.f, 1.f}) put(bin, f);                  // uv at 36
        for (const uint16_t i : {0, 1, 2, 0}) put(bin, i);                                 // indices at 60, padded
        bin += kPng;                                                                       // at 68
        j = json::parse(R"({"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}],
            "nodes": [{"children": [1], "translation": [10, 0, 0]}, {"mesh": 0, "scale": [2, 2, 2], "name": "Node"}],
            "meshes": [{"name": "Tri", "primitives": [{"attributes": {"POSITION": 0, "TEXCOORD_0": 1}, "indices": 2, "material": 0}]}],
            "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"},
                          {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC2"},
                          {"bufferView": 2, "componentType": 5123, "count": 3, "type": "SCALAR"}],
            "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 36}, {"buffer": 0, "byteOffset": 36, "byteLength": 24},
                            {"buffer": 0, "byteOffset": 60, "byteLength": 6}, {"buffer": 0, "byteOffset": 68, "byteLength": 0}],
            "materials": [{"pbrMetallicRoughness": {"baseColorFactor": [1, 0.5, 0.25, 1], "baseColorTexture": {"index": 0}}}],
            "textures": [{"source": 0}], "images": [{"bufferView": 3, "mimeType": "image/png"}]})");
        j["bufferViews"][3]["byteLength"] = kPng.size();
        j["buffers"] = json::array({json{{"byteLength", bin.size()}}});
    }
    std::vector<uint8_t> file() const {
        std::string text = j.dump(), data = bin, out;
        text.resize((text.size() + 3) / 4 * 4, ' ');
        data.resize((data.size() + 3) / 4 * 4, '\0');
        put(out, 0x46546C67u), put(out, 2u), put(out, static_cast<uint32_t>(12 + 8 + text.size() + 8 + data.size()));
        put(out, static_cast<uint32_t>(text.size())), put(out, 0x4E4F534Au);
        out += text;
        put(out, static_cast<uint32_t>(data.size())), put(out, 0x004E4942u);
        out += data;
        return bytes(out);
    }
    /// Why it is refused; "" when it reads.
    std::string why() const {
        std::string error;
        const auto m = addon::read_glb(file(), error);
        CHECK_EQ(m.has_value(), error.empty());
        return error;
    }
};

} // namespace

CM_TEST(addon_answer, text_is_made_plain) {
    CHECK_EQ(addon::clean_text("\xEF\xBB\xBF" "a\r\nb\rc\n"), std::string("a\nb\nc\n"));
    CHECK_EQ(addon::clean_text(std::string("a\0\x1b[31mb\x7f\tc", 11)), std::string("a[31mb\tc"));
    CHECK_EQ(addon::clean_text("gr\xC3\xB6\xC3\x9F" "e"), std::string("größe"));
    CHECK_EQ(addon::clean_text("\xFF\xC3"), std::string("\xEF\xBF\xBD\xEF\xBF\xBD"));
    CHECK_EQ(addon::clean_text("\xED\xA0\x80").size(), size_t(9));   // half of a pair is no character
}

CM_TEST(addon_answer, csv_with_quotes_and_line_ends) {
    const addon::Table t = addon::read_csv("name,\"what, it is\"\r\n\"a \"\"b\"\"\",\"two\nlines\"\r\n\r\nshort\r\n1,2,3\r\nlast,one");
    CHECK_EQ(t.columns.size(), size_t(2));
    CHECK_EQ(t.columns[1], std::string("what, it is"));
    CHECK_EQ(t.rows.size(), size_t(4));
    CHECK_EQ(t.rows[0][0], std::string("a \"b\""));
    CHECK_EQ(t.rows[0][1], std::string("two lines"));
    CHECK_EQ(t.rows[1].size(), size_t(2));   // every row is as long as the first
    CHECK_EQ(t.rows[3][1], std::string("one"));
    CHECK(t.cut);   // the third cell of 1,2,3
    CHECK(addon::read_csv("").columns.empty());
    CHECK_EQ(addon::read_csv("\"never closed").columns.size(), size_t(1));
}

CM_TEST(addon_answer, a_table_has_limits) {
    std::string many = "n\n";
    for (size_t i = 0; i < addon::kRowsMost + 5; ++i) many += "1\n";
    addon::Table t = addon::read_csv(many);
    CHECK_EQ(t.rows.size(), addon::kRowsMost);
    CHECK(t.cut);
    t = addon::read_csv(std::string(500, ',') + "\n" + std::string(5000, 'x'));
    CHECK_EQ(t.columns.size(), addon::kColumnsMost);
    CHECK_EQ(t.rows.at(0).at(0).size(), addon::kCellMost);
}

CM_TEST(addon_answer, json_tables_of_both_kinds) {
    std::string why;
    auto t = addon::read_json_table(R"({"columns": ["a", "b"], "rows": [[1, true], ["x", null], [{"deep": 1}, [2]]]})", why);
    CHECK(t.has_value());
    CHECK_EQ(t->rows[0][1], std::string("true"));
    CHECK_EQ(t->rows[1][1], std::string());
    CHECK_EQ(t->rows[2][0], std::string("{...}"));
    t = addon::read_json_table(R"([{"b": 1}, {"a": 2.5, "b": 3}])", why);
    CHECK(t.has_value());
    CHECK_EQ(t->columns.size(), size_t(2));
    CHECK_EQ(t->columns[0], std::string("b"));
    CHECK_EQ(t->rows[1][1], std::string("2.5"));
    for (const std::string bad : {std::string("5"), std::string("[1]"), std::string(R"({"rows": [[1]]})"), std::string(R"({"columns": ["a"], "rows": [5]})"),
                                  std::string(100000, '['), std::string()}) {
        why.clear();
        CHECK_FALSE(addon::read_json_table(bad, why).has_value());
        CHECK_FALSE(why.empty());
    }
}

CM_TEST(addon_answer, only_a_real_png_of_a_fair_size) {
    std::string why;
    const auto p = addon::read_png(bytes(kPng), why);
    CHECK(p.has_value());
    CHECK_EQ(p->width, 1u);
    CHECK_EQ(int(p->rgba.at(0)), 255);
    CHECK_FALSE(addon::read_png(bytes("GIF89a and more bytes than a header needs"), why).has_value());
    CHECK_FALSE(addon::read_png({}, why).has_value());
    CHECK_FALSE(addon::read_png(bytes(kPng.substr(0, 40)), why).has_value());
    std::string huge = kPng;
    huge[18] = '\x7F';   // half a million dots wide
    CHECK_FALSE(addon::read_png(bytes(huge), why).has_value());
}

CM_TEST(addon_answer, a_model_with_its_nodes_and_picture) {
    std::string why;
    const auto m = addon::read_glb(Glb().file(), why);
    CHECK_EQ(why, std::string());
    CHECK(m.has_value());
    CHECK_EQ(m->meshes.size(), size_t(1));
    const auto& mesh = m->meshes[0];
    CHECK_EQ(mesh.name, std::string("Tri"));
    CHECK_EQ(mesh.points.size(), size_t(3));
    CHECK_NEAR(mesh.points[1].at[0], 12.0, 1e-6);   // 1 * 2 + 10
    CHECK_NEAR(mesh.points[2].at[1], 2.0, 1e-6);
    CHECK_NEAR(mesh.points[0].normal[2], 1.0, 1e-6);   // made from the triangle
    CHECK_NEAR(m->materials.at(0).colour[1], 0.5, 1e-6);
    CHECK_EQ(m->materials[0].picture, 0);
    CHECK_EQ(m->pictures.at(0).width, 1u);

    // Mirrored by its node: the triangle and its normal still face the same way as each other.
    Glb mirror;
    mirror.j["nodes"][1]["scale"] = {-1, 1, 1};
    const auto turned = addon::read_glb(mirror.file(), why);
    CHECK(turned.has_value());
    CHECK_EQ(turned->meshes[0].indices[1], 2u);
    CHECK_NEAR(turned->meshes[0].points[0].normal[2], 1.0, 1e-6);
}

CM_TEST(addon_answer, a_bad_model_is_refused) {
    std::string why;
    CHECK_FALSE(addon::read_glb({}, why).has_value());
    CHECK_FALSE(addon::read_glb(bytes(std::string(100, 'x')), why).has_value());
    CHECK_EQ(Glb().why(), std::string());
    const auto refused = [](const std::function<void(json&)>& change) {
        Glb g;
        change(g.j);
        return !g.why().empty();
    };
    CHECK(refused([](json& j) { j["accessors"][0]["count"] = 4; }));                       // one point past the end
    CHECK(refused([](json& j) { j["accessors"][0]["count"] = 0xFFFFFFFFFFFFFFFFull; }));
    CHECK(refused([](json& j) { j["accessors"][0]["count"] = -1; }));
    CHECK(refused([](json& j) { j["accessors"][0]["byteOffset"] = 0xFFFFFFFFFFFFFFF0ull; }));
    CHECK(refused([](json& j) { j["accessors"][0]["bufferView"] = 9; }));
    CHECK(refused([](json& j) { j["accessors"][0]["type"] = "VEC2"; }));
    CHECK(refused([](json& j) { j["bufferViews"][0]["byteOffset"] = 0xFFFFFFFFFFFFFFFFull; }));
    CHECK(refused([](json& j) { j["bufferViews"][0]["byteLength"] = 1000000; }));
    CHECK(refused([](json& j) { j["bufferViews"][0]["byteStride"] = 4; }));                // narrower than a point
    CHECK(refused([](json& j) { j["bufferViews"][0]["buffer"] = 1; }));
    CHECK(refused([](json& j) { j["accessors"][2]["bufferView"] = 1, j["accessors"][2]["byteOffset"] = 8; }));                  // the uvs' bytes as indices: past the points
    CHECK(refused([](json& j) { j["nodes"][1]["children"] = {0}; }));                      // a circle
    CHECK(refused([](json& j) { j["nodes"][0]["children"] = {77}; }));
    CHECK(refused([](json& j) { j["nodes"][0]["translation"] = {1e30, 0, 0}; }));
    CHECK(refused([](json& j) { j["nodes"][0]["translation"] = {1, 2}; }));
    CHECK(refused([](json& j) { j["extensionsRequired"] = {"KHR_draco_mesh_compression"}; }));
    CHECK(refused([](json& j) { j["meshes"][0]["primitives"][0]["mode"] = 0; }));          // points only: no triangles
    // Its picture lies elsewhere: it is not fetched, the model shows without it.
    Glb g;
    g.j["images"][0] = {{"uri", "https://example.com/a.png"}};
    const auto m = addon::read_glb(g.file(), why);
    CHECK(m.has_value() && m->pictures.at(0).rgba.empty() && m->materials.at(0).picture == -1);
}

CM_TEST(addon_answer, no_byte_of_a_model_can_break_the_reader) {
    // Every byte of the file changed, and every length of it: an answer or a refusal, never a crash.
    const std::vector<uint8_t> good = Glb().file();
    std::string why;
    size_t read = 0;
    for (size_t i = 0; i < good.size(); ++i)
        for (const uint8_t v : {uint8_t(0), uint8_t(0xFF), uint8_t('9'), uint8_t(good[i] ^ 0x10)}) {
            std::vector<uint8_t> one = good;
            one[i] = v;
            const auto m = addon::read_glb(one, why);
            if (!m) continue;
            ++read;
            for (const auto& mesh : m->meshes)
                for (const uint32_t k : mesh.indices) CHECK(k < mesh.points.size());
        }
    CHECK(read > 100);
    for (size_t n = 0; n < good.size(); n += 3) addon::read_glb({good.begin(), good.begin() + static_cast<std::ptrdiff_t>(n)}, why);
}

CM_TEST(addon_answer, a_folder_is_read_by_name) {
    const AddonFolder f;
    f.write("b.MD", "# Title\n![x](C:/private.png)");
    f.write("a.csv", "x\n1");
    f.write("c.png", "not a picture");
    f.write("d.exe", "MZ");
    f.write("sub/e.txt", "not read");
    const addon::Answer a = addon::read_answer(f.dir);
    CHECK_EQ(a.parts.size(), size_t(2));
    CHECK_EQ(a.parts[0].name, std::string("a.csv"));
    CHECK_EQ(a.parts[1].text, std::string("# Title\n![x](C:/private.png)"));   // words, no picture
    CHECK_EQ(a.notes.size(), size_t(3));
    for (int i = 0; i < 40; ++i) f.write("t" + std::to_string(i) + ".txt", "x");
    CHECK_EQ(addon::read_answer(f.dir).parts.size(), addon::kPartsMost);
    CHECK(addon::read_answer(f.dir / "never there").parts.empty());
}
