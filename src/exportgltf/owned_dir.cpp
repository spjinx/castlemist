/// @file
/// @brief DirHandle (owned_dir.h): folder operations relative to one open handle.
#include "owned_dir.h"

#include "castlemist/core/write_atomic.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <system_error>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winternl.h>
#else
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace castlemist::exportgltf {

namespace fs = std::filesystem;

bool plain_name(const std::wstring& name) {
    if (name.empty() || name == L"." || name == L"..") return false;
    return name.find_first_of(L"\\/") == std::wstring::npos && name.find(L'\0') == std::wstring::npos;
}

namespace {

std::string utf8_of(const std::wstring& w) {
    const std::u8string s = fs::path(w).u8string();
    return std::string(s.begin(), s.end());
}

std::string child_shown(const std::string& dir, const std::wstring& name) {
    return dir + "/" + utf8_of(name);
}

using RetryObserver = std::function<void(const RetryEvent&)>;

std::mutex& seam_mutex() {
    static std::mutex m;
    return m;
}

std::shared_ptr<const RetryObserver>& observer_slot() {
    static std::shared_ptr<const RetryObserver> o;
    return o;
}

std::atomic<bool>& classic_delete() {
    static std::atomic<bool> on{false};
    return on;
}

/// The calling thread's wait seam (swap_wait_seam_for_tests); null: the defaults.
thread_local const WaitSeam* t_wait_seam = nullptr;

using Clock = std::chrono::steady_clock;

Clock::time_point clock_now() {
    const WaitSeam* s = t_wait_seam;
    return s && s->now ? s->now() : Clock::now();
}

void clock_sleep(Clock::duration d) {
    const WaitSeam* s = t_wait_seam;
    if (s && s->sleep) s->sleep(d);
    else std::this_thread::sleep_for(d);
}

std::string ms_of(Clock::duration d) {
    return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(d).count()) + " ms";
}

/// Tell the test seam about a refusal a retry loop treats as transient.
void observe(const char* op, const std::wstring& name, long status, bool pending) {
    std::shared_ptr<const RetryObserver> o;
    {
        std::lock_guard<std::mutex> lock(seam_mutex());
        o = observer_slot();
    }
    if (o) (*o)(RetryEvent{op, name, status, pending});
}

/// The waits of one retry loop (one episode; owned_dir.h, "Waiting out files
/// other programs hold"): 1, 2, 4 ... up to kMaxBackoff between attempts. From
/// the first refusal on, every moment until the loop ends -- sleeps, attempts,
/// probes -- is charged to the budget, measured on the monotonic clock.
class Backoff {
public:
    explicit Backoff(WaitBudget& b) : b_(b) {}
    /// An attempt was refused: the episode's clock runs from the first one.
    void refused() {
        if (!started_) {
            started_ = true;
            start_ = mark_ = clock_now();
        }
    }
    /// Wait before the next attempt; false (give up) when the budget has no
    /// time left, before the sleep or after it, or the export is cancelled.
    bool again() {
        refused();
        settle();
        if (b_.cancelled() || b_.left() <= Clock::duration::zero()) return false;
        clock_sleep(std::min<Clock::duration>(next_, b_.left()));
        next_ = std::min<Clock::duration>(next_ * 2, kMaxBackoff);
        settle();
        return !b_.cancelled() && b_.left() > Clock::duration::zero();
    }
    /// The loop gave up because the budget's cancel flag is set.
    bool cancelled() const { return b_.cancelled(); }
    /// The time this episode has taken so far.
    Clock::duration waited() const { return started_ ? clock_now() - start_ : Clock::duration::zero(); }

private:
    /// Charge the time since the last charge.
    void settle() {
        const Clock::time_point now = clock_now();
        b_.charge(now - mark_);
        mark_ = now;
    }
    WaitBudget& b_;
    Clock::duration next_ = std::chrono::milliseconds(1);
    bool started_ = false;
    Clock::time_point start_{}, mark_{};   ///< the first refusal; the last charge
};

/// Why a retry loop gave up, for its error: cancelled, or the time it waited.
std::string gave_up(const Backoff& b) {
    return b.cancelled() ? std::string("the export was cancelled") : "still refused after " + ms_of(b.waited());
}

} // namespace

WaitBudget::Duration WaitBudget::left() const {
    const Duration own = std::max(Duration::zero(), Duration(total_) - used_);
    return outer_ ? std::min(own, outer_->left()) : own;
}

void WaitBudget::charge(Duration spent) {
    if (spent < Duration::zero()) spent = Duration::zero();
    used_ += spent;
    if (outer_) outer_->charge(spent);
}

bool WaitBudget::cancelled() const {
    return (cancel_ && cancel_->load()) || (outer_ && outer_->cancelled());
}

void set_retry_observer(std::function<void(const RetryEvent&)> observer) {
    std::lock_guard<std::mutex> lock(seam_mutex());
    observer_slot() = observer ? std::make_shared<const RetryObserver>(std::move(observer)) : nullptr;
}

void set_classic_delete_for_tests(bool on) { classic_delete() = on; }

WaitLimits wait_limits() {
    const WaitSeam* s = t_wait_seam;
    return s ? s->limits : WaitLimits{};
}

const WaitSeam* swap_wait_seam_for_tests(const WaitSeam* seam) {
    const WaitSeam* was = t_wait_seam;
    t_wait_seam = seam;
    return was;
}

bool DirHandle::write_atomic(const std::wstring& name, const void* data, size_t size, bool replace,
                             std::string& error, bool* published) const {
    AtomicWrite w;
    w.replace = replace;
    const bool ok = write_atomic(name, data, size, w, error);
    if (published) *published = w.published;
    return ok;
}

#ifdef _WIN32

