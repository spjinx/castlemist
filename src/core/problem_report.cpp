#include "castlemist/core/problem_report.h"

#include <windows.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <algorithm>
#include <bit>
#include <deque>
#include <mutex>
#include <sstream>
#include <thread>

namespace castlemist::report {
namespace {

std::wstring fold(std::wstring_view s) {
    std::wstring text(s);
    std::replace(text.begin(), text.end(), L'/', L'\\');
    CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
    return text;
}

void add_folder(std::vector<std::wstring>& roots, const std::filesystem::path& p) {
    if (p.empty()) return;
    roots.push_back(fold(p.native()));
    wchar_t short_path[32768]{};
    const DWORD n = GetShortPathNameW(p.c_str(), short_path, std::size(short_path));
    if (n && n < std::size(short_path)) roots.push_back(fold(short_path));
}

bool under(std::wstring_view text, const std::vector<std::wstring>& roots) {
    for (const auto& path : roots) {
        if (path.empty() || text.size() < path.size()) continue;
        if (CompareStringOrdinal(text.data(), static_cast<int>(path.size()), path.data(),
                                 static_cast<int>(path.size()), TRUE) == CSTR_EQUAL &&
            (text.size() == path.size() || std::wstring_view(L"\\ \"',;").find(text[path.size()]) != text.npos))
            return true;
    }
    return false;
}

std::string utf8(std::wstring_view s) {
    std::string out(s.size() * 3, '\0');
    const int n = s.empty() ? 0 : WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), static_cast<int>(out.size()), nullptr, nullptr);
    out.resize(static_cast<size_t>(n));
    return out;
}

bool letter(wchar_t c) { return IsCharAlphaNumericW(c) != 0; }

/// Which letters of @p text belong to one of the names. The whole text, as a name can have spaces.
/// A short one has to stand alone: "al" is in many words.
std::vector<bool> name_places(std::wstring_view text, const std::vector<std::wstring>& names) {
    std::vector<bool> hit(text.size());
    for (const auto& raw : names) {
        const auto name = fold(raw);
        if (name.empty()) continue;
        for (size_t at = 0; (at = text.find(name, at)) != text.npos; ++at) {
            const auto end = at + name.size();
            if (name.size() >= 4 || ((at == 0 || !letter(text[at - 1])) && (end == text.size() || !letter(text[end]))))
                std::fill(hit.begin() + static_cast<ptrdiff_t>(at), hit.begin() + static_cast<ptrdiff_t>(end), true);
        }
    }
    return hit;
}

/// Where a folder or file starts in @p word: "c:/x", "\\\\pc\\x", "..\\x", also in "file=c:/x". Not "on/off",
/// not a link. @p word has its slashes turned to '\\', @p typed has them as written.
size_t path_start(std::wstring_view word, std::wstring_view typed) {
    if (std::ranges::none_of(word, letter)) return word.npos;   // a slash alone
    for (size_t i = 0; i < word.size(); ++i) {
        if (i && letter(word[i - 1])) continue;
        const auto rest = word.substr(i);
        if (rest.size() > 2 && rest[0] >= L'a' && rest[0] <= L'z' && rest[1] == L':' && rest[2] == L'\\') return i;
        if (rest.starts_with(L"\\\\") && (i == 0 || word[i - 1] != L':')) return i;
    }
    const auto from = word.find_first_not_of(L"\"'([<{`");
    if (from == word.npos) return from;
    const auto rest = word.substr(from);
    const bool path = typed.find(L'\\') != typed.npos || rest.starts_with(L"\\") || rest.starts_with(L".\\") || rest.starts_with(L"..\\");
    return path ? from : word.npos;
}

/// "password: ...", "password = ..." at the start of @p text, not the word alone.
bool gives_password(std::wstring_view text) {
    constexpr std::wstring_view word = L"password";
    if (!text.starts_with(word)) return false;
    const auto next = text.find_first_not_of(L" \t", word.size());
    return next != text.npos && (text[next] == L':' || text[next] == L'=');
}

