/// @file
/// @brief castlemist/addon/run.h.

#include "castlemist/addon/run.h"

#include "castlemist/addon/folders.h"
#include "castlemist/core/long_path.h"
#include "castlemist/core/packfile.h"
#include "castlemist/core/process_run.h"
#include "castlemist/db/sniff.h"

#include <nlohmann/json.hpp>

#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cwctype>
#include <fstream>
#include <mutex>
#include <random>
#include <thread>

namespace castlemist::addon {
namespace {

namespace fs = std::filesystem;
using nlohmann::json;
using Clock = std::chrono::steady_clock;

constexpr size_t kSaidMost = 8 * 1024;
constexpr wchar_t kRunPrefix[] = L"run-";

std::string utf8(const fs::path& p) {
    const std::u8string s = p.u8string();
    return {s.begin(), s.end()};
}
fs::path path_of(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::wstring variable(const wchar_t* name) {
    std::wstring v(GetEnvironmentVariableW(name, nullptr, 0), L'\0');
    if (!v.empty()) v.resize(GetEnvironmentVariableW(name, v.data(), static_cast<DWORD>(v.size())));
    return v;
}

bool is_file(const fs::path& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool write_file(const fs::path& path, const void* data, size_t size) {
    std::ofstream out(core::long_path(path), std::ios::binary);
    out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    out.close();
    return !out.fail();
}

/// The folder of one run. What an earlier run could not delete (Castlemist was ended in the
/// middle of it) goes when a day has passed.
fs::path make_run_folder(const fs::path& temp) {
    std::error_code ec;
    const fs::path root = (temp.empty() ? fs::temp_directory_path(ec) : temp) / L"castlemist-addons";
    fs::create_directories(root, ec);
    const DWORD a = GetFileAttributesW(core::long_path(root).c_str());
    if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY) || (a & FILE_ATTRIBUTE_REPARSE_POINT)) return {};
    FILETIME now_time;
    GetSystemTimeAsFileTime(&now_time);
    const auto ticks = [](const FILETIME& t) { return (static_cast<uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    std::vector<fs::path> old;
    WIN32_FIND_DATAW d;
    if (const HANDLE find = FindFirstFileW((core::long_path(root) / (std::wstring(kRunPrefix) + L"*")).c_str(), &d); find != INVALID_HANDLE_VALUE) {
        do {
            if (ticks(d.ftLastWriteTime) + 24ull * 3600 * 10'000'000 < ticks(now_time)) old.push_back(root / d.cFileName);
        } while (FindNextFileW(find, &d));
        FindClose(find);
    }
    for (const fs::path& p : old) remove_tree(p);
    std::random_device random;
    for (int attempt = 0; attempt < 20; ++attempt) {
        const uint64_t number = (static_cast<uint64_t>(random()) << 32) | random();
        const fs::path run = root / (kRunPrefix + std::to_wstring(number));
        if (CreateDirectoryW(core::long_path(run).c_str(), nullptr)) return run;
    }
    return {};
}

struct RunFolder {
    fs::path path;
    ~RunFolder() {
        if (!path.empty()) remove_tree(path);
    }
};

/// The end of what a program printed, as text.
class Said {
public:
    void add(const std::string& bytes) {
        const std::lock_guard<std::mutex> lock(mutex_);
        text_ += bytes;
        if (text_.size() > 4 * kSaidMost) text_.erase(0, text_.size() - kSaidMost);
    }
    std::string text() {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (text_.size() > kSaidMost) text_.erase(0, text_.size() - kSaidMost);
        std::string out = clean_text(text_);
        while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
        return out;
    }

private:
    std::mutex mutex_;
    std::string text_;
};

std::string language_name(const std::string& with) {
    return with == "python" ? "Python" : with == "node" ? "Node.js" : with == "java" ? "Java" : ".NET";
}

} // namespace

std::vector<std::pair<std::string, std::string>> clean_environment(const fs::path& temp) {
    // A list of what goes through, not of what does not: a password in a variable nobody here
    // knows of stays behind. USERPROFILE and APPDATA are not in it.
    static constexpr const wchar_t* kNames[] = {
        L"SystemRoot", L"SystemDrive", L"windir", L"ComSpec", L"PATH", L"PATHEXT", L"OS", L"NUMBER_OF_PROCESSORS",
        L"PROCESSOR_ARCHITECTURE", L"PROCESSOR_IDENTIFIER", L"PROCESSOR_LEVEL", L"PROCESSOR_REVISION", L"ProgramData",
        L"ProgramFiles", L"ProgramFiles(x86)", L"ProgramW6432", L"CommonProgramFiles", L"CommonProgramFiles(x86)",
        L"CommonProgramW6432", L"JAVA_HOME", L"DOTNET_ROOT"};
    std::vector<std::pair<std::string, std::string>> out;
    for (const wchar_t* name : kNames)
        if (const std::wstring v = variable(name); !v.empty()) out.emplace_back(utf8(name), utf8(v));
    out.emplace_back("TEMP", utf8(temp));
    out.emplace_back("TMP", utf8(temp));
    out.emplace_back("PYTHONUTF8", "1");
    out.emplace_back("PYTHONDONTWRITEBYTECODE", "1");
    return out;
}

fs::path find_language(const std::string& with) {
    std::vector<fs::path> path;
    const std::wstring all = variable(L"PATH");
    for (size_t at = 0; at <= all.size();) {
        const size_t end = std::min(all.find(L';', at), all.size());
        std::wstring one = all.substr(at, end - at);
        std::erase(one, L'"');
        at = end + 1;
        std::wstring low = one;
        std::transform(low.begin(), low.end(), low.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
        // The Store's stand-ins only tell the user to install the program.
        if (fs::path(one).is_absolute() && low.find(L"\\windowsapps") == std::wstring::npos) path.emplace_back(one);
    }
    const auto on_path = [&path](const wchar_t* name) {
        for (const fs::path& p : path)
            if (is_file(p / name)) return p / name;
        return fs::path();
    };
    if (with == "node") return on_path(L"node.exe");
    if (with == "java") return on_path(L"java.exe");
    if (with == "dotnet") return on_path(L"dotnet.exe");
    if (with != "python") return {};
    if (const fs::path p = on_path(L"python.exe"); !p.empty()) return p;
    const fs::path local = variable(L"LOCALAPPDATA"), windows = variable(L"SystemRoot");
    // python.org's installer leaves PATH alone unless it is asked not to.
    if (local.is_absolute()) {
        std::error_code ec;
        std::vector<fs::path> found;
        for (fs::directory_iterator it(local / "Programs" / "Python", ec), end; !ec && it != end; it.increment(ec))
            if (is_file(it->path() / L"python.exe")) found.push_back(it->path() / L"python.exe");
        std::sort(found.begin(), found.end(), [](const fs::path& a, const fs::path& b) {   // Python39 before Python311
            const auto &x = a.native(), &y = b.native();
            return x.size() != y.size() ? x.size() < y.size() : x < y;
        });
        if (!found.empty()) return found.back();
    }
    if (windows.is_absolute() && is_file(windows / L"py.exe")) return windows / L"py.exe";
    return {};
}

std::string request_json(const Request& request, const fs::path& file, const fs::path& answer) {
    const FileFacts facts = facts_of(request.bytes);
    json chunks = json::array();
    if (facts.type == "packfile")
        for (const db::PayloadChunk& c : db::payload_chunks(request.bytes)) chunks.push_back({{"name", c.fourcc}, {"size", c.size}, {"version", c.version}});
    const json j = {{"contract", kContract},
                    {"file", utf8(file)},
                    {"answer", utf8(answer)},
                    {"size", request.bytes.size()},
                    {"base_id", request.base_id},
                    {"file_ids", request.file_ids},
                    {"type", facts.type},
                    {"code", facts.code},
                    {"chunks", chunks}};
    return j.dump(2, ' ', false, json::error_handler_t::replace) + "\n";
}

Outcome run(const fs::path& folder, const std::string& switched_on, const Request& request, const Limits& limits, const std::atomic<bool>* stop,
            const fs::path& temp) {
    Outcome out;
    const auto failed = [&out](std::string why) {
        out.error = std::move(why);
        return std::move(out);
    };
    const RunFolder made{make_run_folder(temp)};
    const fs::path& here = made.path;
    if (here.empty()) return failed("No folder for the add-on could be made in your temp folder.");

    std::string why;
    const std::string now = fingerprint(folder, why, here / "addon");
    if (now.empty()) return failed(why);
    if (!switched_on.empty() && now != switched_on) {
        out.changed = true;
        return failed("Its files changed after you switched it on, so it is off again. Nothing was started.");
    }
    // From here on only the copy counts.
    const Listed addon = look_at(here / "addon", nullptr);
    if (addon.state == State::Broken || !addon.manifest) return failed(addon.why);
    const Manifest& m = *addon.manifest;

    std::error_code ec;
    fs::create_directory(here / "answer", ec);
    if (!ec) fs::create_directory(here / "temp", ec);
    const std::string asked = request_json(request, here / "file.bin", here / "answer");
    if (ec || !write_file(here / "file.bin", request.bytes.data(), request.bytes.size()) || !write_file(here / "request.json", asked.data(), asked.size()))
        return failed("The file could not be written for the add-on. Is the disk full?");

    const fs::path program = (here / "addon" / path_of(m.program)).make_preferred();
    fs::path exe = program;
    std::vector<std::string> args;
    if (!m.with.empty()) {
        exe = find_language(m.with);
        if (exe.empty()) return failed("It needs " + language_name(m.with) + ", and that is not installed on this PC.");
        if (m.with == "java") args.push_back("-jar");
        args.push_back(utf8(program));
    }
    args.insert(args.end(), m.args.begin(), m.args.end());
    args.push_back(utf8(here / "request.json"));

    core::RunOptions options;
    options.contained = true;
    options.memory_limit = limits.memory;
    options.process_limit = limits.processes;
    options.environment = clean_environment(here / "temp");
    Said said;
    int exit_code = -1;
    std::string follow_error;
    core::RunSink sink;
    sink.output = [&said](bool, std::string bytes) { said.add(bytes); };
    sink.done = [&](int code, bool, double, std::string error) {
        exit_code = code;
        follow_error = std::move(error);
    };
    const uint64_t before = tree_size(here, limits.files + kFolderFilesMost).bytes;
    const double most_seconds = limits.seconds > 0 ? limits.seconds : m.seconds;
    std::string ended_for;
    {
        core::ProcessRun process;   // after what its sink writes to
        if (stop && stop->load()) {
            out.stopped = true;
            return failed("Stopped.");
        }
        const auto start = Clock::now();
        const auto passed = [&start] { return std::chrono::duration<double>(Clock::now() - start).count(); };
        if (!process.start(exe, args, here, std::move(sink), why, options)) return failed("The add-on could not be started: " + why);
        double looked = 0;
        while (process.running()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            if (stop && stop->load()) out.stopped = true, ended_for = "Stopped.";
            else if (passed() > most_seconds) ended_for = "It took longer than " + std::to_string(static_cast<int>(std::max(1.0, most_seconds))) + " seconds, so it was ended.";
            else if (passed() - looked > 0.25) {
                const TreeSize size = tree_size(here, limits.files + kFolderFilesMost);
                looked = passed();
                if (size.bytes > before + limits.written || size.files >= limits.files + kFolderFilesMost) ended_for = "It wrote too much, so it was ended.";
            }
            if (!ended_for.empty()) {
                process.cancel();
                break;
            }
        }
        process.wait();
        out.seconds = passed();
    }
    out.said = said.text();
    if (!ended_for.empty()) return failed(ended_for);
    if (!follow_error.empty()) return failed("The add-on could not be followed: " + follow_error);
    if (static_cast<uint32_t>(exit_code) >= 0xC0000000u) return failed("The add-on crashed.");
    if (exit_code != 0) return failed("The add-on ended with an error (number " + std::to_string(exit_code) + ").");
    const TreeSize size = tree_size(here, limits.files + kFolderFilesMost);
    if (size.bytes > before + limits.written || size.files >= limits.files + kFolderFilesMost) return failed("It wrote too much.");

    out.answer = read_answer(here / "answer");
    out.ok = !out.answer.parts.empty();
    if (!out.ok) {
        out.error = "The add-on left no answer that can be shown.";
        for (const std::string& n : out.answer.notes) out.error += " " + n;
    }
    return out;
}

} // namespace castlemist::addon