namespace {

// ---- ntdll: relative opens and renames (not in kernel32) -------------------

using NtCreateFileFn = NTSTATUS(NTAPI*)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, PLARGE_INTEGER,
                                        ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
using NtSetInformationFileFn = NTSTATUS(NTAPI*)(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG);
using RtlNtStatusToDosErrorFn = ULONG(NTAPI*)(NTSTATUS);

struct Nt {
    NtCreateFileFn create = nullptr;
    NtSetInformationFileFn setInfo = nullptr;
    RtlNtStatusToDosErrorFn toDos = nullptr;
};

const Nt& nt() {
    static const Nt n = [] {
        Nt r;
        if (HMODULE m = GetModuleHandleW(L"ntdll.dll")) {
            r.create = reinterpret_cast<NtCreateFileFn>(reinterpret_cast<void*>(GetProcAddress(m, "NtCreateFile")));
            r.setInfo = reinterpret_cast<NtSetInformationFileFn>(
                reinterpret_cast<void*>(GetProcAddress(m, "NtSetInformationFile")));
            r.toDos = reinterpret_cast<RtlNtStatusToDosErrorFn>(
                reinterpret_cast<void*>(GetProcAddress(m, "RtlNtStatusToDosError")));
        }
        return r;
    }();
    return n;
}

// NtCreateFile dispositions and options (wdm.h; not in the user-mode headers).
constexpr ULONG kFileOpen = 1, kFileCreate = 2, kFileOpenIf = 3;
constexpr ULONG kFileCreated = 2;   // IO_STATUS_BLOCK.Information
constexpr ULONG kDirectoryFile = 0x1, kSyncIo = 0x20, kNonDirectoryFile = 0x40, kOpenReparsePoint = 0x00200000;
constexpr ULONG kFileRenameInformation = 10;

/// The folder access a DirHandle holds: list, create children, read attributes.
constexpr ACCESS_MASK kDirAccess =
    FILE_LIST_DIRECTORY | FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY | FILE_TRAVERSE | FILE_READ_ATTRIBUTES | SYNCHRONIZE;

std::error_code win(DWORD e) { return std::error_code(static_cast<int>(e), std::system_category()); }

DWORD dos(NTSTATUS st) {
    if (nt().toDos) return nt().toDos(st);
    return ERROR_GEN_FAILURE;
}

// NTSTATUS values the retry loops tell apart (ntstatus.h): RtlNtStatusToDosError
// maps access denied and delete pending both to ERROR_ACCESS_DENIED (R21 M4).
constexpr NTSTATUS kStAccessDenied = static_cast<NTSTATUS>(0xC0000022L);
constexpr NTSTATUS kStNameCollision = static_cast<NTSTATUS>(0xC0000035L);
constexpr NTSTATUS kStSharingViolation = static_cast<NTSTATUS>(0xC0000043L);
constexpr NTSTATUS kStDeletePending = static_cast<NTSTATUS>(0xC0000056L);

/// NtCreateFile of @p name relative to @p dir (never a path: one component).
/// Returns a Win32 error (0 = done); @p status, when given, the NTSTATUS.
DWORD open_rel(HANDLE dir, const std::wstring& name, ACCESS_MASK access, ULONG share, ULONG disposition, ULONG options,
               HANDLE& out, ULONG_PTR* information = nullptr, NTSTATUS* status = nullptr) {
    out = nullptr;
    if (status) *status = 0;
    if (!nt().create) return ERROR_PROC_NOT_FOUND;
    if (!plain_name(name) || name.size() > 32767) return ERROR_INVALID_NAME;
    UNICODE_STRING us;
    us.Buffer = const_cast<wchar_t*>(name.data());
    us.Length = us.MaximumLength = static_cast<USHORT>(name.size() * sizeof(wchar_t));
    OBJECT_ATTRIBUTES oa;
    InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, dir, nullptr);
    IO_STATUS_BLOCK io{};
    HANDLE h = nullptr;
    const NTSTATUS st = nt().create(&h, access | SYNCHRONIZE, &oa, &io, nullptr, FILE_ATTRIBUTE_NORMAL, share,
                                    disposition, options | kSyncIo, nullptr, 0);
    if (status) *status = st;
    if (st < 0) return dos(st);
    out = h;
    if (information) *information = io.Information;
    return 0;
}

struct Attr {
    DWORD attributes = 0;
    DWORD tag = 0;
};

bool attr_of(HANDLE h, Attr& a) {
    FILE_ATTRIBUTE_TAG_INFO t{};
    if (!GetFileInformationByHandleEx(h, FileAttributeTagInfo, &t, sizeof t)) return false;
    a.attributes = t.FileAttributes;
    a.tag = t.ReparseTag;
    return true;
}

/// A junction, symlink or mount point: a reparse point that names another
/// place. Other reparse points (a cloud-file placeholder, dedup) are the
/// file or folder itself.
bool is_link(DWORD attributes, DWORD tag) {
    return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(tag);
}

EntryKind kind_of(DWORD attributes, DWORD tag) {
    if (is_link(attributes, tag)) return EntryKind::Link;
    return (attributes & FILE_ATTRIBUTE_DIRECTORY) ? EntryKind::Directory : EntryKind::File;
}

struct HandleCloser {
    HANDLE h;
    ~HandleCloser() {
        if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
};

/// Volume serial number + 128-bit file id of @p h (FileIdInfo); where the
/// file system does not answer that, the 32-bit serial + 64-bit file index
/// (GetFileInformationByHandle, e.g. FAT). Empty when neither is readable.
std::string id_of(HANDLE h) {
    if (!h) return {};
    char out[3 + 16 + 32 + 1];
    FILE_ID_INFO id{};
    if (GetFileInformationByHandleEx(h, FileIdInfo, &id, sizeof id)) {
        int n = std::snprintf(out, sizeof out, "%016llx:", static_cast<unsigned long long>(id.VolumeSerialNumber));
        for (int i = 15; i >= 0 && n > 0; --i) n += std::snprintf(out + n, sizeof out - n, "%02x", id.FileId.Identifier[i]);
        return std::string(out);
    }
    BY_HANDLE_FILE_INFORMATION bi{};
    if (!GetFileInformationByHandle(h, &bi)) return {};
    std::snprintf(out, sizeof out, "%08lx:%08lx%08lx", static_cast<unsigned long>(bi.dwVolumeSerialNumber),
                  static_cast<unsigned long>(bi.nFileIndexHigh), static_cast<unsigned long>(bi.nFileIndexLow));
    return std::string(out);
}

bool info_of(HANDLE h, ChildInfo& info) {
    Attr a;
    BY_HANDLE_FILE_INFORMATION bi{};
    if (!attr_of(h, a) || !GetFileInformationByHandle(h, &bi)) return false;
    info.exists = true;
    info.kind = kind_of(a.attributes, a.tag);
    info.size = (uint64_t(bi.nFileSizeHigh) << 32) | bi.nFileSizeLow;
    info.links = bi.nNumberOfLinks;
    info.id = id_of(h);
    return true;
}

bool read_all(HANDLE h, std::string& bytes, std::error_code& ec) {
    bytes.clear();
    LARGE_INTEGER zero{};
    if (!SetFilePointerEx(h, zero, nullptr, FILE_BEGIN)) {
        ec = win(GetLastError());
        return false;
    }
    char buf[65536];
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(h, buf, sizeof buf, &got, nullptr)) {
            ec = win(GetLastError());
            return false;
        }
        if (got == 0) return true;
        bytes.append(buf, got);
    }
}

