/// @file
/// @brief DirHandle: a folder held open, and file operations relative to it
/// (review R4 S1/S2, contract K8b). Used by the skybox export.
///
/// A path names a folder only at the moment it is resolved; a junction put in
/// its place, or in place of a parent, redirects every later path-based call.
/// DirHandle opens the folder once and does everything else by name *relative
/// to that open handle* (Windows: NtCreateFile / NtSetInformationFile with a
/// root directory handle): opening a child, listing, reading, deleting a file
/// through the same handle that verified it, creating a sub-folder, publishing
/// a file by renaming a temporary within the folder. A child is always opened
/// without following a reparse point, and a name-surrogate reparse point
/// (junction, symlink, mount point) is refused as a folder or file.
///
/// The handle is opened without FILE_SHARE_DELETE, so while it is open the
/// folder cannot be renamed or deleted, and NTFS refuses to rename any of its
/// parents either (measured 2026-12-04 on a local NTFS volume, Windows 11:
/// renaming the held folder fails with ERROR_SHARING_VIOLATION, renaming its
/// parent with ERROR_ACCESS_DENIED; other file systems and network shares are
/// not measured).
///
/// POSIX: openat / mkdirat / unlinkat / renameat with O_NOFOLLOW; not built in
/// CI (the project builds on Windows only), and a file is deleted by name
/// after being verified through its descriptor, so there is a window there.
/// @ingroup exportgltf
#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "long_path.h"   // EntryKind

