/// @file
/// @brief write_atomic: replace a file with new bytes all at once (contract K8a).
/// @ingroup core
///
/// The one atomic file writer of the code base (C2 item 3, K8a/c), shared with
/// DirHandle::write_atomic (exportgltf/owned_dir.h), which runs the same
/// checked steps relative to a held folder. Through it: the key and look
/// stores, the world and materials manifests and shader facts, sky images,
/// textures, the content map, avatar manifests, the skillfx export (all its
/// JSON, R10), the browser caches and `gw2dat_cli character --out` (R10).
///
/// Not every writer (R10, the claim corrected): other writers still use
/// std::ofstream / fopen directly and can leave a truncated file when they
/// fail part way: the glTF, model, particle, sound, NPC and character
/// exporters, the world cells, splats, probes and Unity terrain files (the
/// world export writes its manifest last, so such a folder reads as
/// incomplete), UI save-as and debug dumps of the viewers and hosts, and
/// data_status. Append-only logs are not replaced whole by design
/// (content_names.tsv is checked and cut back; the Unity
/// transfer_report.txt). Each direct writer is a candidate for conversion.
///
/// The bytes go to a temporary file beside the target, created exclusively
/// under a unique name, written and flushed to disk, each step checked; only
/// then is it renamed over the target. A reader therefore sees the old file or
/// the new one, never a half-written one, and a failure at any step leaves the
/// target as it was and removes the temporary file (checked: when that removal
/// fails too, the error names the file left behind). Paths past MAX_PATH work
/// (core/long_path.h).
///
/// The temporary name is the target's name plus a unique tag
/// (`<name>.tmp-<pid>-<seq>-<n>`); when that would pass the 255-character
/// limit for one name it is a short one of its own (`.<16 hex>.tmp`), so a
/// target whose own name fits can always be written. Neither form is ever a
/// fixed name: an existing file is never opened, truncated or removed.
///
/// Windows (review R8-4): the temporary file stays open, denying every other
/// opener, from creation until it is renamed or removed, and both the rename
/// (FileRenameInfo, replacing the target) and a removal after a failure go
/// through that one handle, never through its name. So nothing can take the
/// temporary name's place and be published or deleted instead of it. The
/// handle is closed after the rename; a close failure then is reported, but
/// the target already holds the new bytes. The rename is not write-through
/// (the data is flushed before it, and NTFS journals the rename).
///
/// A target held open by a reader that does not share delete access refuses
/// the rename; WriteAtomicOptions::replace_budget retries it for a while (the
/// skillfx writers wait up to 5 s; the default is one attempt). The
/// handle-relative DirHandle::write_atomic has a retry policy of its own,
/// described with it (exportgltf/owned_dir.h). A target that can never be
/// replaced (a directory, a read-only file, or permissions that deny it) fails
/// at once, the error saying which.
#pragma once

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <system_error>