/// Mark @p h deleted on close, a read-only file too.
///
/// POSIX semantics first (FILE_DISPOSITION_FLAG_POSIX_SEMANTICS, NTFS on
/// Windows 10 1709+): the name is unlinked when this handle closes even while
/// another process still has the file open. Without it the name stays "delete
/// pending" until the last handle closes, and every open of it, or rename onto
/// it, fails with access denied meanwhile -- which is how a virus scanner
/// reading the previous export's fresh PNG made the next export drop a mode
/// (fs-transient, 2026-12-06: "day: baked/equirect.png not written: cannot
/// read ...: Access is denied"). A file system without it refuses the flag;
/// the classic delete follows, and only then (R21 M4): any other refusal (the
/// delete denied) is the error, not a reason to try another way.
bool dispose(HANDLE h, std::error_code& ec) {
    // The answers of a file system or Windows version without the class or a flag.
    const auto unsupported = [](DWORD e) {
        return e == ERROR_INVALID_PARAMETER || e == ERROR_NOT_SUPPORTED || e == ERROR_INVALID_FUNCTION ||
               e == ERROR_INVALID_LEVEL || e == ERROR_CALL_NOT_IMPLEMENTED;
    };
    struct {
        DWORD Flags;
    } ex{0x1 /*DELETE*/ | 0x2 /*POSIX_SEMANTICS*/ | 0x10 /*IGNORE_READONLY_ATTRIBUTE*/};
    const auto cls = static_cast<FILE_INFO_BY_HANDLE_CLASS>(21) /*FileDispositionInfoEx*/;
    if (!classic_delete()) {   // the test seam skips the POSIX form
        if (SetFileInformationByHandle(h, cls, &ex, sizeof ex)) return true;
        if (const DWORD e = GetLastError(); !unsupported(e)) {
            ec = win(e);
            return false;
        }
    }
    ex.Flags = 0x1 | 0x10;
    if (SetFileInformationByHandle(h, cls, &ex, sizeof ex)) return true;
    if (const DWORD e = GetLastError(); !unsupported(e)) {
        ec = win(e);
        return false;
    }
    // Before Windows 10 1809: clear read-only on the same handle, then the plain disposition.
    FILE_BASIC_INFO b{};
    if (GetFileInformationByHandleEx(h, FileBasicInfo, &b, sizeof b) && (b.FileAttributes & FILE_ATTRIBUTE_READONLY)) {
        b.FileAttributes &= ~DWORD(FILE_ATTRIBUTE_READONLY);
        if (b.FileAttributes == 0) b.FileAttributes = FILE_ATTRIBUTE_NORMAL;
        SetFileInformationByHandle(h, FileBasicInfo, &b, sizeof b);
    }
    FILE_DISPOSITION_INFO d{TRUE};
    if (SetFileInformationByHandle(h, FileDispositionInfo, &d, sizeof d)) return true;
    ec = win(GetLastError());
    return false;
}

std::string message(DWORD e) { return win(e).message(); }

/// What a probe of a rename target found (R21 M4).
struct Probe {
    enum Kind { Absent, Pending, Busy, Denied, ReadOnlyOrDir, Opens, Other } kind = Absent;
    NTSTATUS status = 0;
};

/// Open child @p name of @p dir once, for DELETE | FILE_READ_ATTRIBUTES with
/// full sharing and without following a link -- the access a rename over it
/// needs -- and say what refused it by its NTSTATUS: a delete pending, a
/// handle without delete sharing (Busy), or its security (Denied). One handle,
/// so a name that changes between two probes cannot make a pending delete look
/// like a denial. A file that opens is read-only or a folder (never replaced)
/// or replaceable now (Opens).
Probe probe(HANDLE dir, const std::wstring& name) {
    constexpr ULONG kShareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    Probe p;
    HANDLE h = nullptr;
    const DWORD e = open_rel(dir, name, DELETE | FILE_READ_ATTRIBUTES, kShareAll, kFileOpen, kOpenReparsePoint, h,
                             nullptr, &p.status);
    if (!e) {
        Attr a;
        const bool got = attr_of(h, a);
        CloseHandle(h);
        p.kind = got && (a.attributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DIRECTORY)) ? Probe::ReadOnlyOrDir
                                                                                             : Probe::Opens;
        return p;
    }
    if (p.status == kStDeletePending) p.kind = Probe::Pending;
    else if (p.status == kStSharingViolation) p.kind = Probe::Busy;
    else if (p.status == kStAccessDenied) {
        // DELETE refused by security; a read-only file or a folder says why more plainly.
        p.kind = Probe::Denied;
        if (!open_rel(dir, name, FILE_READ_ATTRIBUTES, kShareAll, kFileOpen, kOpenReparsePoint, h)) {
            Attr a;
            if (attr_of(h, a) && (a.attributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DIRECTORY)))
                p.kind = Probe::ReadOnlyOrDir;
            CloseHandle(h);
        }
    } else if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) p.kind = Probe::Absent;
    else p.kind = Probe::Other;   // not a refusal that waiting clears
    return p;
}

} // namespace

DirHandle::~DirHandle() {
    if (h_) CloseHandle(static_cast<HANDLE>(h_));
}

DirHandle::DirHandle(DirHandle&& o) noexcept : h_(o.h_), shown_(std::move(o.shown_)) { o.h_ = nullptr; }

DirHandle& DirHandle::operator=(DirHandle&& o) noexcept {
    if (this != &o) {
        if (h_) CloseHandle(static_cast<HANDLE>(h_));
        h_ = o.h_;
        o.h_ = nullptr;
        shown_ = std::move(o.shown_);
    }
    return *this;
}

