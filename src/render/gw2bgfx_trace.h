#pragma once
/// @file
/// @brief Where Game 1:1's CASTLEMIST_BGFX_TRACE dump (gw2bgfx_view.cpp) goes, kept free of
///        bgfx and Win32 so a test can pin it.
///
/// The variable turns the trace on; it does not choose a path. The file always goes in the
/// temp folder (gw2bgfx_view.cpp joins the two). A value that is a plain file name with an
/// extension -- letters, digits, '.', '-', '_', at most 64 characters, not starting or ending
/// with '.', not a Windows device name -- names the file there; any other value (1, a path,
/// a drive, a stream) gives the default name. So the environment can never point the append at another folder.

#include <cstddef>
#include <string>
#include <string_view>

namespace castlemist::render {

inline constexpr std::wstring_view kGw2bgfxTraceDefaultName = L"castlemist-bgfx-trace.log";

/// The trace file's name in the temp folder for the variable's value `value`.
inline std::wstring gw2bgfx_trace_filename(std::wstring_view value) {
    const std::wstring fallback(kGw2bgfxTraceDefaultName);
    if (value.empty() || value.size() > 64 || value.front() == L'.') return fallback;
    for (const wchar_t c : value) {
        const bool ok = (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') ||
                        c == L'.' || c == L'-' || c == L'_';
        if (!ok) return fallback;
    }
    // An extension is required, so 1 or on just turns the trace on. A trailing dot is
    // dropped by Windows ("x." opens "x"); refuse it.
    if (value.back() == L'.' || value.find(L'.') == std::wstring_view::npos) return fallback;
    // Device names stay devices with any extension: "NUL.log" is NUL.
    std::wstring stem(value.substr(0, value.find(L'.')));
    for (wchar_t& c : stem)
        if (c >= L'a' && c <= L'z') c = static_cast<wchar_t>(c - L'a' + L'A');
    static constexpr std::wstring_view kDevices[] = {L"CON", L"PRN", L"AUX", L"NUL", L"CONIN$", L"CONOUT$"};
    for (const std::wstring_view d : kDevices)
        if (stem == d) return fallback;
    if (stem.size() == 4 && (stem.rfind(L"COM", 0) == 0 || stem.rfind(L"LPT", 0) == 0) && stem[3] >= L'0' &&
        stem[3] <= L'9')
        return fallback;
    return std::wstring(value);
}

}  // namespace castlemist::render
