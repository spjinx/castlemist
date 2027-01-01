#include "test_framework.h"
#include "castlemist/core/problem_report.h"

#include <windows.h>
#include <algorithm>
#include <array>
#include <csignal>
#include <fstream>

namespace {
namespace r = castlemist::report;
namespace fs = std::filesystem;
const r::Privacy roots{{L"C:\\Program Files\\Castlemist", L"C:\\PROGRA~1\\CASTLE~1"},
                       {L"\\\\Desk\\Games\\Guild Wars 2", L"D:\\Games\\GUILDW~1"},
                       {L"C:\\Users" L"\\Model"}, {L"model", L"desk"}};
}

CM_TEST(problem_report, folder_aliases_drop_the_whole_path) {
    CHECK_EQ(r::description(LR"(Open c:/ProGRam Files\CASTLEMIST/sub folder\secret.txt)", roots), "Open <app folder>");
    CHECK_EQ(r::description(LR"(C:\progra~1/CASTLE~1\secret)", roots), "<app folder>");
    CHECK_EQ(r::description(LR"(//dESK\Games/guild wars 2\foo)", roots), "<game folder>");
    CHECK_EQ(r::description(LR"(\\?\UNC\DESK/Games\Guild Wars 2/foo)", roots), "<game folder>");
    CHECK_EQ(r::description(LR"(d:/games/GUILDW~1\foo)", roots), "<game folder>");
    CHECK_EQ(r::description(LR"(C:\Users)" LR"(\Model\My Documents\file)", roots), "<user folder>");
    CHECK_EQ(r::description(LR"(\\random\server\private)", roots), "<user folder>");
    CHECK_EQ(r::description(LR"(\\?\F:\PERSON~1\file)", roots), "<user folder>");
    CHECK_EQ(r::description(LR"(..\My Stuff\error)", roots), "<user folder>");
}

// The log of an export goes along when the export is given to somebody.
CM_TEST(problem_report, a_kept_log_names_no_folder_of_the_user) {
    const fs::path folder = fs::path(L"D:\\Own\\Émile\\My map");
    const auto log = [&](std::u8string_view s) { return r::log_text(std::string(s.begin(), s.end()), folder); };
    CHECK_EQ(log(u8"to D:/Own/Émile/My map\n"), "to <this folder>\n");
    CHECK_EQ(log(u8"'d:/own/Émile/My map\\\\cells\\\\a.fbx'"), "'<this folder>\\\\cells\\\\a.fbx'");
    CHECK_EQ(log(u8"\"dir\": \"D:\\\\Own\\\\Émile\\\\My map\""), "\"dir\": \"<this folder>\"");
    CHECK_EQ(log(u8"D:/Own/Émile/My maps and D:/"), std::string(reinterpret_cast<const char*>(u8"D:/Own/Émile/My maps and D:/")));
    wchar_t home[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH)) return;
    const auto u8 = (fs::path(home) / "x.blend").generic_u8string();
    CHECK_EQ(log(u8), "<user folder>/x.blend");
    CHECK_EQ(r::log_text("all fine", {}), "all fine");
}

CM_TEST(problem_report, user_and_computer_names_even_if_common_words) {
    CHECK_EQ(r::description(L"I opened MoDeL", roots), "I opened <hidden>");
    CHECK_EQ(r::description(L"Desk", roots), "<hidden>");
    CHECK_EQ(r::description(L"I opened a model and the preview was blank.", {}), "I opened a model and the preview was blank.");
}

CM_TEST(problem_report, a_name_with_a_space_is_hidden_whole) {
    const r::Privacy two{{}, {}, {}, {L"john smith"}};
    CHECK_EQ(r::description(L"It says John Smith, then stops", two), "It says <hidden> then stops");
    CHECK_EQ(r::description(L"John drew a smith", two), "John drew a smith");
}

CM_TEST(problem_report, private_things_are_found_with_text_around_them) {
    for (const auto* text : {L"key=DEADBEEF-CAFE" L"-1234-8000-AABBCCDDEEFF12345678-ABCD-9876-ABCD-123456789ABC",
                             L"\"DEADBEEF-CAFE" L"-1234-8000-AABBCCDDEEFF12345678-ABCD-9876-ABCD-123456789ABC\"",
                             L"(Star.9876)", L"account:Star.9876:", L"(192.168.1.1)", L"192.168.1.1:8080", L"[2001:db8::8]",
                             L"fe80::1", L"<somebody@example.org>", L"(www.example.com)"})
        CHECK_EQ(r::description(text, roots), "<hidden>");
    for (const auto* text : {L"path=C:/Users" L"/Other/x y", L"[C:/Users" L"/Other/x]", L"at:C:/Users" L"/Other", L"file:///C:/Users" L"/Other/x",
                             L"out=//OtherPC/Share/x", L"</home/other/x>"})
        CHECK_EQ(r::description(text, roots), "<user folder>");
    CHECK_EQ(r::description(L"path=c:/program files/castlemist/x", roots), "<app folder>");
}

