/// @file
/// @brief Real models whose far copies an export leaves out (castlemist/exportgltf/far_copies.h),
///        and the command line's way to keep them. Skips without GW2_TEST_DAT.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/exportgltf/far_copies.h"
#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/extract/entry_extractor.h"

#include <nlohmann/json.hpp>

#include <process.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace eg = castlemist::exportgltf;

namespace {

Gw2Dat& far_dat() {
    static Gw2Dat dat;
    static int state = 0;
    if (state == 0) {
        state = 2;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            try {
                load_dat_file(dat, path);
                if (!dat.mft_data_list.empty()) state = 1;
            } catch (const std::exception&) {
            }
        }
    }
    if (state != 1) SKIP_NO_DATA("set GW2_TEST_DAT to a Gw2.dat");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    return dat;
}

nlohmann::json doc_of(const ModelPreview& m) {
    std::vector<uint8_t> bytes;
    eg::GltfExportOptions o;
    o.glbBytes = &bytes;
    if (!eg::export_model_gltf(m, "never_written.glb", o).ok || bytes.size() < 20) return nlohmann::json::object();
    uint32_t n = 0;
    std::memcpy(&n, bytes.data() + 12, 4);
    return nlohmann::json::parse(bytes.begin() + 20, bytes.begin() + 20 + n);
}

/// Pictures of @p j that no material of it names, by glTF slot or by the file id in its extras.
size_t pictures_without_user(const nlohmann::json& j) {
    std::string used = " ";
    std::vector<const nlohmann::json*> open{&j["materials"]};
    while (!open.empty()) {
        const nlohmann::json& v = *open.back();
        open.pop_back();
        if (!v.is_structured()) continue;
        for (const auto& [key, c] : v.items()) {
            if (key.ends_with("Texture") && c.is_object() && c.contains("index"))
                used += std::to_string(j["textures"][c["index"].get<size_t>()]["source"].get<size_t>()) + " ";
            if (key.ends_with("_fileId"))
                for (size_t i = 0; i < j["images"].size(); ++i)
                    if (j["images"][i].value("name", "") == c.dump()) used += std::to_string(i) + " ";
            open.push_back(&c);
        }
    }
    size_t n = 0;
    for (size_t i = 0; i < (j.contains("images") ? j["images"].size() : 0); ++i)
        n += used.find(" " + std::to_string(i) + " ") == std::string::npos;
    return n;
}

} // namespace

CM_TEST(far_copies_dat, real_models_lose_their_far_copies_only) {
    Gw2Dat& dat = far_dat();
    // A chimney known by its name, a prop the file marks whose copy has a picture of its own, a
    // model of far copies alone, and a door without any.
    const struct { uint32_t file; size_t out; } models[] = {{81039, 1}, {908978, 1}, {3135444, 0}, {499261, 0}};
    for (const auto& want : models) {
        const auto whole = load_model_by_fileid(dat, want.file);
        CHECK(whole != nullptr);
        if (!whole) continue;
        ModelPreview cut = *whole;
        const eg::FarCopiesOut out = eg::leave_out_far_copies(cut);
        CHECK_EQ(out.meshes, want.out);
        const nlohmann::json a = doc_of(*whole), b = doc_of(cut);
        CHECK_EQ(a["meshes"].size() - b["meshes"].size(), want.out);
        CHECK(!b["meshes"].empty());
        CHECK_EQ(pictures_without_user(b), size_t(0));
        if (!want.out) CHECK(a == b);
    }
}

#ifdef CM_GW2DAT_CLI
CM_TEST(far_copies_dat, the_command_line_leaves_them_out_and_can_keep_them) {
    Gw2Dat& dat = far_dat();
    const char* tpl = std::getenv("GW2_TEST_TEMPLATE");
    if (!tpl || !*tpl) SKIP_NO_DATA("set GW2_TEST_TEMPLATE");
    const fs::path dir = fs::temp_directory_path() / ("cm_far_" + std::to_string(_getpid()));
    fs::create_directories(dir);
    const auto run = [&](const std::string& more, const char* name) {
        const std::string obj = (dir / (std::string(name) + ".obj")).string(), glb = (dir / (std::string(name) + ".glb")).string();
        const std::string cmd = "\"\"" + std::string(CM_GW2DAT_CLI) + "\" model --dat \"" + dat.file_info.file_path +
                                "\" --file-id 81039 --template \"" + tpl + "\" --obj \"" + obj + "\" --glb \"" + glb + "\"" + more + " 2>NUL\"";
        std::string text;
        if (FILE* p = _popen(cmd.c_str(), "rb")) {
            char buf[4096];
            for (size_t n; (n = std::fread(buf, 1, sizeof buf, p)) > 0;) text.append(buf, n);
            CHECK_EQ(_pclose(p), 0);
        }
        const nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
        std::string objects;
        std::ifstream in(obj);
        for (std::string line; std::getline(in, line);)
            if (line.starts_with("o ")) objects += line.substr(2) + " ";
        return objects + (j.is_object() ? std::to_string(j.value("farCopiesLeftOut", 99)) : std::string("no JSON"));
    };
    CHECK_EQ(run("", "cut"), std::string("mesh0 1"));
    CHECK_EQ(run(" --keep-far-copies", "kept"), std::string("mesh0 mesh1 0"));
    CHECK(fs::file_size(dir / "cut.glb") < fs::file_size(dir / "kept.glb"));
    std::error_code ec;
    fs::remove_all(dir, ec);
}
#endif
