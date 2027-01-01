/// @file
/// @brief The map exports of a piece of a map (world/map_piece.h): nothing of what lies outside is in the files.

#include "test_framework.h"

#include "castlemist/exportgltf/world_export.h"
#include "castlemist/exportgltf/world_folder.h"
#include "castlemist/exportgltf/world_splats.h"
#include "castlemist/world/map_piece.h"
#include "castlemist/world/terrain.h"

#include "long_path.h"
#include "world_export_synthetic.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>

#include <nlohmann/json.hpp>
#include <stb_image.h>

namespace {

namespace fs = std::filesystem;
namespace cw = castlemist::world;
namespace tw = castlemist::test_world;
using namespace castlemist::exportgltf;
using nlohmann::json;

fs::path fresh_dir(const char* label) {
    const fs::path dir = fs::temp_directory_path() / (std::string("cm_world_piece_") + label);
    std::error_code ec;
    remove_tree(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

std::vector<uint8_t> file_bytes(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

json read_json(const fs::path& p) {
    const std::vector<uint8_t> b = file_bytes(p);
    return json::parse(b.begin(), b.end(), nullptr, false);
}

/// Calls @p see with each point (map space) of the meshes under the node named @p part and its own name.
void points_of(const fs::path& glb, const std::string& part, const std::function<void(const std::string&, float, float, float)>& see) {
    const std::vector<uint8_t> b = file_bytes(glb);
    if (b.size() < 28) return;
    uint32_t len = 0;
    std::memcpy(&len, &b[12], 4);
    const json g = json::parse(b.begin() + 20, b.begin() + 20 + len);
    const uint8_t* bin = &b[20 + len + 8];
    const auto walk = [&](const auto& self, size_t node, float x, float y, float z, bool in) -> void {
        const json& n = g["nodes"][node];
        const std::string name = n.value("name", std::string());
        in = in || name.rfind(part, 0) == 0;
        if (n.contains("translation")) {
            x += n["translation"][0].get<float>(); y += n["translation"][1].get<float>(); z += n["translation"][2].get<float>();
        }
        if (in && n.contains("mesh"))
            for (const json& prim : g["meshes"][n["mesh"].get<size_t>()]["primitives"]) {
                const json& a = g["accessors"][prim["attributes"]["POSITION"].get<size_t>()];
                const uint8_t* at = bin + g["bufferViews"][a["bufferView"].get<size_t>()].value("byteOffset", size_t(0)) + a.value("byteOffset", size_t(0));
                for (size_t i = 0; i < a["count"].get<size_t>(); ++i) {
                    float p[3];
                    std::memcpy(p, at + i * 12, 12);
                    see(name, p[0] + x, p[1] + y, p[2] + z);
                }
            }
        if (n.contains("children"))
            for (const json& c : n["children"]) self(self, c.get<size_t>(), x, y, z, in);
    };
    for (const json& r : g["scenes"][0]["nodes"]) walk(walk, r.get<size_t>(), 0, 0, 0, false);
}

WorldFolderOptions small_opts() {
    WorldFolderOptions o;
    o.threads = 2;
    o.texelsPerChunk = 32;
    o.waterTexelsPerChunk = 32;
    return o;
}

/// 2000 x 1700 units on the corner where the four chunks meet: one prop (the skinned 102) and one plant (103) are in.
constexpr cw::PieceRect kPiece = {-12250.f, 34100.f, -10250.f, 37050.f};

} // namespace

CM_TEST(world_piece, the_folder_holds_only_the_piece) {
    cw::WorldScene s = tw::synthetic_world();
    const cw::PieceRect r = {-12250.f, 34100.f, -9900.f, 37050.f};
    const cw::PieceCounts n = cw::count_piece(s, r);
    CHECK_EQ(n.props, size_t(1));
    CHECK_EQ(n.plants, size_t(1));
    CHECK(cw::cut_to_piece(s, r, true).ok);
    const float mx = s.piece->shift[0], my = s.piece->shift[1];
    CHECK_EQ(mx, -11075.f);
    tw::SyntheticModelSource src;
    const fs::path dir = fresh_dir("folder");
    const WorldFolderReport rep = export_world_folder(s, src, nullptr, dir.string(), small_opts());
    CHECK(rep.ok);
    CHECK_EQ(rep.propsWritten, size_t(1));

    const json man = read_json(dir / "manifest.json");
    CHECK(man["piece"]["rect"] == json({-12250.f, 34100.f, -9900.f, 37050.f}));
    CHECK(man["piece"]["moved"] == json({mx, my}));
    CHECK(man["piece"]["sizeMetres"] == json({59.69, 74.93}));
    CHECK_EQ(man["piece"]["mapBounds"][0].get<float>(), tw::kSynX0);
    CHECK_EQ(man["models"].size(), size_t(2));   // 101 stands only outside
    for (const json& m : man["models"]) CHECK(m["fileId"].get<int>() != 101);

    // The ground, the water and the wall end at the edge of the piece, and reach it.
    float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
    size_t seen[3] = {0, 0, 0};
    for (const json& c : man["cells"])
        for (const char* part : {"Terrain", "Water", "Collider"})
            points_of(dir / c["glb"].get<std::string>(), part, [&](const std::string& name, float x, float y, float) {
                CHECK(x >= s.bounds[0] - 0.01f && x <= s.bounds[2] + 0.01f);
                CHECK(y >= s.bounds[1] - 0.01f && y <= s.bounds[3] + 0.01f);
                if (name == "Terrain") {
                    lo[0] = std::min(lo[0], x); hi[0] = std::max(hi[0], x);
                    lo[1] = std::min(lo[1], y); hi[1] = std::max(hi[1], y);
                }
                ++seen[name == "Terrain" ? 0 : name == "Water" ? 1 : 2];
            });
    CHECK(seen[0] > 0 && seen[1] > 0 && seen[2] > 0);
    CHECK_NEAR(lo[0], s.bounds[0], 0.01f);
    CHECK_NEAR(hi[0], s.bounds[2], 0.01f);
    CHECK_NEAR(lo[1], s.bounds[1], 0.01f);
    CHECK_NEAR(hi[1], s.bounds[3], 0.01f);

    // Where a file cannot be cut (Unity's Terrain), whole ground tiles are left out.
    size_t open = 0;
    for (const cw::TerrainChunk& c : s.terrain.chunks)
        for (int j = 0; j < 32; ++j)
            for (int i = 0; i < 32; ++i) open += !cw::terrain_tile_is_hole(c, i, j);
    CHECK_EQ(open, n.tiles);

    if (std::system("python --version >NUL 2>&1") == 0) {
        const std::string cmd = std::string("python -I \"") + CM_SOURCE_DIR + "/tools/world/validate_manifest.py\" \"" + dir.string() + "\"";
        CHECK_EQ(std::system(cmd.c_str()), 0);
    } else {
        std::printf("    python not on PATH: validate_manifest.py not run\n");
    }
}

CM_TEST(world_piece, ground_pictures_hold_only_the_piece) {
    cw::WorldScene s = tw::synthetic_world();
    for (cw::TerrainChunk& c : s.terrain.chunks) {
        c.material.resolved = true;
        c.material.textureFileIds = {7};
        c.material.normalFileIds = {0};
        c.material.pickerSolid[3] = 255;
    }
    // Only the north-west chunk's south-east corner.
    CHECK(cw::cut_to_piece(s, {-13200.f, 37000.f, -12400.f, 37800.f}, false).ok);
    CHECK_EQ(s.terrain.chunks.size(), size_t(1));
    tw::SyntheticModelSource src;
    const fs::path dir = fresh_dir("splats");
    TerrainSplatOptions o;
    o.texelsPerChunk = 32;
    o.tileChunks = 1;
    const TerrainSplatReport rep = export_terrain_splats(s, src, dir.string(), o);
    CHECK(rep.ok);
    const json j = read_json(dir / "layers.json");
    CHECK(j["piece"]["moved"] == json({0.f, 0.f}));
    int w = 0, h = 0, ch = 0;
    std::ifstream in(dir / j["tiles"][0]["weights"][0]["file"].get<std::string>(), std::ios::binary);
    const std::string png((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    uint8_t* px = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(png.data()), int(png.size()), &w, &h, &ch, 1);
    CHECK(px != nullptr);
    if (!px) return;
    size_t painted = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            if (!px[y * w + x]) continue;
            ++painted;
            const float mx = tw::kSynX0 + (x + 0.5f) * 96, my = tw::kSynY1 - tw::kSynChunk + (y + 0.5f) * 96;   // row 0 is the south edge
            CHECK(mx > -13200.f - 200 && mx < -12400.f + 200 && my > 37000.f - 200 && my < 37800.f + 200);
        }
    stbi_image_free(px);
    CHECK(painted >= 81 && painted <= 169);
}

CM_TEST(world_piece, one_file_holds_only_the_piece) {
    cw::WorldScene s = tw::synthetic_world();
    CHECK(cw::cut_to_piece(s, kPiece, true).ok);
    std::vector<std::shared_ptr<ModelPreview>> models(s.models.size());
    const fs::path dir = fresh_dir("glb");
    WorldExportOptions o;
    o.collision = true;
    const WorldExportReport rep = export_world_gltf(s, models, (dir / "map.glb").string(), o);
    CHECK(rep.ok);
    size_t seen = 0;
    float west = 1e9f;
    points_of(dir / "map.glb", "Terrain", [&](const std::string&, float x, float y, float) {
        ++seen;
        west = std::min(west, x);
        CHECK(x >= -1000.01f && x <= 1000.01f && y >= -1475.01f && y <= 1475.01f);
    });
    CHECK(seen > 0);
    CHECK_NEAR(west, -1000.f, 0.01f);
    const std::vector<uint8_t> b = file_bytes(dir / "map.glb");
    const std::string text(b.begin(), b.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(b.size(), 200000)));
    CHECK(text.find("\"moved\":[-11250.0,35575.0]") != std::string::npos);
}

CM_TEST(world_piece, a_whole_map_says_nothing_of_pieces) {
    const cw::WorldScene s = tw::synthetic_world();
    tw::SyntheticModelSource src;
    const fs::path dir = fresh_dir("whole");
    CHECK(export_world_folder(s, src, nullptr, dir.string(), small_opts()).ok);
    CHECK_FALSE(read_json(dir / "manifest.json").contains("piece"));
}