CM_TEST(problem_report, a_note_keeps_what_helps) {
    for (const auto* text : {L"The raptor (file 153245) turns white on/off, see &[AgHCAAAA].", L"Version 0.6.3 at 12:30:45, 1.2345 times",
                             L"Driver 31.0.15.3640 and/or map 15 (base 1234567)",
                             L"Export Raw / Decompressed, 3:/4, passwords? the account window; key bindings; guild name"}) {
        const std::wstring_view s(text);
        CHECK_EQ(r::description(s, roots), std::string(s.begin(), s.end()));
    }
    CHECK_EQ(r::description(L"Gr\u00FCn\nund wei\u00DF", roots), "Gr\xC3\xBCn und wei\xC3\x9F");
    // A short user name hides itself alone, not the words it is in.
    CHECK_EQ(r::description(L"Al: the Alps", {{}, {}, {}, {L"al"}}), "<hidden> the Alps");
    CHECK(r::description(std::wstring(3000, L'a'), roots).ends_with(" <cut>"));
}

CM_TEST(problem_report, secrets_and_personal_data_do_not_enter_notes_or_errors) {
    for (const auto* text : {L"DEADBEEF-CAFE" L"-1234-8000-AABBCCDDEEFF-12345678-ABCD-9876-ABCD-123456789ABC",
                             L"Star.9876,", L"somebody@example.org", L"192.168.1.1", L"2001:db8::8", L"https://private.example.com/",
                             L"password: one two", L"Password = one two", L"(C:/Users" L"/Other/x y)", L"\\\\OtherPC\\Share\\Secret Folder"}) {
        const auto clean = r::description(text, roots);
        CHECK(clean == "<hidden>" || clean == "<user folder>");
        r::notice(text, MB_ICONWARNING);
        r::notice(text, MB_ICONERROR);
        const auto log = r::recent_problems();
        CHECK(log.find(std::string(text, text + wcslen(text))) == std::string::npos);
    }
}

CM_TEST(problem_report, last_ten_only_and_no_raw_text) {
    for (int i = 0; i < 10; ++i) r::status(L"Error: could not read file PRIVATE");
    r::notice(L"Missing texture PRIVATE", MB_ICONWARNING);
    r::notice(L"PRIVATE", MB_ICONINFORMATION);
    const auto log = r::recent_problems();
    CHECK_EQ(std::count(log.begin(), log.end(), '\n'), 10);
    CHECK(log.ends_with("Warning: texture - missing\n"));
    CHECK(log.starts_with("Error: file - operation failed\n"));
    CHECK(log.find("PRIVATE") == log.npos);
}

CM_TEST(problem_report, a_simulated_fault_unwinds_without_crashing_the_test) {
    // Exercise the installed filter just as Windows would, with a real context.
    // Give it its own destination, and restore the process hooks before assertions.
    const auto dir = fs::temp_directory_path() / ("cm-fault-" + std::to_string(GetCurrentProcessId()));
    CHECK(fs::create_directory(dir));
    wchar_t old[32768]{};
    const DWORD n = GetEnvironmentVariableW(L"CASTLEMIST_KEY_DIR", old, std::size(old));
    CHECK(n < std::size(old));
    CHECK(SetEnvironmentVariableW(L"CASTLEMIST_KEY_DIR", dir.c_str()));
    auto saved = SetUnhandledExceptionFilter(nullptr);
    r::install_crash_handler();
    auto filter = SetUnhandledExceptionFilter(saved);
    auto on_abort = std::signal(SIGABRT, SIG_DFL);
    auto folder = r::crash_folder();
    SetEnvironmentVariableW(L"CASTLEMIST_KEY_DIR", n ? old : nullptr);
    CHECK(filter != nullptr);
#if defined(_M_X64) || defined(__x86_64__)
    CONTEXT context{};
    RtlCaptureContext(&context);
    EXCEPTION_RECORD fault{};
    fault.ExceptionCode = EXCEPTION_ACCESS_VIOLATION;
    fault.ExceptionAddress = reinterpret_cast<void*>(context.Rip);
    EXCEPTION_POINTERS ex{&fault, &context};
    filter(&ex);
    const auto text = r::last_crash(folder);
    CHECK(text.starts_with("Exception 0xc0000005\ncastlemist.exe+0x"));
    CHECK(std::count(text.begin(), text.end(), '\n') >= 3);
    CHECK(text.find_first_of("\\/:") == text.npos);
    CHECK(r::take_crash_notice(folder));
    CHECK(on_abort != SIG_DFL);
    CHECK(on_abort != SIG_ERR);
    fs::remove(folder / L"problem-last.bin");
#endif
    fs::remove(folder);
    fs::remove(dir);
}

CM_TEST(problem_report, crash_is_numeric_only_and_claimed_once) {
    const auto dir = fs::temp_directory_path() / ("cm-report-" + std::to_string(GetCurrentProcessId()));
    CHECK(fs::create_directory(dir));
    const auto path = dir / L"problem-new.bin";
    std::array<uint32_t, 3 + 32 * 2> record{0x314d5043, 0xc0000005, 2, 1, 0x123, 2, 0x456};
    auto write = [&] { std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(record.data()), sizeof record); };
    write();
    const auto text = r::last_crash(dir);
    CHECK_EQ(text, "Exception 0xc0000005\ncastlemist.exe+0x123\nntdll.dll+0x456\n");
    CHECK(r::take_crash_notice(dir));
    CHECK(!r::take_crash_notice(dir));
    CHECK_EQ(r::last_crash(dir), text);
    write();
    CHECK(r::take_crash_notice(dir));
    record[2] = UINT32_MAX;
    write();
    CHECK(!r::take_crash_notice(dir));
    CHECK_EQ(r::last_crash(dir), text);
    fs::remove(path);
    fs::remove(dir / L"problem-last.bin");
    fs::remove(dir);
}