/// Links, mail addresses, network addresses, keys and account names ("Name.1234"), also with
/// something in front or behind: "key=...", "(1.2.3.4)".
bool is_private(std::wstring_view word) {
    if (word.find(L":\\\\") != word.npos || word.find(L"www.") != word.npos || word.find(L'@') != word.npos) return true;
    const auto count = [](std::wstring_view s, std::wstring_view any) {
        return std::ranges::count_if(s, [&](wchar_t c) { return any.find(c) != any.npos; });
    };
    constexpr std::wstring_view digits = L"0123456789", hex = L"0123456789abcdef";
    const auto any_run = [&](std::wstring_view of, auto&& test) {
        for (size_t at = 0; (at = word.find_first_of(of, at)) != word.npos;) {
            const auto end = std::min(word.find_first_not_of(of, at), word.size());
            if (test(word.substr(at, end - at))) return true;
            at = end;
        }
        return false;
    };
    if (any_run(L"0123456789abcdef-", [&](std::wstring_view s) { return count(s, hex) >= 20; })) return true;
    if (any_run(L"0123456789abcdef:", [&](std::wstring_view s) {
            return count(s, L":") >= 5 || (s.find(L"::") != s.npos && count(s, digits) > 0);
        })) return true;
    // Four parts of at most three digits. A driver version ("31.0.15.3640") is none.
    if (any_run(L"0123456789.", [&](std::wstring_view s) {
            while (s.ends_with(L'.')) s.remove_suffix(1);
            size_t parts = 1, length = 0;
            for (const wchar_t c : s) {
                if (c != L'.') { if (++length > 3) return false; }
                else { if (length == 0) return false; ++parts; length = 0; }
            }
            return parts == 4;
        })) return true;
    for (size_t dot = 0; (dot = word.find(L'.', dot)) != word.npos; ++dot) {
        const auto end = std::min(word.find_first_not_of(digits, dot + 1), word.size());
        if (end - dot != 5 || (end < word.size() && letter(word[end]))) continue;
        for (size_t i = dot; i > 0 && letter(word[i - 1]); --i)
            if (digits.find(word[i - 1]) == digits.npos) return true;
    }
    return false;
}

std::mutex issues_mutex;
std::deque<std::string> issues;

void remember(bool warning, std::wstring_view message) {
    const auto s = fold(message.substr(0, 2048));
    const char* kind = "other";
    for (auto word : {"device", "driver", "gpu", "memory", "shader", "texture", "model", "index", "content map",
                      "template", "archive", "export", "audio", "sound", "video", "image", "file", "read",
                      "write", "save", "load", "open", "decode", "preview", "draw", "render"}) {
        if (s.find(std::wstring(word, word + std::char_traits<char>::length(word))) == s.npos) continue;
        kind = word;
        break;
    }
    std::string line = warning ? "Warning: " : "Error: ";
    line += kind;
    for (auto [needle, reason] : {std::pair{L"not found", "not found"}, {L"missing", "missing"},
                                  {L"denied", "access denied"}, {L"could not", "operation failed"},
                                  {L"failed", "operation failed"}, {L"invalid", "invalid data"},
                                  {L"out of date", "out of date"}, {L"lost", "lost"}}) {
        if (s.find(needle) == s.npos) continue;
        line += " - ";
        line += reason;
        break;
    }
    std::lock_guard lock(issues_mutex);
    if (issues.size() == 10) issues.pop_front();
    issues.push_back(std::move(line));
}

} // namespace

std::filesystem::path app_folder() {
    wchar_t path[32768]{};
    const DWORD n = GetModuleFileNameW(nullptr, path, std::size(path));
    return n && n < std::size(path) ? std::filesystem::path(path).parent_path() : std::filesystem::path{};
}

Privacy privacy(const std::filesystem::path& game_folder) {
    Privacy p;
    add_folder(p.app, app_folder());
    add_folder(p.game, game_folder);
    wchar_t buf[32768]{};
    DWORD n = GetEnvironmentVariableW(L"USERPROFILE", buf, std::size(buf));
    if (n && n < std::size(buf)) {
        add_folder(p.user, buf);
        p.names.push_back(fold(std::filesystem::path(buf).filename().native()));   // can differ from the user's name
    }
    n = std::size(buf);
    if (GetUserNameW(buf, &n)) p.names.push_back(fold(buf));
    n = std::size(buf);
    if (GetComputerNameW(buf, &n)) p.names.push_back(fold(buf));
    return p;
}

