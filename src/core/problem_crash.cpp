/// @file A small record of the faulting thread. No dump, symbols, paths or absolute addresses.
#include "castlemist/core/problem_report.h"

#include <windows.h>

#include <algorithm>
#include <csignal>
#include <iterator>
#include <fstream>
#include <sstream>

namespace castlemist::report {
namespace {
namespace fs = std::filesystem;

constexpr const char* modules[] = {
    "other", "castlemist.exe", "ntdll.dll", "kernel32.dll", "kernelbase.dll", "ucrtbase.dll",
    "user32.dll", "d3d11.dll", "dxgi.dll", "opengl32.dll", "slint_cpp.dll", "libstdc++-6.dll",
    "libgcc_s_seh-1.dll", "libcastlemist_core.dll", "libcastlemist_ui.dll", "libcastlemist_render.dll",
    "libcastlemist_format.dll", "libcastlemist_extract.dll", "libcastlemist_db.dll", "libcastlemist_native.dll",
    "libcastlemist_ripper.dll", "libcastlemist_world.dll", "libcastlemist_media.dll", "libcastlemist_exportgltf.dll",
    "libcastlemist_character.dll", "libcastlemist_armor.dll", "libcastlemist_npc.dll", "libcastlemist_skillfx.dll"
};

struct Frame { uint32_t module, offset; };
struct Record {
    uint32_t magic, code, count;
    Frame frames[32];
};
constexpr uint32_t magic = 0x314d5043;
constexpr auto pending = L"problem-new.bin";
constexpr auto previous = L"problem-last.bin";
wchar_t target[32768]{};
HMODULE handles[std::size(modules)]{};
LONG busy = 0;
LPTOP_LEVEL_EXCEPTION_FILTER prior = nullptr;

void frame(Record& r, uintptr_t pc) {
    MEMORY_BASIC_INFORMATION m{};
    if (!VirtualQuery(reinterpret_cast<void*>(pc), &m, sizeof m) || m.Type != MEM_IMAGE) return;
    const auto offset = pc - reinterpret_cast<uintptr_t>(m.AllocationBase);
    if (offset > UINT32_MAX) return;
    Frame& f = r.frames[r.count++];
    f.offset = static_cast<uint32_t>(offset);
    for (unsigned i = 1; i < std::size(handles); ++i)
        if (m.AllocationBase == handles[i]) { f.module = i; break; }
}

// No heap, locks or symbol loader on the failing thread. Save the fault first
// so even a damaged stack that cannot be unwound leaves a useful record.
void store(const Record& r) {
    HANDLE f = CreateFileW(target, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD written{};
    WriteFile(f, &r, sizeof r, &written, nullptr);
    CloseHandle(f);
}

void record(const EXCEPTION_POINTERS* ex) {
    if (InterlockedExchange(&busy, 1)) return;
    Record r{};
    r.magic = magic;
    r.code = ex->ExceptionRecord->ExceptionCode;
    frame(r, reinterpret_cast<uintptr_t>(ex->ExceptionRecord->ExceptionAddress));
    store(r);
#if defined(_M_X64) || defined(__x86_64__)
    CONTEXT c = *ex->ContextRecord;
    ULONG64 low{}, high{};
    GetCurrentThreadStackLimits(&low, &high);
    for (unsigned i = 1; i < std::size(r.frames) && c.Rip && c.Rsp >= low && c.Rsp < high; ++i) {
        const auto before = c.Rsp;
        DWORD64 base{}, establisher{};
        PVOID data{};
        if (auto fn = RtlLookupFunctionEntry(c.Rip, &base, nullptr)) {
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, fn, &c, &data, &establisher, nullptr);
        } else {
            if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(c.Rsp), &c.Rip, sizeof c.Rip, nullptr)) break;
            c.Rsp += sizeof c.Rip;
        }
        if (c.Rsp <= before || !c.Rip) break;
        frame(r, c.Rip);
    }
    if (r.count > 1) store(r);
#endif
}

LONG WINAPI on_crash(EXCEPTION_POINTERS* ex) {
    record(ex);
    return prior ? prior(ex) : EXCEPTION_CONTINUE_SEARCH;
}

// abort() and std::terminate() end the program without asking the filter above.
void on_abort(int) {
#if defined(_M_X64) || defined(__x86_64__)
    CONTEXT here{};
    RtlCaptureContext(&here);
    EXCEPTION_RECORD what{};
    what.ExceptionCode = 0x40000015;   // STATUS_FATAL_APP_EXIT
    what.ExceptionAddress = reinterpret_cast<void*>(here.Rip);
    const EXCEPTION_POINTERS both{&what, &here};
    record(&both);
#endif
}

bool read_record(const fs::path& path, Record& r) {
    std::ifstream in(path, std::ios::binary);
    if (!in.read(reinterpret_cast<char*>(&r), sizeof r) || r.magic != magic || r.count > std::size(r.frames)) return false;
    for (unsigned i = 0; i < r.count; ++i)
        if (r.frames[i].module >= std::size(modules)) return false;
    return true;
}
} // namespace

std::filesystem::path crash_folder() {
    wchar_t path[32768]{};
    for (auto name : {L"CASTLEMIST_KEY_DIR", L"LOCALAPPDATA"}) {
        const DWORD n = GetEnvironmentVariableW(name, path, std::size(path));
        if (n && n < std::size(path)) return fs::path(path) / L"Castlemist";
    }
    return {};
}

void install_crash_handler() {
    const auto dir = crash_folder();
    if (dir.empty()) return;
    const auto file = dir / pending;
    if (file.native().size() >= std::size(target)) return;
    CreateDirectoryW(dir.c_str(), nullptr);
    std::copy_n(file.c_str(), file.native().size() + 1, target);
    handles[1] = GetModuleHandleW(nullptr);
    for (unsigned i = 2; i < std::size(handles); ++i) handles[i] = GetModuleHandleA(modules[i]);
    prior = SetUnhandledExceptionFilter(on_crash);
    std::signal(SIGABRT, on_abort);
}

bool take_crash_notice(const std::filesystem::path& folder) {
    Record r{};
    return !folder.empty() && read_record(folder / pending, r) &&
           MoveFileExW((folder / pending).c_str(), (folder / previous).c_str(), MOVEFILE_REPLACE_EXISTING);
}

std::string last_crash(const std::filesystem::path& folder) {
    Record r{};
    if (folder.empty() || (!read_record(folder / pending, r) && !read_record(folder / previous, r)))
        return "None recorded\n";
    std::ostringstream out;
    out << "Exception 0x" << std::hex << r.code << '\n';
    for (unsigned i = 0; i < r.count; ++i)
        out << modules[r.frames[i].module] << "+0x" << r.frames[i].offset << '\n';
    return out.str();
}

} // namespace castlemist::report
