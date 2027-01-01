// An add-on for the tests: its first argument says what it does, the last one is request.json.
#include "addon_fixture_link.h"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static std::string narrow(const wchar_t* w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    s.pop_back();
    return s;
}

/// Starts this program again with @p mode and @p file, its output shared.
static void start_child(const std::wstring& mode, const std::wstring& file) {
    wchar_t self[1024];
    GetModuleFileNameW(nullptr, self, 1024);
    std::wstring line = L"tool.exe " + mode + L" \"" + file + L"\" x";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    SetHandleInformation(si.hStdOutput, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    SetHandleInformation(si.hStdError, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(self, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        std::ofstream(fs::path(file)) << pi.dwProcessId;
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

int main() {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc < 2) return 2;
    const std::wstring mode = argv[1];
    const fs::path request(argv[argc - 1]), answer = request.parent_path() / "answer";
    const std::wstring extra = argc > 3 ? argv[2] : L"";
    if (mode == L"answer") {
        std::ofstream list(answer / "arguments.txt", std::ios::binary);
        for (int i = 1; i < argc; ++i) list << '[' << narrow(argv[i]) << "]\n";
        std::ofstream env(answer / "environment.txt", std::ios::binary);
        wchar_t* all = GetEnvironmentStringsW();
        for (const wchar_t* p = all; *p; p += wcslen(p) + 1) env << narrow(p) << '\n';
        FreeEnvironmentStringsW(all);
        fs::copy_file(request, answer / "request.txt");
        std::ofstream sizes(answer / "file.csv", std::ios::binary);
        sizes << "name,size\nfile.bin," << fs::file_size(request.parent_path() / "file.bin") << '\n';
        std::ofstream(answer / "other.xyz") << "?";
        std::cout << "all good\n";
        return 0;
    }
    if (mode == L"nothing") return 0;
    if (mode == L"error") {
        std::cerr << "something is wrong with the file\n";
        return 3;
    }
    if (mode == L"crash") {
        volatile int* nowhere = nullptr;
        *nowhere = 1;
    }
    if (mode == L"hang") Sleep(INFINITE);
    if (mode == L"write") {
        std::ofstream big(answer / "big.txt", std::ios::binary);
        const std::string mb(1 << 20, 'x');
        for (;;) big << mb << std::flush, Sleep(1);
    }
    if (mode == L"many")
        for (int i = 0;; ++i) std::ofstream(answer / (std::to_string(i) + ".bin")) << i;
    if (mode == L"print")
        for (;;) std::cout << "the same line again and again\n";
    if (mode == L"memory")
        for (;;) {
            auto* p = static_cast<volatile char*>(VirtualAlloc(nullptr, 1 << 24, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
            if (!p) return 9;
            for (size_t i = 0; i < 1 << 24; i += 4096) p[i] = 1;
        }
    // It ends by itself and leaves a child running that holds its output open.
    if (mode == L"child") {
        start_child(L"hang", extra);
        std::ofstream(answer / "done.txt") << "done";
        return 0;
    }
    if (mode == L"child-hang") {
        start_child(L"hang", extra);
        Sleep(INFINITE);
    }
    // Its answers lead to a file outside of its folder.
    if (mode == L"links") {
        const fs::path target(extra);
        CreateHardLinkW((answer / "hard.txt").c_str(), target.c_str(), nullptr);
        CreateSymbolicLinkW((answer / "soft.txt").c_str(), target.c_str(), 2 /* unprivileged */);
        make_junction_to(answer / "folder.txt", target.parent_path());
        return 0;
    }
    // The answer folder itself becomes a link to another one.
    if (mode == L"swap") {
        fs::remove(answer);
        return make_junction_to(answer, fs::path(extra)) ? 0 : 4;
    }
    return 2;
}