std::string log_text(std::string_view log, const std::filesystem::path& folder) {
    std::vector<std::pair<std::string, const char*>> hide;
    const auto add = [&](const std::filesystem::path& p, const char* shown) {
        std::vector<std::wstring> forms{p.native()};
        wchar_t brief[32768]{};
        if (const DWORD n = GetShortPathNameW(p.c_str(), brief, std::size(brief)); n && n < std::size(brief)) forms.emplace_back(brief);
        for (std::wstring& f : forms) {
            while (f.ends_with(L'\\') || f.ends_with(L'/')) f.pop_back();
            if (f.size() > 3) hide.emplace_back(utf8(f), shown);   // not a whole drive
        }
    };
    if (!folder.empty()) add(folder, "<this folder>");
    wchar_t home[32768]{};
    if (const DWORD n = GetEnvironmentVariableW(L"USERPROFILE", home, std::size(home)); n && n < std::size(home)) add(home, "<user folder>");

    const auto slash = [](char c) { return c == '/' || c == '\\'; };
    const auto small = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
    // Where @p path ends when it starts at @p at, else npos. Its slashes can be '/', '\' or JSON's '\\'.
    const auto end_of = [&](const std::string& path, size_t at) {
        for (size_t i = 0; i < path.size(); ++i) {
            if (at >= log.size()) return log.npos;
            if (!slash(path[i])) {
                if (small(log[at++]) != small(path[i])) return log.npos;
                continue;
            }
            if (!slash(log[at])) return log.npos;
            while (at < log.size() && slash(log[at])) ++at;
            while (i + 1 < path.size() && slash(path[i + 1])) ++i;
        }
        const bool more = at < log.size() && (IsCharAlphaNumericA(log[at]) || static_cast<unsigned char>(log[at]) >= 0x80);
        return more ? log.npos : at;
    };
    std::string out;
    out.reserve(log.size());
    for (size_t at = 0; at < log.size();) {
        size_t end = log.npos;
        for (const auto& [path, shown] : hide)
            if ((end = end_of(path, at)) != log.npos) {
                out += shown;
                break;
            }
        if (end == log.npos) out += log[at++];
        else at = end;
    }
    return out;
}

std::string description(std::wstring_view input, const Privacy& roots) {
    const auto typed = input.substr(0, 2048);
    const auto text = fold(typed);   // letter for letter the same places
    const auto names = name_places(text, roots.names);
    std::string out;
    const auto append = [&](std::string_view word) {
        if (word == "<hidden>" && out.ends_with(word)) return;
        if (!out.empty()) out += ' ';
        out += word;
    };
    constexpr std::wstring_view spaces = L" \t\r\n";
    for (size_t at = 0; (at = text.find_first_not_of(spaces, at)) != text.npos;) {
        auto end = std::min(text.find_first_of(spaces, at), text.size());
        const auto word = std::wstring_view(text).substr(at, end - at);
        if (gives_password(std::wstring_view(text).substr(at))) {
            append("<hidden>");
            end = std::min(text.find_first_of(L"\r\n", at), text.size());
        } else if (const auto from = path_start(word, typed.substr(at, end - at)); from != word.npos) {
            // Nothing says where a path with spaces in it ends: the rest of the line goes with it.
            end = std::min(text.find_first_of(L"\r\n", at), text.size());
            std::wstring path = text.substr(at + from, end - at - from);
            if (path.starts_with(L"\\\\?\\unc\\")) path.erase(2, 6);
            else if (path.starts_with(L"\\\\?\\")) path.erase(0, 4);
            append(under(path, roots.app) ? "<app folder>" : under(path, roots.game) ? "<game folder>" : "<user folder>");
        } else if (is_private(word) || std::find(names.begin() + static_cast<ptrdiff_t>(at), names.begin() + static_cast<ptrdiff_t>(end), true) !=
                                           names.begin() + static_cast<ptrdiff_t>(end)) {
            append("<hidden>");
        } else {
            append(utf8(typed.substr(at, end - at)));
        }
        at = end;
    }
    if (input.size() > typed.size()) append("<cut>");
    return out;
}

