/// @file
/// @brief Where Game 1:1's CASTLEMIST_BGFX_TRACE dump goes (render/gw2bgfx_trace.h): a plain
///        file name is kept, anything that could leave the temp folder gets the default name.
///        Pure, no bgfx.

#include "test_framework.h"

#include "gw2bgfx_trace.h"

#include <string>

namespace r = castlemist::render;

namespace {
const std::wstring kDefault(r::kGw2bgfxTraceDefaultName);
}

CM_TEST(render, gw2bgfx_trace_keeps_a_plain_file_name) {
    CHECK(r::gw2bgfx_trace_filename(L"check.log") == L"check.log");
    CHECK(r::gw2bgfx_trace_filename(L"fang-trace_2.txt") == L"fang-trace_2.txt");
    CHECK(r::gw2bgfx_trace_filename(L"console.log") == L"console.log");   // CON only as the whole stem
}

CM_TEST(render, gw2bgfx_trace_gives_the_default_name_for_anything_else) {
    CHECK(r::gw2bgfx_trace_filename(L"") == kDefault);
    // On/off values and names without an extension.
    for (const wchar_t* v : {L"1", L"on", L"true", L"trace"}) CHECK(r::gw2bgfx_trace_filename(v) == kDefault);
    // Paths, traversal, roots, drives, UNC, streams.
    for (const wchar_t* v : {L"build/check.log", L"build\\check.log", L"sub\\..\\probe.log", L"..", L"../x.log",
                             L"C:\\Windows\\x.log", L"C:x.log", L"\\\\server\\share\\x.log", L"/tmp/x",
                             L"x.log:stream", L"x.log::$DATA"})
        CHECK(r::gw2bgfx_trace_filename(v) == kDefault);
    // Device names, with or without an extension, any case.
    for (const wchar_t* v : {L"NUL", L"nul.log", L"CON", L"con.txt", L"PRN", L"AUX.log", L"COM1", L"com9.txt",
                             L"LPT1", L"lpt3.log"})
        CHECK(r::gw2bgfx_trace_filename(v) == kDefault);
    // Hidden, trailing dot, spaces, too long.
    CHECK(r::gw2bgfx_trace_filename(L".trace") == kDefault);
    CHECK(r::gw2bgfx_trace_filename(L"trace.") == kDefault);
    CHECK(r::gw2bgfx_trace_filename(L"my trace.log") == kDefault);
    CHECK(r::gw2bgfx_trace_filename(std::wstring(61, L'a') + L".log") == kDefault);
    CHECK(r::gw2bgfx_trace_filename(std::wstring(60, L'a') + L".log") == std::wstring(60, L'a') + L".log");
}
