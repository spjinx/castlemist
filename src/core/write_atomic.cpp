/// @file
/// @brief write_atomic (core/write_atomic.h, contract K8a): one checked step
/// sequence (run_write_atomic) shared by the path writer here and the
/// handle-relative writer in exportgltf/owned_dir.cpp.
#include "castlemist/core/write_atomic.h"

#include "castlemist/core/long_path.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <cstdint>
#include <memory>
#include <mutex>
#include <cstdio>
#include <exception>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace castlemist::core {

namespace fs = std::filesystem;

namespace {

std::string shown(const fs::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

constexpr unsigned kNameAttempts = 16;

using FaultHook = std::function<unsigned long(AtomicStep, const std::string&)>;

std::mutex& hook_mutex() {
    static std::mutex m;
    return m;
}

std::shared_ptr<const FaultHook>& hook_slot() {
    static std::shared_ptr<const FaultHook> h;
    return h;
}

std::shared_ptr<const FaultHook> current_hook() {
    std::lock_guard<std::mutex> lock(hook_mutex());
    return hook_slot();
}

std::error_code os_error(unsigned long code) {
#ifdef _WIN32
    return std::error_code(static_cast<int>(code), std::system_category());
#else
    return std::error_code(static_cast<int>(code), std::generic_category());
#endif
}

} // namespace

void set_write_atomic_fault_hook(std::function<unsigned long(AtomicStep, const std::string&)> hook) {
    std::lock_guard<std::mutex> lock(hook_mutex());
    hook_slot() = hook ? std::make_shared<const FaultHook>(std::move(hook)) : nullptr;
}

namespace detail {

std::string temp_tag(unsigned attempt) {
    static std::atomic<uint64_t> seq{0};
#ifdef _WIN32
    const uint64_t pid = GetCurrentProcessId();
#else
    const uint64_t pid = static_cast<uint64_t>(getpid());
#endif
    const uint64_t t = static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    return ".tmp-" + std::to_string(pid) + "-" + std::to_string(seq.fetch_add(1)) + "-" +
           std::to_string((t + attempt) & 0xFFFFFFu);
}

std::wstring temp_name(const std::wstring& name, unsigned attempt) {
    const std::string tag = temp_tag(attempt);
    if (name.size() + tag.size() <= 255) return name + std::wstring(tag.begin(), tag.end());
    // Too long beside this name (review A11): a short name of its own, mixed
    // from the same sources; exclusive creation settles any collision.
    uint64_t h = 0xCBF29CE484222325ull;
    for (char c : tag) h = (h ^ static_cast<unsigned char>(c)) * 0x100000001B3ull;
    for (wchar_t c : name) h = (h ^ static_cast<uint64_t>(c)) * 0x100000001B3ull;
    wchar_t buf[24];
    std::swprintf(buf, sizeof buf / sizeof buf[0], L".%016llx.tmp", static_cast<unsigned long long>(h));
    return buf;
}

bool run_write_atomic(const std::string& target_shown, const void* data, size_t size, AtomicOps& ops,
                      std::string& error, bool* published) {
    error.clear();
    if (published) *published = false;
    const std::shared_ptr<const FaultHook> hook = current_hook();
    // The seam: a non-zero code fails @p step without doing it.
    const auto injected = [&](AtomicStep step) -> std::error_code {
        if (!hook) return {};
        const unsigned long code = (*hook)(step, ops.temp_shown ? ops.temp_shown() : std::string());
        return code ? os_error(code) : std::error_code();
    };
    const auto fail = [&](const char* step, const std::error_code& ec) {
        error = std::string(step) + " " + target_shown + ": " + ec.message() + ops.why;
        return false;
    };

    // Create: before it there is no temporary file to own.
    bool created = false;
    for (unsigned attempt = 0; attempt < kNameAttempts && !created; ++attempt) {
        bool collision = false;
        std::error_code ec = injected(AtomicStep::Create);
        if (!ec) ec = ops.create(attempt, collision);
        if (ec) return fail("cannot create a temporary file for", ec);
        created = !collision;
    }
    if (!created) return fail("cannot create a temporary file for", std::make_error_code(std::errc::file_exists));

    // From here the temporary file is ours: a failure, or an exception out of
    // an operation, removes it (checked), and a removal that fails is named.
    struct TempGuard {
        AtomicOps& ops;
        const std::function<std::error_code(AtomicStep)>& injected;
        bool armed = true;
        /// Remove the temp; empty, or why it is still there.
        std::string cleanup() {
            armed = false;
            const std::string tmp = ops.temp_shown ? ops.temp_shown() : std::string();
            std::error_code ec = injected(AtomicStep::Cleanup);
            if (ec) {
                ops.release();
            } else {
                ec = ops.remove_temp();
            }
            if (!ec) return {};
            return "; the temporary file " + tmp + " could not be removed (" + ec.message() + ") and is left behind";
        }
        ~TempGuard() {
            if (!armed) return;
            try {
                cleanup();
            } catch (...) {
            }
        }
    };
    const std::function<std::error_code(AtomicStep)> inj = injected;
    TempGuard guard{ops, inj};
    const auto abandon = [&](const char* step, const std::error_code& ec) {
        fail(step, ec);
        if (std::string_view(step) == "cannot replace" && ec == std::errc::permission_denied)
            error += " (is it open in another program, or read-only?)";
        error += guard.cleanup();
        return false;
    };

    const auto* p = static_cast<const unsigned char*>(data);
    for (size_t left = size; left > 0;) {
        size_t wrote = 0;
        std::error_code ec = injected(AtomicStep::Write);
        if (!ec) ec = ops.write(p, std::min<size_t>(left, size_t(1) << 30), wrote);
        if (!ec && wrote == 0) ec = std::make_error_code(std::errc::io_error);
        if (ec) return abandon("cannot write", ec);
        p += wrote;
        left -= wrote;
    }
    if (std::error_code ec = injected(AtomicStep::Flush); ec || (ec = ops.flush())) return abandon("cannot flush", ec);
    // The caller's hook (WriteAtomicOptions::before_replace): an exception
    // removes the temporary file and propagates; when the removal fails, the
    // error names the file left behind and nests the original.
    const auto staged = [&]() {
        if (!ops.before_replace) return;
        try {
            ops.before_replace();
        } catch (const std::exception& ex) {
            const std::string left = guard.cleanup();
            if (left.empty()) throw;
            std::throw_with_nested(std::runtime_error("staging " + target_shown + " failed: " + ex.what() + left));
        } catch (...) {
            const std::string left = guard.cleanup();
            if (left.empty()) throw;
            std::throw_with_nested(
                std::runtime_error("staging " + target_shown + " failed with a non-standard exception" + left));
        }
    };
    if (!ops.publishBeforeClose) {
        if (std::error_code ec = injected(AtomicStep::Close); ec || (ec = ops.close())) return abandon("cannot close", ec);
        staged();
        if (std::error_code ec = injected(AtomicStep::Replace); ec || (ec = ops.publish()))
            return abandon("cannot replace", ec);
    } else {
        staged();
        if (std::error_code ec = injected(AtomicStep::Replace); ec || (ec = ops.publish()))
            return abandon("cannot replace", ec);
        guard.armed = false;   // published: the temporary name is gone
        if (published) *published = true;
        if (std::error_code ec = injected(AtomicStep::Close); ec || (ec = ops.close())) {
            ops.release();
            return fail("cannot close (after publishing)", ec);
        }
    }
    guard.armed = false;
    if (published) *published = true;
    return true;
}

} // namespace detail

#ifdef _WIN32

namespace {

/// Why an ERROR_ACCESS_DENIED rename onto @p p cannot succeed by waiting, or ""
/// when it may (skillfx review R5, moved here with its writer). A read-only
/// file or a directory refuses for good. Otherwise probe @p p the way the
/// rename needs it: opened for DELETE with full sharing, it is refused only by
/// its security (neither its DACL grants DELETE nor its folder
/// FILE_DELETE_CHILD). That probe also fails while a delete is pending, which
/// is transient, so the denial counts as permanent only when @p p still opens
/// for FILE_READ_ATTRIBUTES (a delete-pending file does not).
std::string permanent_denial(const fs::path& p) {
    const DWORD attrs = GetFileAttributesW(p.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DIRECTORY)))
        return "the destination is read-only or a directory";
    constexpr DWORD kShare = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    HANDLE h = CreateFileW(p.c_str(), DELETE, kShare, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
        return {};
    }
    if (GetLastError() != ERROR_ACCESS_DENIED) return {};
    h = CreateFileW(p.c_str(), FILE_READ_ATTRIBUTES, kShare, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT,
                    nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    CloseHandle(h);
    return "the destination's permissions do not allow replacing it";
}

/// R10 (WriteAtomicOptions::keep_security): the DACL of the file being
/// replaced, put on its replacement before any byte is written.
class TargetDacl {
public:
    TargetDacl() = default;
    TargetDacl(const TargetDacl&) = delete;
    TargetDacl& operator=(const TargetDacl&) = delete;
    ~TargetDacl() {
        if (sd_) LocalFree(sd_);
    }