namespace castlemist::core {

/// Per-call options of write_atomic.
struct WriteAtomicOptions {
    /// How long a rename refused by another open handle on the target (a
    /// reader without delete sharing, a delete pending) is retried, backing
    /// off from 1 to 50 ms. Zero: one attempt.
    std::chrono::milliseconds replace_budget{0};
    /// Called with the temporary file's path once its bytes are on disk, just
    /// before the rename. An exception from it removes the temporary file and
    /// propagates unchanged; when that removal fails, a std::runtime_error
    /// naming the file left behind is thrown instead, with the original nested
    /// (std::throw_with_nested). For tests.
    std::function<void(const std::filesystem::path& temp)> before_replace;
    /// R10: give the new file the security of the file it replaces. Windows:
    /// the target's DACL (its explicit entries and whether it is protected
    /// from inheritance) is set on the temporary file right after it is
    /// created, before any byte is written, so a file the user locked down
    /// (an API key file) stays locked down; reading or applying it failing
    /// fails the write (Create step). POSIX: the target's permission bits.
    /// No effect when the target does not exist yet.
    bool keep_security = false;
    /// KEY1: give the new file an explicit, protected DACL granting full
    /// access to the current user and SYSTEM only, set as the temporary file
    /// is created (before any byte is written), whatever the target or its
    /// folder had. Takes precedence over keep_security. Failing to build it
    /// fails the write (Create step). POSIX: mode 0600.
    bool owner_only = false;
    /// R12: publish only if the target does not exist. The rename does not
    /// replace: an existing target (one that appeared after the caller looked)
    /// fails the write at the Replace step and is left exactly as it is.
    /// Windows: FileRenameInfo with ReplaceIfExists FALSE (ERROR_ALREADY_EXISTS).
    /// POSIX: link() then unlink() of the temporary name (EEXIST).
    bool no_replace = false;
};

/// Write @p size bytes at @p data to @p target, replacing it atomically.
/// The parent folder must exist. False with @p error (naming the step and
/// the path) on any failure; the target is then untouched, except after a
/// failure to close the file once it was renamed ("cannot close (after
/// publishing)"), when the target already holds the new bytes. @p published
/// (R10), when given, tells the two apart as DirHandle::write_atomic does:
/// it is set when the bytes reached the target name, whatever the result, so
/// a caller that must not leave a failed output visible can remove it.
bool write_atomic(const std::filesystem::path& target, const void* data, size_t size, std::string& error,
                  const WriteAtomicOptions& options = {}, bool* published = nullptr);

/// write_atomic for text or bytes held in a string.
inline bool write_atomic(const std::filesystem::path& target, std::string_view bytes, std::string& error,
                         const WriteAtomicOptions& options = {}, bool* published = nullptr) {
    return write_atomic(target, bytes.data(), bytes.size(), error, options, published);
}

/// The checked steps of one atomic write, in order (Replace comes before Close:
/// both writers rename through the open temp file). Cleanup is the removal of
/// the temporary file after a failed step.
enum class AtomicStep { Create, Write, Flush, Close, Replace, Cleanup };

/// Test seam (review R4 S5): when set, @p hook runs before each step of every
/// atomic write (both writers) with the step and the temporary file's path
/// (empty before Create); a non-zero return makes that step fail with that OS
/// error code (Windows: a Win32 error, POSIX: an errno) without doing it. An
/// injected Cleanup failure leaves the temporary file in place. Thread-safe;
/// pass nullptr to clear. For tests only.
void set_write_atomic_fault_hook(std::function<unsigned long(AtomicStep, const std::string& temp)> hook);

namespace detail {

/// The OS operations of one atomic write; run_write_atomic sequences them,
/// checks each, applies the test seam and removes the temporary file after a
/// failure (a scope guard covers an exception). Each returns an empty
/// error_code on success.
struct AtomicOps {
    bool publishBeforeClose = false;   ///< rename through the open temp handle, then close
    /// A new temporary file, exclusively; @p collision: the name was taken, try another.
    std::function<std::error_code(unsigned attempt, bool& collision)> create;
    std::function<std::error_code(const unsigned char* p, size_t n, size_t& wrote)> write;
    std::function<std::error_code()> flush, close, publish;
    /// Remove the temporary file (closing it first when it is still open);
    /// absent counts as removed.
    std::function<std::error_code()> remove_temp;
    /// Close the temporary file without removing it (after an injected
    /// Cleanup failure). Idempotent.
    std::function<void()> release;
    /// The temporary file's path, for messages and the seam.
    std::function<std::string()> temp_shown;
    /// Optional: runs just before Replace (WriteAtomicOptions::before_replace).
    std::function<void()> before_replace;
    /// Set by an operation that failed to say why in words (" (the destination
    /// is read-only or a directory)"); appended to that step's error.
    std::string why;
};

/// Sequence @p ops for @p size bytes at @p data, @p target_shown naming the
/// target in messages. False with @p error naming the step, the target and,
/// when the temporary file could not be removed, its path. @p published
/// (review R8-5), when given, is set when the bytes reached the target name,
/// apart from the result: false with *published true is a failure after
/// publication (closing the file), and the target then holds the new bytes.
bool run_write_atomic(const std::string& target_shown, const void* data, size_t size, AtomicOps& ops,
                      std::string& error, bool* published = nullptr);

/// The temporary name's suffix for attempt @p attempt: unique across threads
/// and processes (pid, counter, clock).
std::string temp_tag(unsigned attempt);

/// The temporary file name for a target named @p name: name + temp_tag(), or,
/// when that passes 255 characters, `.<16 hex>.tmp` (unique the same way).
std::wstring temp_name(const std::wstring& name, unsigned attempt);

} // namespace detail

} // namespace castlemist::core