namespace castlemist::exportgltf {

/// Waiting out files other programs hold
/// ---------------------------------------
/// A virus scanner, the search indexer or a sync client opens a file just
/// written, or one about to be replaced, for a moment. Windows then refuses a
/// rename over it, a delete of it or an open of it for now. Every retry loop
/// of DirHandle waits such a refusal out, within a WaitBudget:
///
/// - The refusals waited out are the ones Windows names as another handle's: a
///   sharing violation, and a name "delete pending" (deleted while another
///   handle is still open; NTSTATUS, not the Win32 error, tells it from a
///   denial). A rename refused with access denied is ambiguous: a handle held
///   without delete sharing gives it too. One DELETE open of the destination
///   then says why: a read-only file, a folder, or permissions that deny the
///   delete fail at once; a sharing violation or a pending delete waits. When
///   that probe cannot tell why (it opens, or finds no file), the rename is
///   retried within the same budget, as a held file is, and the error then
///   says Windows denied the rename and the probe could not tell why.
/// - The first attempt of every operation is immediate. The budget is spent
///   only from the first refusal on, by the time that passes until the
///   operation succeeds or gives up: the sleeps between attempts (doubling
///   from 1 ms to kMaxBackoff, each cut to what is left) and the attempts and
///   probes between them, measured on a monotonic clock. No new attempt starts
///   once the budget is spent; a file system call already in flight then may
///   still finish after the deadline, since Windows cannot interrupt it.
/// - One operation may wait kTransientBudget; one skybox export (SkyFolder)
///   waits kExportWait in all, across its operations: a file held for good, or
///   a scanner stuck on the folder, costs the export that once, not once per
///   file. Both are 30 s, the owner's choice of 2026-12-06 ("keep retrying
///   until it finishes, up to 30 s"; R21 L1 made the total shared).
/// - A budget may carry a cancel flag (the export's): every loop checks it
///   before each retry and after each sleep, and gives up at once when it is
///   set, so a cancelled export does not wait out its budget (R24 M1).
///
/// How long one DirHandle operation waits out a file another process holds
/// before it reports the operation as failed.
inline constexpr std::chrono::milliseconds kTransientBudget{30000};

/// The most one whole export (the skybox export, SkyFolder) waits, in all,
/// across every operation it retries.
inline constexpr std::chrono::milliseconds kExportWait{30000};

/// The longest sleep between two attempts of a retry loop: the waits double
/// from 1 ms up to this. 250 ms (50 ms while the budget was 2 s) keeps a 30 s
/// wait to about 130 attempts, each a rename (the marker's with its H1 check
/// read first) or an open, rather than about 600, and a lock let go is still
/// seen within a quarter of a second.
inline constexpr std::chrono::milliseconds kMaxBackoff{250};

/// The budgets the code uses: kTransientBudget per operation and kExportWait
/// per export, unless a test seam on the calling thread says otherwise.
struct WaitLimits {
    std::chrono::milliseconds op = kTransientBudget;      ///< one operation
    std::chrono::milliseconds total = kExportWait;        ///< one whole export
};

/// What the retry loops and SkyFolder of one thread use instead of the
/// defaults (swap_wait_seam_for_tests): shorter limits, so a test that holds a
/// file through the deadline does not wait 30 s, and optionally a clock, so a
/// test can measure what a wait was charged exactly.
struct WaitSeam {
    WaitLimits limits;
    /// The clock the budgets measure on; null: std::chrono::steady_clock.
    std::function<std::chrono::steady_clock::time_point()> now;
    /// The sleep between attempts; null: std::this_thread::sleep_for. A fake
    /// clock's sleep advances its now() by the time asked.
    std::function<void(std::chrono::steady_clock::duration)> sleep;
};

/// The limits in force on the calling thread: the defaults, or its seam's.
WaitLimits wait_limits();

/// Test seam (review R24 L2): use @p seam (null: none, the defaults) on the
/// *calling thread* from now on, and return the one it replaces, which the
/// caller puts back when done (test::ScopedWaitLimits does, so nested scopes
/// restore the outer one). Thread-local by design: it only reaches exports
/// the test runs on its own thread, never another thread's (an application
/// worker), and limits and clock are installed and read as one. @p seam must
/// outlive its use. No production code calls it; for tests only.
const WaitSeam* swap_wait_seam_for_tests(const WaitSeam* seam);

/// The time retries of one operation, or of one whole export, may take (see
/// "Waiting out files other programs hold" above). Each retry loop measures
/// its episode -- from its first refusal until it succeeds or gives up -- on
/// the monotonic clock and charges it here; with an @p outer budget (a whole
/// export's) the same time is charged there too, so the least of the two
/// decides. Zero time left: exactly one attempt. @p cancel (or the outer
/// budget's) stops the waiting when set. Not thread-safe; one per operation.
class WaitBudget {
public:
    using Duration = std::chrono::steady_clock::duration;
    explicit WaitBudget(std::chrono::milliseconds total, WaitBudget* outer = nullptr,
                        const std::atomic<bool>* cancel = nullptr)
        : total_(total), outer_(outer), cancel_(cancel) {}
    /// The time still allowed (the least of this and the outer budget's); never negative.
    Duration left() const;
    /// Charge @p spent of retry time here and to the outer budget.
    void charge(Duration spent);
    /// The time charged here so far.
    Duration used() const { return used_; }
    std::chrono::milliseconds total() const { return total_; }
    /// The cancel flag of this budget or of an outer one is set.
    bool cancelled() const;

private:
    std::chrono::milliseconds total_;
    Duration used_{0};
    WaitBudget* outer_;
    const std::atomic<bool>* cancel_;
};

/// One attempt another process refused for now, seen by a retry loop (R21 L2):
/// a test seam, so a test can release or change what it holds exactly when the
/// code under test has been refused, instead of after a guessed delay.
struct RetryEvent {
    const char* op = "";   ///< "stat", "remove", "rename" or "read"
    std::wstring name;     ///< the child
    long status = 0;       ///< Windows: the NTSTATUS; POSIX: errno
    bool pending = false;  ///< the name is "delete pending"
};

/// Test seam: @p observer runs on every refusal a retry loop of DirHandle
/// treats as transient, before it waits (or gives up). Thread-safe; nullptr
/// clears. For tests only.
void set_retry_observer(std::function<void(const RetryEvent&)> observer);

/// Test seam (R21 M1): delete with the classic disposition only, as a file
/// system without POSIX delete semantics does, so a deleted name stays
/// "delete pending" while another handle is open. For tests only.
void set_classic_delete_for_tests(bool on);

/// What AtomicWrite::precheck found.
enum class Precheck {
    Go,     ///< the rename may go ahead
    Stop,   ///< it must not: stop the write with the check's why
    /// The check could not run for now: another program's handle refused the
    /// read it needs (a sharing violation, or the name delete pending; R24
    /// M3). Waited out like a refused rename, within the same budget; the
    /// check runs again before the next attempt, and only a Go renames.
    Busy,
};

/// Why DirHandle::read_file failed (R24 M3).
enum class ReadError {
    None,
    /// Another program's handle refused the read for now: a sharing violation,
    /// or the name delete pending. Retryable; nothing is known of the bytes.
    Busy,
    Other,   ///< anything else (absent, a folder, no access, an I/O error)
};

/// One handle-relative atomic write (DirHandle::write_atomic): what to do, and
/// what happened.
struct AtomicWrite {
    bool replace = false;            ///< false: never replace an existing name
    WaitBudget* budget = nullptr;    ///< retries draw on it; null: wait_limits().op of the call's own
    /// R21 H1: called right before every rename attempt, the first included;
    /// Stop ends the write with its @p why and nothing is published; Busy is
    /// waited out (Precheck). A replacement that must only replace a file it
    /// validated checks it here, so a retry never publishes over a file that
    /// changed while it waited.
    std::function<Precheck(std::string& why)> precheck;
    bool published = false;   ///< out: the bytes reached the name (also on a close failure after it)
    bool taken = false;       ///< out: replace false and a file holds the name (not one delete pending)
};

/// What a child of a DirHandle is.
struct ChildInfo {
    bool exists = false;
    EntryKind kind = EntryKind::None;   ///< File, Directory, Link (a name-surrogate reparse point)
    uint64_t size = 0;                   ///< bytes, for a File
    uint32_t links = 1;                  ///< hard links, for a File
    std::string id;                      ///< volume + file id (as DirHandle::identity), when read through a handle
};

/// An exclusive lock file held open (DirHandle::lock); the file goes when
/// the lock does. Move-only.
class DirLock {
public:
    DirLock() = default;
    ~DirLock();
    DirLock(DirLock&& o) noexcept;
    DirLock& operator=(DirLock&& o) noexcept;
    DirLock(const DirLock&) = delete;
    DirLock& operator=(const DirLock&) = delete;
    bool held() const;

private:
    friend class DirHandle;
    void release();
#ifdef _WIN32
    void* h_ = nullptr;
#else
    int dir_ = -1;   ///< a dup of the folder's descriptor, to unlink the name relative to it
    int fd_ = -1;
    std::string name_;
#endif
};

/// A folder held open; see the file comment. Move-only.
class DirHandle {
public:
    DirHandle() = default;
    ~DirHandle();
    DirHandle(DirHandle&& o) noexcept;
    DirHandle& operator=(DirHandle&& o) noexcept;
    DirHandle(const DirHandle&) = delete;
    DirHandle& operator=(const DirHandle&) = delete;