    /// Read @p p's DACL; 0 when read or when @p p does not exist (nothing to keep).
    DWORD read(const fs::path& p) {
        HANDLE f = CreateFileW(p.c_str(), READ_CONTROL, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (f == INVALID_HANDLE_VALUE) {
            const DWORD e = GetLastError();
            return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? 0 : e;
        }
        const DWORD e = GetSecurityInfo(f, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &dacl_,
                                        nullptr, &sd_);
        CloseHandle(f);
        if (e != ERROR_SUCCESS) return e;
        SECURITY_DESCRIPTOR_CONTROL ctl = 0;
        DWORD rev = 0;
        if (!GetSecurityDescriptorControl(sd_, &ctl, &rev)) return GetLastError();
        protected_ = (ctl & SE_DACL_PROTECTED) != 0;
        present_ = true;
        return 0;
    }
    bool present() const { return present_; }
    /// Set the DACL read on @p h (opened with WRITE_DAC); 0 on success or when
    /// there is nothing to keep. A protected DACL stays protected; otherwise
    /// the folder's inheritable entries apply as they did to the target (the
    /// temporary file is in the same folder).
    DWORD apply(HANDLE h) const {
        if (!present_) return 0;
        const SECURITY_INFORMATION what =
            DACL_SECURITY_INFORMATION |
            (protected_ ? PROTECTED_DACL_SECURITY_INFORMATION : UNPROTECTED_DACL_SECURITY_INFORMATION);
        return SetSecurityInfo(h, SE_FILE_OBJECT, what, nullptr, nullptr, dacl_, nullptr);
    }

private:
    PSECURITY_DESCRIPTOR sd_ = nullptr;
    PACL dacl_ = nullptr;   // inside sd_ (may be null: a NULL DACL)
    bool protected_ = false, present_ = false;
};

/// KEY1 (WriteAtomicOptions::owner_only): a security descriptor whose DACL is
/// protected and grants full access to the current user and SYSTEM only.
class OwnerOnlySecurity {
public:
    OwnerOnlySecurity() = default;
    OwnerOnlySecurity(const OwnerOnlySecurity&) = delete;
    OwnerOnlySecurity& operator=(const OwnerOnlySecurity&) = delete;
    ~OwnerOnlySecurity() {
        if (sd_) LocalFree(sd_);
    }

