/// @file
/// @brief A folder of its own for each add-on test, and add-ons to put in it.
#pragma once

#include "addon_fixture_link.h"

#include "castlemist/addon/folders.h"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace castlemist::test {

/// A new folder under the user's temp folder, deleted at the end. Its name has a space in it.
struct AddonFolder {
    std::filesystem::path dir;
    AddonFolder() {
        static int serial = 0;
        dir = std::filesystem::temp_directory_path() / ("cm addon test " + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(++serial));
        castlemist::addon::remove_tree(dir);
        std::filesystem::create_directories(dir);
    }
    AddonFolder(const AddonFolder&) = delete;
    AddonFolder& operator=(const AddonFolder&) = delete;
    ~AddonFolder() { castlemist::addon::remove_tree(dir); }

    std::filesystem::path write(const std::filesystem::path& name, const std::string& text) const {
        const std::filesystem::path p = dir / name;
        std::filesystem::create_directories(p.parent_path());
        std::ofstream(p, std::ios::binary) << text;
        return p;
    }
    static std::string read(const std::filesystem::path& p) {
        std::ifstream in(p, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }
    /// An add-on @p id that is cm_fake_addon with @p args (a JSON list) and more fields of addon.json.
    std::filesystem::path fake(const std::string& id, const std::string& args, const std::string& more = "") const {
        write(id + "/addon.json", R"({"addon": 1, "name": "Fake", "for": ["*"], "run": "tool.exe", "args": )" + args + more + "}");
        std::filesystem::copy_file(CM_FAKE_ADDON, dir / id / "tool.exe");
        for (const char* dll : {"libstdc++-6.dll", "libgcc_s_seh-1.dll", "libwinpthread-1.dll"})
            if (const auto from = std::filesystem::path(CM_FAKE_ADDON).parent_path() / dll; std::filesystem::exists(from))
                std::filesystem::copy_file(from, dir / id / dll);
        return dir / id;
    }
};

} // namespace castlemist::test