    bool valid() const;

    /// Open folder @p p by path. Links *in* @p p, including its last
    /// component, are followed (a parent alias is allowed); what is held is
    /// the folder they lead to. False with @p why when it is not a folder.
    static bool open(const std::filesystem::path& p, DirHandle& out, std::string& why);

    enum class Make { No, IfAbsent, New };
    /// Child folder @p name (one component, never a link). Make::IfAbsent
    /// creates it when missing, Make::New only creates it (fails when it
    /// exists). @p created: set when this call made it.
    bool child_dir(const std::wstring& name, Make make, DirHandle& out, std::string& why,
                   bool* created = nullptr) const;

    /// The names of the folder's entries (not "." or ".."), with their kind.
    bool list(std::vector<std::pair<std::wstring, EntryKind>>& out, std::string& why) const;

    /// What child @p name is, without following a link. info.exists false when absent.
    /// Windows (R21 M1): a name "delete pending" (deleted while another process
    /// still has it open, on a file system without POSIX delete) is waited out
    /// within @p pending, after which it is absent; without a budget, or when
    /// the budget runs out, it fails saying the name is still being deleted.
    /// Any other refusal (access denied by permissions) fails at once.
    bool stat(const std::wstring& name, ChildInfo& info, std::string& why, WaitBudget* pending = nullptr) const;

    /// The bytes of child file @p name; refused when it is not a plain file.
    /// Windows (R24 M3): an open refused by another program's handle (a
    /// sharing violation: a reader that denies read sharing; or the name
    /// delete pending) is retried within @p budget; without one, or when it
    /// runs out, it fails with @p error ReadError::Busy, so a caller can tell
    /// "not readable for now" from what the bytes say. Anything else fails
    /// at once (ReadError::Other).
    bool read_file(const std::wstring& name, std::string& bytes, ChildInfo& info, std::string& why,
                   WaitBudget* budget = nullptr, ReadError* error = nullptr) const;