    /// Build it for the user this process runs as; 0 on success.
    DWORD build() {
        HANDLE tok = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return GetLastError();
        DWORD n = 0;
        GetTokenInformation(tok, TokenUser, nullptr, 0, &n);
        std::vector<unsigned char> buf(n ? n : 1);
        DWORD e = 0;
        LPWSTR sid = nullptr;
        if (!n || !GetTokenInformation(tok, TokenUser, buf.data(), n, &n) ||
            !ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid, &sid))
            e = GetLastError();
        CloseHandle(tok);
        if (e) return e;
        const std::wstring sddl = L"D:P(A;;FA;;;" + std::wstring(sid) + L")(A;;FA;;;SY)";
        LocalFree(sid);
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd_, nullptr))
            return GetLastError();
        sa_.nLength = sizeof sa_;
        sa_.lpSecurityDescriptor = sd_;
        sa_.bInheritHandle = FALSE;
        return 0;
    }
    /// For CreateFileW; null when not built (the folder's defaults apply).
    SECURITY_ATTRIBUTES* attributes() { return sd_ ? &sa_ : nullptr; }

private:
    PSECURITY_DESCRIPTOR sd_ = nullptr;
    SECURITY_ATTRIBUTES sa_{};
};

} // namespace

bool write_atomic(const fs::path& target, const void* data, size_t size, std::string& error,
                  const WriteAtomicOptions& options, bool* published) {
    error.clear();
    if (published) *published = false;
    if (target.empty() || !target.has_filename()) {
        error = "write_atomic: no file name in \"" + shown(target) + "\"";
        return false;
    }
    const fs::path lt = long_path(target, true);
    HANDLE h = INVALID_HANDLE_VALUE;
    fs::path tmp;
    const auto win = [](DWORD e) { return std::error_code(static_cast<int>(e), std::system_category()); };
    // R10 (keep_security): the target's DACL, read once before the temporary file exists.
    TargetDacl keep;
    // KEY1 (owner_only): the user-and-SYSTEM DACL, given to the temporary file as it is created.
    OwnerOnlySecurity owner;
    if (options.owner_only) {
        if (const DWORD e = owner.build()) {
            error = "cannot create " + shown(target) + ": cannot build its owner-only security: " +
                    win(e).message();
            return false;
        }
    } else if (options.keep_security) {
        if (const DWORD e = keep.read(lt)) {
            error = "cannot read the security of " + shown(target) + ": " + win(e).message();
            return false;
        }
    }
    detail::AtomicOps ops;
    // R8-4: the temporary file is renamed and, after a failure, removed through
    // the handle that created it (DELETE access, no sharing), never by name, so
    // whatever else might appear under the temporary name is never touched.
    ops.publishBeforeClose = true;
    ops.create = [&](unsigned attempt, bool& collision) -> std::error_code {
        // Beside the target: its own folder part, string-joined (no path
        // arithmetic on the extended-length form).
        const std::wstring& full = lt.native();
        const std::wstring name = lt.filename().native();
        tmp = fs::path(full.substr(0, full.size() - name.size()) + detail::temp_name(name, attempt));
        h = CreateFileW(tmp.c_str(), GENERIC_WRITE | DELETE | (keep.present() ? WRITE_DAC : 0), 0,
                        owner.attributes(), CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            // Still empty and opened without sharing: nobody else can open it before this.
            if (const DWORD se = keep.apply(h)) {
                // A failed Create leaves nothing to run_write_atomic's cleanup: removed here,
                // through the handle (it holds no bytes yet either way).
                FILE_DISPOSITION_INFO d{TRUE};
                SetFileInformationByHandle(h, FileDispositionInfo, &d, sizeof d);
                CloseHandle(h);
                h = INVALID_HANDLE_VALUE;
                tmp.clear();
                return win(se);
            }
            return {};
        }
        const DWORD e = GetLastError();
        tmp.clear();
        if (e == ERROR_FILE_EXISTS || e == ERROR_ALREADY_EXISTS) {
            collision = true;
            return {};
        }
        return win(e);
    };
    ops.write = [&](const unsigned char* p, size_t n, size_t& wrote) -> std::error_code {
        DWORD w = 0;
        if (!WriteFile(h, p, static_cast<DWORD>(n), &w, nullptr)) return win(GetLastError());
        wrote = w;
        return {};
    };
    ops.flush = [&]() -> std::error_code { return FlushFileBuffers(h) ? std::error_code() : win(GetLastError()); };
    ops.close = [&]() -> std::error_code {
        const HANDLE c = h;
        h = INVALID_HANDLE_VALUE;
        return CloseHandle(c) ? std::error_code() : win(GetLastError());
    };
    ops.publish = [&]() -> std::error_code {
        // FileRenameInfo through the open temp handle; the new name is the full
        // target path (long_path form), replacing it.
        const std::wstring& to = lt.native();
        std::vector<unsigned char> buf(sizeof(FILE_RENAME_INFO) + to.size() * sizeof(wchar_t));
        auto* ri = reinterpret_cast<FILE_RENAME_INFO*>(buf.data());
        ri->ReplaceIfExists = options.no_replace ? FALSE : TRUE;   // R12: no_replace never replaces
        ri->RootDirectory = nullptr;
        ri->FileNameLength = static_cast<DWORD>(to.size() * sizeof(wchar_t));
        std::memcpy(ri->FileName, to.data(), to.size() * sizeof(wchar_t));
        // A target another handle holds without delete sharing (a reader, a
        // delete pending, another writer's rename in flight) refuses the
        // rename for now: retried within options.replace_budget. One that can
        // never be replaced fails at once, saying why.
        const auto give_up = std::chrono::steady_clock::now() + options.replace_budget;
        for (int wait_ms = 1;; wait_ms = std::min(wait_ms * 2, 50)) {
            if (SetFileInformationByHandle(h, FileRenameInfo, ri, static_cast<DWORD>(buf.size()))) break;
            const DWORD e = GetLastError();
            const std::string refused = e == ERROR_ACCESS_DENIED ? permanent_denial(lt) : std::string();
            if (!refused.empty()) ops.why = " (" + refused + ")";
            const bool busy = refused.empty() &&
                              (e == ERROR_ACCESS_DENIED || e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION);
            if (!busy || std::chrono::steady_clock::now() >= give_up) return win(e);
            std::this_thread::sleep_for(std::chrono::milliseconds(wait_ms));
        }
        tmp.clear();   // the temporary name is gone
        return {};
    };
    ops.release = [&]() {
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        h = INVALID_HANDLE_VALUE;
    };
    ops.remove_temp = [&]() -> std::error_code {
        // Only through the handle that created it: without that handle there is
        // no way to know the file at the temporary name is still ours, so it is
        // left (and run_write_atomic names it).
        if (h == INVALID_HANDLE_VALUE) return tmp.empty() ? std::error_code() : win(ERROR_INVALID_HANDLE);
        FILE_DISPOSITION_INFO d{TRUE};
        const bool ok = SetFileInformationByHandle(h, FileDispositionInfo, &d, sizeof d) != 0;
        const DWORD e = ok ? 0 : GetLastError();
        if (!ok) {
            ops.release();
            return win(e);
        }
        // The delete happens at this close, so its failure is reported (R10): run_write_atomic
        // then names the temporary file as possibly left behind.
        return ops.close();
    };
    ops.temp_shown = [&]() { return tmp.empty() ? std::string() : shown(tmp); };
    if (options.before_replace) ops.before_replace = [&]() { options.before_replace(tmp); };
    return detail::run_write_atomic(shown(target), data, size, ops, error, published);
}

