/// @file
/// @brief Files and folders named in any alphabet: opened, loaded and saved by the window layer.
///
/// This program has the UTF-8 manifest castlemist.exe has (tools/CMakeLists.txt), without
/// which no narrow path can spell the folder below on a Western Windows. A build without the
/// tools has no manifest for it: these tests are skipped there.

#include "test_framework.h"

#include "castlemist/core/text.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2dat.h"
#include "detail/app_state.h"

#include <windows.h>

#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace ui = castlemist::ui;
namespace fs = std::filesystem;

namespace {

struct AlphabetApp {
    std::unique_ptr<ui::AppState> state = std::make_unique<ui::AppState>();
    fs::path dir = fs::temp_directory_path() /
                   (L"cm_t102_\u30E2\u30C7\u30EB_\u00E9\u00DF\u0142_" + std::to_wstring(GetCurrentProcessId()));
    AlphabetApp() {
        fs::create_directories(dir);
        ui::bind_app_state(state.get());
    }
    ~AlphabetApp() {
        ui::set_save_picker({});
        ui::bind_app_state(nullptr);
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    void save_as(const wchar_t* name) {
        ui::set_save_picker([path = dir / name]() -> std::optional<std::wstring> { return path.wstring(); });
    }
};

std::string bytes_of(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

#define NEEDS_UTF8_PROGRAM() \
    if (GetACP() != CP_UTF8) SKIP("this program was built without the UTF-8 manifest")

} // namespace

CM_TEST(any_alphabet, the_app_and_this_program_name_files_in_utf8) {
    CHECK(bytes_of(fs::path(CM_SOURCE_DIR) / "src/app/castlemist.manifest").find(">UTF-8</activeCodePage>") !=
          std::string::npos);
    NEEDS_UTF8_PROGRAM();
}

CM_TEST(any_alphabet, an_archive_opens_from_such_a_folder) {
    NEEDS_UTF8_PROGRAM();
    AlphabetApp app;
    const fs::path dat = app.dir / L"G\u00FCld.dat";
    std::ofstream(dat, std::ios::binary) << "not an archive, but it opens";
    std::string why;
    try {
        Gw2Dat out;
        load_dat_file(out, castlemist::core::to_ansi(dat.wstring()));
    } catch (const std::exception& e) {
        why = e.what();
    }
    CHECK_FALSE(why.empty());
    CHECK(why.find("Failed to open file") == std::string::npos);
}

CM_TEST(any_alphabet, a_template_loads_from_such_a_folder) {
    NEEDS_UTF8_PROGRAM();
    AlphabetApp app;
    const fs::path tpl = app.dir / L"\u69CB\u9020.json";
    std::ofstream(tpl, std::ios::binary) << "{\"types\":{}}";
    std::string why;
    CHECK(castlemist::tpl::load_from_file(castlemist::core::to_ansi(tpl.wstring()), why));
    CHECK_EQ(why, std::string());
    CHECK(castlemist::core::from_ansi(castlemist::tpl::source_path()) == tpl.wstring());
}

CM_TEST(any_alphabet, a_texture_and_a_binary_save_into_such_a_folder) {
    NEEDS_UTF8_PROGRAM();
    AlphabetApp app;
    ExtractedEntry e;
    e.kind = PreviewKind::Model;
    e.decompressed = {1, 2, 3, 4};
    e.model = std::make_shared<ModelPreview>();
    ModelTextureCPU t;
    t.fileId = 77;
    t.width = t.height = 1;
    t.rgba = {255, 0, 0, 255};
    e.model->textures.push_back(t);
    app.state->set_current_entry(std::move(e));
    app.state->has_loaded_entry = true;

    app.save_as(L"\u7D75\u00E9.png");
    ui::do_save_model_texture(nullptr, 77);
    CHECK_EQ(bytes_of(app.dir / L"\u7D75\u00E9.png").substr(1, 3), std::string("PNG"));

    app.save_as(L"\u7D75\u00E9.bin");
    ui::do_export(nullptr, false);
    CHECK_EQ(bytes_of(app.dir / L"\u7D75\u00E9.bin"), std::string("\1\2\3\4"));
}

// The program's narrow text is UTF-8 now; the archive's old Western text is still read as that.
CM_TEST(any_alphabet, old_text_keeps_its_letters) {
    CPINFO cp{};
    if (!GetCPInfo(castlemist::core::text_code_page(), &cp) || cp.MaxCharSize != 1) SKIP("this Windows has no one-byte code page");
    const std::vector<uint8_t> bytes = {'c', 'a', 'f', 0xE9};
    const std::wstring wide = castlemist::core::bytes_to_wide(bytes);
    CHECK_EQ(wide.size(), size_t(4));
    CHECK(wide[3] != L'\uFFFD');
}