    /// Delete child file @p name after @p verify accepts its bytes, both through
    /// one handle that is opened without following a link and denies writers.
    /// A read-only file is deleted too. True with @p removed false when absent.
    /// Windows: the delete uses POSIX semantics where the file system has them
    /// (NTFS, Windows 10 1709+), so the name is gone when this returns even
    /// while another process (a virus scanner, the indexer) still has the file
    /// open; elsewhere it falls back to the classic delete, which leaves the
    /// name "delete pending" until that other handle closes. An open refused
    /// by such a handle (a sharing violation), or by a name already delete
    /// pending, is retried within @p budget (null: wait_limits().op); a pending
    /// name that goes away was not ours to delete any more (true, @p removed
    /// false). Access denied by permissions fails at once. Only a file system
    /// that does not support the POSIX flag or the extended class falls back
    /// to the classic delete; any other refusal of the delete is reported.
    bool remove_file_if(const std::wstring& name,
                        const std::function<bool(const std::string& bytes, const ChildInfo&, std::string& why)>& verify,
                        bool& removed, std::string& why, WaitBudget* budget = nullptr) const;

    /// Clear the read-only attribute of child file @p name (not a link).
    bool make_writable(const std::wstring& name, std::string& why) const;

    /// Publish @p size bytes as child @p name through write_atomic's checked
    /// steps (core/write_atomic.h): a temporary file in this folder, written,
    /// flushed, then renamed to @p name relative to this handle. @p replace
    /// false: an existing @p name is never replaced (the rename fails
    /// atomically and the temporary file is removed). The rename is not
    /// write-through (unlike write_atomic's MOVEFILE_WRITE_THROUGH); the data
    /// is flushed before it, and NTFS journals the rename. @p published
    /// (review R8-5): set when the bytes reached @p name, apart from the
    /// result (a close failure after the rename returns false with it set).
    /// After a failure the temporary file is removed only through the handle
    /// that created it; when that fails it is left and the error names it.
    ///
    /// Windows: a rename refused for now is retried, backing off from 1 ms to
    /// kMaxBackoff, within w.budget (WaitBudget), and w.precheck runs before
    /// every attempt (a Busy check is waited out the same way). The NTSTATUS
    /// decides (R21 M4): a sharing violation or a delete pending on @p name
    /// waits. Access denied is ambiguous, since a handle another process holds
    /// on @p name without delete sharing (a virus scanner reading a file just
    /// written, an indexer) gives it too, so @p name is probed through one
    /// DELETE open: a read-only or directory target, or a probe refused by
    /// permissions, fails at once ("the destination's permissions do not allow
    /// replacing it"); a probe refused by sharing or a pending delete waits. A
    /// denial the probe cannot explain (the probe opens: whatever refused has
    /// let go, or the refusal is not about @p name) is retried too, within the
    /// same budget, then fails saying Windows denied the rename and the probe
    /// could not tell why ("still refused"). With w.replace false, a name
    /// taken by a file fails at once with w.taken set (R21 M2: a user's file
    /// that appeared after the caller looked); a name only delete pending
    /// waits. A cancelled budget stops the waiting; the temporary file is
    /// removed as after any failure.
    bool write_atomic(const std::wstring& name, const void* data, size_t size, AtomicWrite& w,
                      std::string& error) const;
    /// write_atomic with a default AtomicWrite (its own wait_limits().op, no precheck).
    bool write_atomic(const std::wstring& name, const void* data, size_t size, bool replace, std::string& error,
                      bool* published = nullptr) const;

    /// Take the exclusive lock file @p name in this folder (review R8-2):
    /// created new, never opened or replaced when something is already there
    /// (Windows: FILE_CREATE with delete-on-close, no sharing, so the file goes
    /// with the handle, a crash included; POSIX: O_EXCL, unlinked on release).
    /// False with @p why "busy or stale lock: <path> ..." when the name is
    /// taken, or another reason when it cannot be created.
    bool lock(const std::wstring& name, DirLock& out, std::string& why) const;

    /// Volume serial number + 128-bit file id (Windows FileIdInfo; POSIX st_dev + st_ino).
    std::string identity() const;

    /// True when path @p p, opened now, is the very folder this handle holds.
    bool is_at(const std::filesystem::path& p) const;

    /// The folder's name for messages.
    const std::string& shown() const { return shown_; }

private:
#ifdef _WIN32
    void* h_ = nullptr;
#else
    int fd_ = -1;
#endif
    std::string shown_;
};

/// @p name is one plain name: not empty, `.` or `..`, no separator.
bool plain_name(const std::wstring& name);

} // namespace castlemist::exportgltf
