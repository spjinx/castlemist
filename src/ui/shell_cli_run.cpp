/// @file
/// @brief bundled_program (castlemist/ui/shell_cli.h). The runner is castlemist/core/process_run.h.

#include "castlemist/ui/shell_cli.h"

#include <windows.h>

namespace castlemist::ui::shell {

std::filesystem::path bundled_program(std::string_view program) {
    if (program != "gw2dat_cli" && program != "gw2index") return {};
    std::wstring exe(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
        if (n == 0) return {};
        if (n < exe.size()) {
            exe.resize(n);
            break;
        }
        exe.resize(exe.size() * 2);
    }
    std::filesystem::path p = std::filesystem::path(exe).parent_path() / (std::string(program) + ".exe");
    std::error_code ec;
    return std::filesystem::is_regular_file(p, ec) && !ec ? p : std::filesystem::path();
}

} // namespace castlemist::ui::shell