#else

bool write_atomic(const fs::path& target, const void* data, size_t size, std::string& error,
                  const WriteAtomicOptions& options, bool* published) {
    error.clear();
    if (published) *published = false;
    if (target.empty() || !target.has_filename()) {
        error = "write_atomic: no file name in \"" + shown(target) + "\"";
        return false;
    }
    // R10 (keep_security): the target's permission bits, set before any byte is written.
    bool keepMode = false;
    mode_t mode = 0;
    if (options.owner_only) {
        keepMode = true;   // KEY1: owner read/write only
        mode = 0600;
    } else if (options.keep_security) {
        struct stat st {};
        if (::stat(target.c_str(), &st) == 0) {
            keepMode = true;
            mode = st.st_mode & 07777;
        } else if (errno != ENOENT) {
            error = "cannot read the permissions of " + shown(target) + ": " + std::error_code(errno, std::generic_category()).message();
            return false;
        }
    }
    int fd = -1;
    fs::path tmp;
    const auto posix = [](int e) { return std::error_code(e, std::generic_category()); };
    detail::AtomicOps ops;
    ops.create = [&](unsigned attempt, bool& collision) -> std::error_code {
        const std::string n = target.filename().native();
        const std::string tag = detail::temp_tag(attempt);
        tmp = target.parent_path() / (n.size() + tag.size() <= 255 ? n + tag : ".castlemist" + tag + ".tmp");
        fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, keepMode ? 0600 : 0666);
        if (fd >= 0) {
            if (keepMode && ::fchmod(fd, mode) != 0) {
                // A failed Create leaves nothing to run_write_atomic's cleanup: removed here (empty).
                const int e = errno;
                ::close(fd);
                fd = -1;
                ::unlink(tmp.c_str());
                tmp.clear();
                return posix(e);
            }
            return {};
        }
        const int e = errno;
        tmp.clear();
        if (e == EEXIST) {
            collision = true;
            return {};
        }
        return posix(e);
    };
    ops.write = [&](const unsigned char* p, size_t n, size_t& wrote) -> std::error_code {
        for (;;) {
            const ssize_t w = ::write(fd, p, n);
            if (w < 0 && errno == EINTR) continue;
            if (w < 0) return posix(errno);
            wrote = static_cast<size_t>(w);
            return {};
        }
    };
    ops.flush = [&]() -> std::error_code { return ::fsync(fd) == 0 ? std::error_code() : posix(errno); };
    ops.close = [&]() -> std::error_code {
        const int c = fd;
        fd = -1;
        return ::close(c) == 0 ? std::error_code() : posix(errno);
    };
    ops.publish = [&]() -> std::error_code {
        if (!options.no_replace) return ::rename(tmp.c_str(), target.c_str()) == 0 ? std::error_code() : posix(errno);
        // R12 (no_replace): link() never replaces an existing target (EEXIST).
        if (::link(tmp.c_str(), target.c_str()) != 0) return posix(errno);
        ::unlink(tmp.c_str());   // the target name holds the bytes; a stale temporary name is harmless
        return {};
    };
    ops.release = [&]() {
        if (fd >= 0) ::close(fd);
        fd = -1;
    };
    ops.remove_temp = [&]() -> std::error_code {
        ops.release();
        if (::unlink(tmp.c_str()) == 0 || errno == ENOENT) return {};
        return posix(errno);
    };
    ops.temp_shown = [&]() { return tmp.empty() ? std::string() : shown(tmp); };
    if (options.before_replace) ops.before_replace = [&]() { options.before_replace(tmp); };
    return detail::run_write_atomic(shown(target), data, size, ops, error, published);
}

#endif

} // namespace castlemist::core