bool DirHandle::valid() const { return h_ != nullptr; }

bool DirHandle::open(const fs::path& p, DirHandle& out, std::string& why) {
    const std::u8string u = p.u8string();
    const std::string sh(u.begin(), u.end());
    // No FILE_SHARE_DELETE: while held, this folder and its parents cannot be renamed.
    const HANDLE h = CreateFileW(long_path(p, true).c_str(), kDirAccess, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                 OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        why = "cannot open " + sh + ": " + message(GetLastError());
        return false;
    }
    Attr a;
    if (!attr_of(h, a) || !(a.attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        CloseHandle(h);
        why = sh + " is not a folder";
        return false;
    }
    out = DirHandle();
    out.h_ = h;
    out.shown_ = sh;
    return true;
}

bool DirHandle::child_dir(const std::wstring& name, Make make, DirHandle& out, std::string& why, bool* created) const {
    if (created) *created = false;
    const std::string sh = child_shown(shown_, name);
    HANDLE h = nullptr;
    ULONG_PTR info = 0;
    const ULONG disp = make == Make::No ? kFileOpen : make == Make::New ? kFileCreate : kFileOpenIf;
    const DWORD e = open_rel(static_cast<HANDLE>(h_), name, kDirAccess, FILE_SHARE_READ | FILE_SHARE_WRITE, disp,
                             kDirectoryFile | kOpenReparsePoint, h, &info);
    if (e) {
        why = (e == ERROR_DIRECTORY ? sh + " is not a folder" : "cannot open " + sh + ": " + message(e));
        return false;
    }
    Attr a;
    if (!attr_of(h, a) || !(a.attributes & FILE_ATTRIBUTE_DIRECTORY) || is_link(a.attributes, a.tag)) {
        CloseHandle(h);
        why = sh + " is a link or junction (or not a folder), so it is not used";
        return false;
    }
    if (created) *created = info == kFileCreated;
    out = DirHandle();
    out.h_ = h;
    out.shown_ = sh;
    return true;
}

bool DirHandle::list(std::vector<std::pair<std::wstring, EntryKind>>& out, std::string& why) const {
    out.clear();
    alignas(8) unsigned char buf[64 * 1024];
    FILE_INFO_BY_HANDLE_CLASS cls = FileIdBothDirectoryRestartInfo;
    for (;;) {
        if (!GetFileInformationByHandleEx(static_cast<HANDLE>(h_), cls, buf, sizeof buf)) {
            const DWORD e = GetLastError();
            if (e == ERROR_NO_MORE_FILES) return true;
            why = "cannot list " + shown_ + ": " + message(e);
            return false;
        }
        cls = FileIdBothDirectoryInfo;
        for (size_t off = 0;;) {
            const auto* d = reinterpret_cast<const FILE_ID_BOTH_DIR_INFO*>(buf + off);
            const std::wstring n(d->FileName, d->FileNameLength / sizeof(wchar_t));
            // EaSize holds the reparse tag for a reparse point (FILE_ID_BOTH_DIR_INFO).
            if (n != L"." && n != L"..") out.emplace_back(n, kind_of(d->FileAttributes, d->EaSize));
            if (!d->NextEntryOffset) break;
            off += d->NextEntryOffset;
        }
    }
}

bool DirHandle::stat(const std::wstring& name, ChildInfo& info, std::string& why, WaitBudget* pending) const {
    info = ChildInfo();
    HANDLE h = nullptr;
    DWORD e = 0;
    NTSTATUS st = 0;
    std::unique_ptr<Backoff> backoff;
    for (;;) {
        e = open_rel(static_cast<HANDLE>(h_), name, FILE_READ_ATTRIBUTES,
                     FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, kFileOpen, kOpenReparsePoint, h, nullptr,
                     &st);
        if (st != kStDeletePending || !pending) break;
        // R21 M1: deleted, but another handle keeps the name until it closes.
        if (!backoff) backoff = std::make_unique<Backoff>(*pending);
        backoff->refused();
        observe("stat", name, st, true);
        if (!backoff->again()) break;
    }
    if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return true;
    if (st == kStDeletePending) {
        // The time actually waited: a name met once the export's budget was
        // spent got one attempt, whatever this operation's own budget.
        why = "cannot use " + child_shown(shown_, name) +
              ": it is still being deleted (\"delete pending\": another program has it open)" +
              (backoff ? backoff->cancelled() ? std::string("; the export was cancelled")
                                              : " after " + ms_of(backoff->waited())
                       : std::string());
        return false;
    }
    if (e) {
        why = "cannot read " + child_shown(shown_, name) + ": " + message(e);
        return false;
    }
    HandleCloser c{h};
    if (!info_of(h, info)) {
        why = "cannot read " + child_shown(shown_, name) + ": " + message(GetLastError());
        return false;
    }
    return true;
}

bool DirHandle::read_file(const std::wstring& name, std::string& bytes, ChildInfo& info, std::string& why,
                          WaitBudget* budget, ReadError* error) const {
    info = ChildInfo();
    if (error) *error = ReadError::Other;
    const std::string sh = child_shown(shown_, name);
    HANDLE h = nullptr;
    DWORD e = 0;
    NTSTATUS st = 0;
    // R24 M3: a handle that denies read sharing, or a name delete pending, is
    // another program's for now: waited out within the budget, and typed.
    std::unique_ptr<Backoff> backoff;
    for (;;) {
        e = open_rel(static_cast<HANDLE>(h_), name, GENERIC_READ, FILE_SHARE_READ, kFileOpen,
                     kNonDirectoryFile | kOpenReparsePoint, h, nullptr, &st);
        if (st != kStSharingViolation && st != kStDeletePending) break;
        if (budget && !backoff) backoff = std::make_unique<Backoff>(*budget);
        if (backoff) backoff->refused();
        observe("read", name, st, st == kStDeletePending);
        if (!backoff || !backoff->again()) break;
    }
    if (e) {
        if (st == kStSharingViolation || st == kStDeletePending) {
            if (error) *error = ReadError::Busy;
            why = "cannot read " + sh + ": " +
                  (st == kStDeletePending ? std::string("it is still being deleted (\"delete pending\")")
                                          : message(e)) +
                  " (another program has it open" + (backoff ? "; " + gave_up(*backoff) : std::string()) + ")";
            return false;
        }
        why = (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) ? sh + " does not exist"
              : e == ERROR_ACCESS_DENIED                               ? "cannot read " + sh + " (a folder, or no access)"
                                                                       : "cannot read " + sh + ": " + message(e);
        return false;
    }
    HandleCloser c{h};
    if (!info_of(h, info) || info.kind != EntryKind::File) {
        why = sh + " is not a plain file";
        return false;
    }
    std::error_code ec;
    if (!read_all(h, bytes, ec)) {
        why = "cannot read " + sh + ": " + ec.message();
        return false;
    }
    if (error) *error = ReadError::None;
    return true;
}

bool DirHandle::remove_file_if(
    const std::wstring& name,
    const std::function<bool(const std::string& bytes, const ChildInfo&, std::string& why)>& verify, bool& removed,
    std::string& why, WaitBudget* budget) const {
    removed = false;
    const std::string sh = child_shown(shown_, name);
    HANDLE h = nullptr;
    // DELETE + read through one handle that denies other writers: what is
    // verified is what is deleted, and a link is the link itself. A handle
    // another process holds for a moment without delete sharing (a scanner)
    // refuses it with a sharing violation, and a name already deleted while
    // something still has it open with delete pending: both waited out within
    // the budget. Access denied by permissions is not.
    WaitBudget own(wait_limits().op);
    Backoff backoff(budget ? *budget : own);
    DWORD e = 0;
    NTSTATUS st = 0;
    for (;;) {
        e = open_rel(static_cast<HANDLE>(h_), name, DELETE | GENERIC_READ | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ,
                     kFileOpen, kNonDirectoryFile | kOpenReparsePoint, h, nullptr, &st);
        if (st != kStSharingViolation && st != kStDeletePending) break;
        backoff.refused();
        observe("remove", name, st, st == kStDeletePending);
        if (!backoff.again()) break;
    }
    if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return true;
    if (e) {
        why = "cannot open " + sh + " to remove it: " +
              (st == kStDeletePending ? "it is still being deleted (\"delete pending\": another program has it open; " +
                                            gave_up(backoff) + ")"
               : st == kStSharingViolation ? message(e) + " (another program still has it open; " + gave_up(backoff) + ")"
                                           : message(e));
        return false;
    }
    HandleCloser c{h};
    ChildInfo info;
    if (!info_of(h, info)) {
        why = "cannot read " + sh + ": " + message(GetLastError());
        return false;
    }
    if (info.kind != EntryKind::File) {
        why = sh + " is a link or junction now, so it is not removed";
        return false;
    }
    std::string bytes;
    std::error_code ec;
    if (!read_all(h, bytes, ec)) {
        why = "cannot read " + sh + ": " + ec.message();
        return false;
    }
    if (!verify(bytes, info, why)) return false;
    if (!dispose(h, ec)) {
        why = "cannot remove " + sh + ": " + ec.message();
        return false;
    }
    removed = true;
    return true;
}

bool DirHandle::make_writable(const std::wstring& name, std::string& why) const {
    const std::string sh = child_shown(shown_, name);
    HANDLE h = nullptr;
    const DWORD e = open_rel(static_cast<HANDLE>(h_), name, FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, kFileOpen,
                             kNonDirectoryFile | kOpenReparsePoint, h);
    if (e) {
        why = "cannot open " + sh + ": " + message(e);
        return false;
    }
    HandleCloser c{h};
    Attr a;
    FILE_BASIC_INFO b{};
    if (!attr_of(h, a) || is_link(a.attributes, a.tag) ||
        !GetFileInformationByHandleEx(h, FileBasicInfo, &b, sizeof b)) {
        why = sh + " is not a plain file";
        return false;
    }
    if (!(b.FileAttributes & FILE_ATTRIBUTE_READONLY)) return true;
    b.FileAttributes &= ~DWORD(FILE_ATTRIBUTE_READONLY);
    if (b.FileAttributes == 0) b.FileAttributes = FILE_ATTRIBUTE_NORMAL;
    if (!SetFileInformationByHandle(h, FileBasicInfo, &b, sizeof b)) {
        why = "cannot make " + sh + " writable: " + message(GetLastError());
        return false;
    }
    return true;
}

bool DirHandle::write_atomic(const std::wstring& name, const void* data, size_t size, AtomicWrite& w,
                             std::string& error) const {
    w.published = false;
    w.taken = false;
    const bool replace = w.replace;
    const std::string sh = child_shown(shown_, name);
    if (!plain_name(name)) {
        error = "write_atomic: \"" + sh + "\" is not one plain name";
        return false;
    }
    HANDLE dir = static_cast<HANDLE>(h_);
    HANDLE h = nullptr;
    std::wstring tmp;
    bool collided = false;   // the no-replace rename found the name taken
    std::string stopped;     // why w.precheck refused a rename
    WaitBudget own(wait_limits().op);
    WaitBudget& budget = w.budget ? *w.budget : own;
    core::detail::AtomicOps ops;
    ops.publishBeforeClose = true;   // the rename goes through the open temp handle
    ops.create = [&](unsigned attempt, bool& collision) -> std::error_code {
        tmp = core::detail::temp_name(name, attempt);
        const DWORD e = open_rel(dir, tmp, GENERIC_WRITE | DELETE, 0, kFileCreate, kNonDirectoryFile | kOpenReparsePoint, h);
        if (!e) return {};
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
    ops.publish = [&]() -> std::error_code {
        if (!nt().setInfo) return win(ERROR_PROC_NOT_FOUND);
        // FILE_RENAME_INFORMATION with RootDirectory = this folder: the new name
        // is resolved relative to the held handle, never through a path.
        // (kernel32's FileRenameInfo rejects RootDirectory, and a bare name
        // without it lands in the *current* folder; measured 2026-12-04.)
        std::vector<unsigned char> buf(sizeof(FILE_RENAME_INFO) + name.size() * sizeof(wchar_t));
        auto* ri = reinterpret_cast<FILE_RENAME_INFO*>(buf.data());
        ri->ReplaceIfExists = replace ? TRUE : FALSE;
        ri->RootDirectory = dir;
        ri->FileNameLength = static_cast<DWORD>(name.size() * sizeof(wchar_t));
        std::memcpy(ri->FileName, name.data(), name.size() * sizeof(wchar_t));
        // A rename refused for now by another process's handle on @p name (no
        // delete sharing, or a delete pending) is retried within the budget; a
        // taken name (no replace) or a target that can never be replaced fails
        // at once, saying why (the header has the whole policy, R21 M4).
        Backoff backoff(budget);
        for (;;) {
            // R21 H1: checked before every attempt, so a wait never ends in a
            // rename over something that changed while it waited. A check that
            // cannot read for now (R24 M3) is waited out like a refused rename.
            if (w.precheck) {
                stopped.clear();
                const Precheck c = w.precheck(stopped);
                if (c == Precheck::Stop) {
                    if (stopped.empty()) stopped = sh + " changed, so it is not replaced";
                    return std::make_error_code(std::errc::operation_canceled);
                }
                if (c == Precheck::Busy) {
                    backoff.refused();
                    if (backoff.again()) continue;
                    if (stopped.empty()) stopped = "cannot check " + sh + " before replacing it";
                    stopped += " (" + gave_up(backoff) + ")";
                    return std::make_error_code(std::errc::operation_canceled);
                }
            }
            IO_STATUS_BLOCK io{};
            const NTSTATUS st = nt().setInfo(h, &io, ri, static_cast<ULONG>(buf.size()), kFileRenameInformation);
            if (st >= 0) break;
            backoff.refused();   // from here the probe and every later attempt count
            const DWORD e = dos(st);
            bool wait = false, pending = st == kStDeletePending, unexplained = false;
            ops.why.clear();
            if (st == kStSharingViolation || st == kStDeletePending) {
                wait = true;
            } else if (st == kStNameCollision && !replace) {
                // R21 M2: taken, unless what holds the name is only being deleted.
                const Probe p = probe(dir, name);
                pending = p.kind == Probe::Pending;
                wait = pending || p.kind == Probe::Absent;
                collided = !wait;
            } else if (st == kStAccessDenied) {
                const Probe p = probe(dir, name);
                pending = p.kind == Probe::Pending;
                switch (p.kind) {
                case Probe::ReadOnlyOrDir: ops.why = " (the destination is read-only or a directory)"; break;
                case Probe::Denied: ops.why = " (the destination's permissions do not allow replacing it)"; break;
                case Probe::Other: ops.why = " (the destination cannot be opened: " + message(dos(p.status)) + ")"; break;
                case Probe::Busy: case Probe::Pending: wait = true; break;
                default:   // Opens or Absent: R24 L1, retried within the budget, and said so
                    wait = unexplained = true;
                }
            }
            if (!wait) return win(e);
            observe("rename", name, st, pending);
            if (!backoff.again()) {
                ops.why = backoff.cancelled() ? " (the export was cancelled)"
                          : unexplained       ? " (Windows denied the rename, and a probe of the destination could "
                                                "not tell why; " + gave_up(backoff) + ")"
                                              : " (" + gave_up(backoff) + ": another program may have it open)";
                return win(e);
            }
        }
        tmp.clear();
        return {};
    };
    ops.close = [&]() -> std::error_code {
        const HANDLE c = h;
        h = nullptr;
        return CloseHandle(c) ? std::error_code() : win(GetLastError());
    };
    ops.release = [&]() {
        if (h) CloseHandle(h);
        h = nullptr;
    };
    ops.remove_temp = [&]() -> std::error_code {
        // R8-4: only through the handle that created it (no reopen by name,
        // which could reach a file put there since); when that fails the
        // temporary file is left and run_write_atomic names it.
        if (!h) return tmp.empty() ? std::error_code() : win(ERROR_INVALID_HANDLE);
        std::error_code ec;
        const bool ok = dispose(h, ec);
        if (!ok) {
            ops.release();
            return ec;
        }
        // The delete happens at this close, so its failure is reported (R10, as in the path writer).
        return ops.close();
    };
    ops.temp_shown = [&]() { return tmp.empty() ? std::string() : child_shown(shown_, tmp); };
    if (core::detail::run_write_atomic(sh, data, size, ops, error, &w.published)) return true;
    // Keep the cleanup note, if any, after the plainer reason.
    const auto reword = [&](const std::string& why) {
        const size_t note = error.find("; the temporary file");
        error = why + (note == std::string::npos ? std::string() : error.substr(note));
    };
    if (collided) {
        w.taken = true;
        reword(sh + " already exists and is not from a previous export, so it is not replaced");
    } else if (!stopped.empty()) {
        reword(stopped);
    }
    return false;
}

std::string DirHandle::identity() const { return id_of(static_cast<HANDLE>(h_)); }

DirLock::~DirLock() { release(); }
DirLock::DirLock(DirLock&& o) noexcept : h_(o.h_) { o.h_ = nullptr; }
DirLock& DirLock::operator=(DirLock&& o) noexcept {
    if (this != &o) {
        release();
        h_ = o.h_;
        o.h_ = nullptr;
    }
    return *this;
}
bool DirLock::held() const { return h_ != nullptr; }
void DirLock::release() {
    if (h_) CloseHandle(static_cast<HANDLE>(h_));   // delete-on-close: the lock file goes with it
    h_ = nullptr;
}

bool DirHandle::lock(const std::wstring& name, DirLock& out, std::string& why) const {
    out = DirLock();
    const std::string sh = child_shown(shown_, name);
    constexpr ULONG kDeleteOnClose = 0x00001000;   // FILE_DELETE_ON_CLOSE
    HANDLE h = nullptr;
    // FILE_CREATE (CREATE_NEW), no sharing, delete-on-close (FILE_FLAG_DELETE_ON_CLOSE).
    const DWORD e = open_rel(static_cast<HANDLE>(h_), name, GENERIC_READ | GENERIC_WRITE | DELETE, 0, kFileCreate,
                             kNonDirectoryFile | kOpenReparsePoint | kDeleteOnClose, h);
    if (!e) {
        out.h_ = h;
        return true;
    }
    // Taken: another export's lock, one being deleted as its holder lets go
    // (access denied while something is at the name), or anything else of
    // that name -- never opened, taken over or removed. Access denied with
    // nothing there is the folder refusing new files: not a lock.
    bool taken = e == ERROR_FILE_EXISTS || e == ERROR_ALREADY_EXISTS;
    if (!taken && (e == ERROR_ACCESS_DENIED || e == ERROR_SHARING_VIOLATION)) {
        ChildInfo ci;
        std::string ignored;
        taken = !stat(name, ci, ignored) || ci.exists;
    }
    if (taken)
        why = "busy or stale lock: " + sh + " (another skybox export may be writing this folder; if none is, remove that file)";
    else
        why = "cannot create the lock " + sh + ": " + message(e);
    return false;
}

bool DirHandle::is_at(const fs::path& p) const {
    DirHandle other;
    std::string why;
    if (!open(p, other, why)) return false;
    const std::string a = identity(), b = other.identity();
    return !a.empty() && a == b;
}

#else // POSIX: not built in CI (the project builds on Windows only).

namespace {

std::string message(int e) { return std::error_code(e, std::generic_category()).message(); }

std::string narrow(const std::wstring& w) {
    const std::string s = fs::path(w).string();
    return s;
}

bool info_of(int fd, ChildInfo& info) {
    struct stat st{};
    if (::fstat(fd, &st) != 0) return false;
    info.exists = true;
    info.kind = S_ISLNK(st.st_mode) ? EntryKind::Link : S_ISDIR(st.st_mode) ? EntryKind::Directory : EntryKind::File;
    info.size = static_cast<uint64_t>(st.st_size);
    info.links = static_cast<uint32_t>(st.st_nlink);
    info.id = std::to_string(static_cast<unsigned long long>(st.st_dev)) + ":" +
              std::to_string(static_cast<unsigned long long>(st.st_ino));
    return true;
}

bool read_all(int fd, std::string& bytes) {
    bytes.clear();
    if (::lseek(fd, 0, SEEK_SET) < 0) return false;
    char buf[65536];
    for (;;) {
        const ssize_t n = ::read(fd, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return false;
        if (n == 0) return true;
        bytes.append(buf, static_cast<size_t>(n));
    }
}

} // namespace

DirHandle::~DirHandle() {
    if (fd_ >= 0) ::close(fd_);
}

DirHandle::DirHandle(DirHandle&& o) noexcept : fd_(o.fd_), shown_(std::move(o.shown_)) { o.fd_ = -1; }

DirHandle& DirHandle::operator=(DirHandle&& o) noexcept {
    if (this != &o) {
        if (fd_ >= 0) ::close(fd_);
        fd_ = o.fd_;
        o.fd_ = -1;
        shown_ = std::move(o.shown_);
    }
    return *this;
}

bool DirHandle::valid() const { return fd_ >= 0; }

bool DirHandle::open(const fs::path& p, DirHandle& out, std::string& why) {
    const int fd = ::open(p.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) {
        why = "cannot open " + p.string() + ": " + message(errno);
        return false;
    }
    out = DirHandle();
    out.fd_ = fd;
    out.shown_ = p.string();
    return true;
}

bool DirHandle::child_dir(const std::wstring& name, Make make, DirHandle& out, std::string& why, bool* created) const {
    if (created) *created = false;
    const std::string n = narrow(name), sh = child_shown(shown_, name);
    if (!plain_name(name)) {
        why = sh + " is not one plain name";
        return false;
    }
    if (make != Make::No) {
        if (::mkdirat(fd_, n.c_str(), 0777) == 0) {
            if (created) *created = true;
        } else if (errno != EEXIST || make == Make::New) {
            why = "cannot create " + sh + ": " + message(errno);
            return false;
        }
    }
    const int fd = ::openat(fd_, n.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        why = (errno == ELOOP || errno == ENOTDIR) ? sh + " is a link or not a folder, so it is not used"
                                                   : "cannot open " + sh + ": " + message(errno);
        return false;
    }
    out = DirHandle();
    out.fd_ = fd;
    out.shown_ = sh;
    return true;
}

bool DirHandle::list(std::vector<std::pair<std::wstring, EntryKind>>& out, std::string& why) const {
    out.clear();
    const int fd = ::dup(fd_);
    DIR* d = fd >= 0 ? ::fdopendir(fd) : nullptr;
    if (!d) {
        why = "cannot list " + shown_ + ": " + message(errno);
        if (fd >= 0) ::close(fd);
        return false;
    }
    ::rewinddir(d);
    while (const dirent* e = ::readdir(d)) {
        const std::string n = e->d_name;
        if (n == "." || n == "..") continue;
        struct stat st{};
        EntryKind k = EntryKind::File;
        if (::fstatat(fd_, n.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0)
            k = S_ISLNK(st.st_mode) ? EntryKind::Link : S_ISDIR(st.st_mode) ? EntryKind::Directory : EntryKind::File;
        out.emplace_back(fs::path(n).wstring(), k);
    }
    ::closedir(d);
    return true;
}

bool DirHandle::stat(const std::wstring& name, ChildInfo& info, std::string& why, WaitBudget*) const {
    info = ChildInfo();
    struct stat st{};
    if (::fstatat(fd_, narrow(name).c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0) {
        if (errno == ENOENT) return true;
        why = "cannot read " + child_shown(shown_, name) + ": " + message(errno);
        return false;
    }
    info.exists = true;
    info.kind = S_ISLNK(st.st_mode) ? EntryKind::Link : S_ISDIR(st.st_mode) ? EntryKind::Directory : EntryKind::File;
    info.size = static_cast<uint64_t>(st.st_size);
    info.links = static_cast<uint32_t>(st.st_nlink);
    return true;
}

bool DirHandle::read_file(const std::wstring& name, std::string& bytes, ChildInfo& info, std::string& why,
                          WaitBudget*, ReadError* error) const {
    if (error) *error = ReadError::Other;   // POSIX has no sharing modes: nothing to wait out
    const std::string sh = child_shown(shown_, name);
    const int fd = ::openat(fd_, narrow(name).c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        why = "cannot read " + sh + ": " + message(errno);
        return false;
    }
    const bool ok = info_of(fd, info) && info.kind == EntryKind::File && read_all(fd, bytes);
    ::close(fd);
    if (!ok) why = sh + " is not a plain file, or cannot be read";
    else if (error) *error = ReadError::None;
    return ok;
}

bool DirHandle::remove_file_if(
    const std::wstring& name,
    const std::function<bool(const std::string& bytes, const ChildInfo&, std::string& why)>& verify, bool& removed,
    std::string& why, WaitBudget*) const {
    removed = false;
    const std::string n = narrow(name), sh = child_shown(shown_, name);
    const int fd = ::openat(fd_, n.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        if (errno == ENOENT) return true;
        why = (errno == ELOOP) ? sh + " is a link now, so it is not removed" : "cannot open " + sh + ": " + message(errno);
        return false;
    }
    ChildInfo info;
    std::string bytes;
    const bool ok = info_of(fd, info) && info.kind == EntryKind::File && read_all(fd, bytes);
    ::close(fd);
    if (!ok) {
        why = sh + " is not a plain file, or cannot be read";
        return false;
    }
    if (!verify(bytes, info, why)) return false;
    // POSIX cannot delete through a descriptor: unlinked by name in the held folder.
    if (::unlinkat(fd_, n.c_str(), 0) != 0 && errno != ENOENT) {
        why = "cannot remove " + sh + ": " + message(errno);
        return false;
    }
    removed = true;
    return true;
}

bool DirHandle::make_writable(const std::wstring& name, std::string& why) const {
    struct stat st{};
    const std::string n = narrow(name);
    if (::fstatat(fd_, n.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG(st.st_mode)) {
        why = child_shown(shown_, name) + " is not a plain file";
        return false;
    }
    if (::fchmodat(fd_, n.c_str(), st.st_mode | S_IWUSR, 0) != 0) {
        why = "cannot make " + child_shown(shown_, name) + " writable: " + message(errno);
        return false;
    }
    return true;
}

bool DirHandle::write_atomic(const std::wstring& name, const void* data, size_t size, AtomicWrite& w,
                             std::string& error) const {
    w.published = false;
    w.taken = false;
    const bool replace = w.replace;
    std::string stopped;   // why w.precheck refused the rename
    const std::string n = narrow(name), sh = child_shown(shown_, name);
    if (!plain_name(name)) {
        error = "write_atomic: \"" + sh + "\" is not one plain name";
        return false;
    }
    int fd = -1;
    std::string tmp;
    const auto posix = [](int e) { return std::error_code(e, std::generic_category()); };
    core::detail::AtomicOps ops;
    ops.create = [&](unsigned attempt, bool& collision) -> std::error_code {
        tmp = n + core::detail::temp_tag(attempt);
        fd = ::openat(fd_, tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0666);
        if (fd >= 0) return {};
        const int e = errno;
        tmp.clear();
        if (e == EEXIST) {
            collision = true;
            return {};
        }
        return posix(e);
    };
    ops.write = [&](const unsigned char* p, size_t len, size_t& wrote) -> std::error_code {
        for (;;) {
            const ssize_t w = ::write(fd, p, len);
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
        // R21 H1 (one attempt here: no retries on POSIX, so a Busy check stops too).
        if (w.precheck && w.precheck(stopped) != Precheck::Go) {
            if (stopped.empty()) stopped = sh + " changed, so it is not replaced";
            return std::make_error_code(std::errc::operation_canceled);
        }
        if (replace) return ::renameat(fd_, tmp.c_str(), fd_, n.c_str()) == 0 ? std::error_code() : posix(errno);
        // No replace: a hard link fails with EEXIST when the name is taken.
        if (::linkat(fd_, tmp.c_str(), fd_, n.c_str(), 0) != 0) {
            w.taken = errno == EEXIST;
            return posix(errno);
        }
        ::unlinkat(fd_, tmp.c_str(), 0);
        tmp.clear();
        return {};
    };
    ops.release = [&]() {
        if (fd >= 0) ::close(fd);
        fd = -1;
    };
    ops.remove_temp = [&]() -> std::error_code {
        ops.release();
        if (tmp.empty() || ::unlinkat(fd_, tmp.c_str(), 0) == 0 || errno == ENOENT) return {};
        return posix(errno);
    };
    ops.temp_shown = [&]() { return tmp.empty() ? std::string() : shown_ + "/" + tmp; };
    if (core::detail::run_write_atomic(sh, data, size, ops, error, &w.published)) return true;
    const std::string why = w.taken ? sh + " already exists and is not from a previous export, so it is not replaced"
                                    : stopped;
    if (!why.empty()) {
        const size_t note = error.find("; the temporary file");
        error = why + (note == std::string::npos ? std::string() : error.substr(note));
    }
    return false;
}

DirLock::~DirLock() { release(); }
DirLock::DirLock(DirLock&& o) noexcept : dir_(o.dir_), fd_(o.fd_), name_(std::move(o.name_)) { o.dir_ = o.fd_ = -1; }
DirLock& DirLock::operator=(DirLock&& o) noexcept {
    if (this != &o) {
        release();
        dir_ = o.dir_;
        fd_ = o.fd_;
        name_ = std::move(o.name_);
        o.dir_ = o.fd_ = -1;
    }
    return *this;
}
bool DirLock::held() const { return fd_ >= 0; }
void DirLock::release() {
    if (fd_ >= 0) {
        ::unlinkat(dir_, name_.c_str(), 0);
        ::close(fd_);
    }
    if (dir_ >= 0) ::close(dir_);
    dir_ = fd_ = -1;
}

bool DirHandle::lock(const std::wstring& name, DirLock& out, std::string& why) const {
    out = DirLock();
    const std::string n = narrow(name), sh = child_shown(shown_, name);
    const int fd = ::openat(fd_, n.c_str(), O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0) {
        why = errno == EEXIST ? "busy or stale lock: " + sh +
                                    " (another skybox export may be writing this folder; if none is, remove that file)"
                              : "cannot create the lock " + sh + ": " + message(errno);
        return false;
    }
    out.fd_ = fd;
    out.dir_ = ::dup(fd_);
    out.name_ = n;
    return true;
}

std::string DirHandle::identity() const {
    struct stat st{};
    if (fd_ < 0 || ::fstat(fd_, &st) != 0) return {};
    return std::to_string(static_cast<unsigned long long>(st.st_dev)) + ":" +
           std::to_string(static_cast<unsigned long long>(st.st_ino));
}

bool DirHandle::is_at(const fs::path& p) const {
    DirHandle other;
    std::string why;
    if (!open(p, other, why)) return false;
    const std::string a = identity(), b = other.identity();
    return !a.empty() && a == b;
}

#endif

} // namespace castlemist::exportgltf