void notice(std::wstring_view text, unsigned flags) {
    const auto icon = flags & MB_ICONMASK;
    if (icon == MB_ICONWARNING || icon == MB_ICONERROR) remember(icon == MB_ICONWARNING, text);
}

void status(std::wstring_view text) {
    const auto s = fold(text.substr(0, 512));
    if (s.starts_with(L"warning:") || s.starts_with(L"warn:")) remember(true, s);
    else if (s.starts_with(L"error:") || s.find(L" failed") != s.npos || s.find(L"could not ") != s.npos)
        remember(false, s);
}

std::string recent_problems() {
    std::lock_guard lock(issues_mutex);
    std::string out;
    for (const auto& line : issues) out += line + "\n";
    return out.empty() ? "None recorded\n" : out;
}

std::string system_details(unsigned scale) {
    std::ostringstream out;
    OSVERSIONINFOW os{};
    os.dwOSVersionInfoSize = sizeof(os);
    using Version = LONG(WINAPI*)(OSVERSIONINFOW*);
    auto version = std::bit_cast<Version>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"));
    out << "Windows ";
    if (version && version(&os) == 0) {
        if (os.dwMajorVersion == 10 && os.dwBuildNumber >= 22000) out << "11";
        else out << os.dwMajorVersion << '.' << os.dwMinorVersion;
        out << " build " << os.dwBuildNumber;
    } else out << "unknown";
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (GlobalMemoryStatusEx(&memory))
        out << "\nRAM: " << (memory.ullTotalPhys >> 20) << " MiB, " << (memory.ullAvailPhys >> 20) << " MiB free";
    if (!scale) scale = MulDiv(GetDpiForSystem(), 100, 96);
    out << "\nCPU threads: " << std::thread::hardware_concurrency() << "   Screen scale: " << scale << "%\n";

    using Microsoft::WRL::ComPtr;
    ComPtr<IDXGIFactory1> factory;
    ComPtr<IDXGIAdapter1> adapter;
    DXGI_ADAPTER_DESC1 d{};
    out << "Graphics: ";
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) || FAILED(factory->EnumAdapters1(0, &adapter)) ||
        FAILED(adapter->GetDesc1(&d))) return out.str() + "unknown\n";
    // PCI IDs identify the card without copying a driver-supplied display string.
    // Keep only the known model words and short model numbers, never a custom device name.
    constexpr std::wstring_view models = L" geforce rtx gtx gt ti super laptop gpu quadro max q radeon rx xt xtx pro "
                                          L" graphics arc iris xe uhd hd mobile integrated basic render ";
    std::wistringstream words(fold(d.Description));
    std::string model;
    for (std::wstring word; words >> word;) {
        if (models.find(L" " + word + L" ") != models.npos ||
            (word.size() <= 4 && word.find_first_not_of(L"0123456789") == word.npos))
            model += " " + std::string(word.begin(), word.end());
    }
    out << (d.VendorId == 0x10de ? "NVIDIA" : d.VendorId == 0x1002 ? "AMD" : d.VendorId == 0x8086 ? "Intel" :
            d.VendorId == 0x1414 ? "Microsoft" : "PCI")
        << model << " (" << std::hex << d.VendorId << ':' << d.DeviceId << std::dec << "), "
        << (d.DedicatedVideoMemory >> 20) << " MiB\nDriver: ";
    LARGE_INTEGER v{};
    if (SUCCEEDED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &v)))
        out << HIWORD(v.HighPart) << '.' << LOWORD(v.HighPart) << '.' << HIWORD(v.LowPart) << '.' << LOWORD(v.LowPart);
    else out << "unknown";
    return out.str() + "\n";
}

} // namespace castlemist::report
