/// @file
/// @brief ProcessRun and bundled_program (castlemist/ui/shell_cli.h): one child
///        process from an executable path and an argument vector.
///
/// CreateProcessW gets the executable's full path as lpApplicationName, so no
/// search path and no shell is involved, and a command line built by
/// quote_argument from the vector, so every argument arrives as it was given.
/// The child has no console window, reads nothing (NUL), inherits only its three
/// standard handles, and sits in a job object that ends it and everything it
/// started when the run is cancelled or this object goes away.

#include "castlemist/ui/shell_cli.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

namespace castlemist::ui::shell {
namespace {

std::wstring wide(std::string_view utf8) {
    if (utf8.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(std::max(n, 0)), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

std::string narrow(std::wstring_view w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(std::max(n, 0)), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::string last_error_text(const char* what) {
    const DWORD code = GetLastError();
    wchar_t buf[512] = L"";
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0, buf, 512, nullptr);
    std::wstring text = buf;
    while (!text.empty() && (text.back() == L'\r' || text.back() == L'\n' || text.back() == L' ')) text.pop_back();
    return std::string(what) + ": " + narrow(text) + " (" + std::to_string(code) + ")";
}

struct Handle {
    HANDLE h = nullptr;
    Handle() = default;
    explicit Handle(HANDLE x) : h(x) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { reset(); }
    void reset(HANDLE x = nullptr) {
        if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
        h = x;
    }
    explicit operator bool() const { return h && h != INVALID_HANDLE_VALUE; }
};

/// A pipe whose write end a child may inherit.
bool make_pipe(Handle& read, Handle& write) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE r = nullptr, w = nullptr;
    if (!CreatePipe(&r, &w, &sa, 1 << 16)) return false;
    SetHandleInformation(r, HANDLE_FLAG_INHERIT, 0);
    read.reset(r);
    write.reset(w);
    return true;
}

void pump(HANDLE pipe, bool is_stderr, const RunSink& sink) {
    char buf[8192];
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(pipe, buf, sizeof buf, &got, nullptr) || got == 0) break;
        if (sink.output) sink.output(is_stderr, std::string(buf, got));
    }
}

} // namespace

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

struct ProcessRun::Impl {
    std::thread waiter;
    std::mutex mutex;          ///< guards process and job against cancel()
    Handle process, job;
    std::atomic<bool> running{false};
    std::atomic<bool> cancelled{false};
};

ProcessRun::ProcessRun() : d(std::make_unique<Impl>()) {}

ProcessRun::~ProcessRun() {
    cancel();
    wait();
}

bool ProcessRun::running() const { return d->running.load(); }

void ProcessRun::wait() {
    if (d->waiter.joinable()) d->waiter.join();
}

void ProcessRun::cancel() {
    std::lock_guard<std::mutex> lock(d->mutex);
    if (!d->running.load()) return;
    d->cancelled.store(true);
    // The job ends the program and everything it started (Blender under an export).
    if (!d->job || !TerminateJobObject(d->job.h, 1)) {
        if (d->process) TerminateProcess(d->process.h, 1);
    }
}

bool ProcessRun::start(const std::filesystem::path& exe, const std::vector<std::string>& args, const std::filesystem::path& cwd,
                       RunSink sink, std::string& error) {
    if (d->running.load()) {
        error = "a run is already going";
        return false;
    }
    wait();
    std::error_code ec;
    if (exe.empty() || !std::filesystem::is_regular_file(exe, ec)) {
        error = "the program is not there: " + narrow(exe.wstring());
        return false;
    }

    Handle out_r, out_w, err_r, err_w;
    if (!make_pipe(out_r, out_w) || !make_pipe(err_r, err_w)) {
        error = last_error_text("could not make the output pipes");
        return false;
    }
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    Handle nul(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr));
    if (!nul) {
        error = last_error_text("could not open NUL");
        return false;
    }

    // argv[0] is the program's file name; the rest is the vector, quoted one by one.
    std::vector<std::string> argv;
    argv.push_back(narrow(exe.filename().wstring()));
    argv.insert(argv.end(), args.begin(), args.end());
    std::wstring command_line = wide(join_command_line(argv));
    command_line.push_back(L'\0');  // CreateProcessW may write to it

    // Only the three standard handles are inherited, whatever else this process holds.
    HANDLE inherit[3] = {nul.h, out_w.h, err_w.h};
    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
    std::vector<unsigned char> attr_store(attr_size);
    auto* attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_store.data());
    if (!InitializeProcThreadAttributeList(attrs, 1, 0, &attr_size) ||
        !UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof inherit, nullptr, nullptr)) {
        error = last_error_text("could not prepare the program's handles");
        return false;
    }
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = nul.h;
    si.StartupInfo.hStdOutput = out_w.h;
    si.StartupInfo.hStdError = err_w.h;
    si.lpAttributeList = attrs;

    Handle job(CreateJobObjectW(nullptr, nullptr));
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job.h, JobObjectExtendedLimitInformation, &limits, sizeof limits);
    }

    PROCESS_INFORMATION pi{};
    const std::wstring exe_w = exe.wstring(), cwd_w = cwd.wstring();
    const BOOL ok = CreateProcessW(exe_w.c_str(), command_line.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT,
                                   nullptr, cwd_w.empty() ? nullptr : cwd_w.c_str(), &si.StartupInfo, &pi);
    const std::string create_error = ok ? std::string() : last_error_text("could not start the program");
    DeleteProcThreadAttributeList(attrs);
    if (!ok) {
        error = create_error;
        return false;
    }
    // In the job before it runs a single instruction. Without a job (a failure here
    // is not fatal) cancel ends the program alone.
    if (job && !AssignProcessToJobObject(job.h, pi.hProcess)) job.reset();
    {
        std::lock_guard<std::mutex> lock(d->mutex);
        d->process.reset(pi.hProcess);
        d->job.reset(job.h);
        job.h = nullptr;
        d->cancelled.store(false);
        d->running.store(true);
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    // The child holds the write ends now; ours go, so the readers see the end.
    out_w.reset();
    err_w.reset();

    const auto started = std::chrono::steady_clock::now();
    HANDLE out_read = out_r.h, err_read = err_r.h;
    out_r.h = nullptr;
    err_r.h = nullptr;
    d->waiter = std::thread([this, out_read, err_read, started, sink = std::move(sink)] {
        Handle out_pipe(out_read), err_pipe(err_read);
        std::thread err_thread([&] { pump(err_pipe.h, true, sink); });
        pump(out_pipe.h, false, sink);
        err_thread.join();
        WaitForSingleObject(d->process.h, INFINITE);
        DWORD code = 1;
        std::string run_error;
        if (!GetExitCodeProcess(d->process.h, &code)) run_error = last_error_text("could not read the exit code");
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        const bool was_cancelled = d->cancelled.load();
        {
            std::lock_guard<std::mutex> lock(d->mutex);
            d->running.store(false);
            d->process.reset();
            d->job.reset();
        }
        if (sink.done) sink.done(static_cast<int>(code), was_cancelled, seconds, run_error);
    });
    return true;
}

} // namespace castlemist::ui::shell
