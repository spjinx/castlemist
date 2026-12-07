#ifndef CASTLEMIST_CHARACTER_KEY_SOURCE_H
#define CASTLEMIST_CHARACTER_KEY_SOURCE_H

// Where a command-line tool takes a GW2 API key from, and keeping copies of a
// key short-lived (T09b-F04).
//
// A key given as `--key KEY` is visible to every process on the machine (the
// command line) and lands in shell history. The other sources are not:
//   --key-name NAME   a key saved with Manage keys: the protected store
//                     (key_vault.h, KEY1), or api_keys.json with the opt-in
//   --key-stdin       the first line of standard input
//   GW2_API_KEY       the environment, used only when no key flag is given; it
//                     is removed from this process's environment once read, so
//                     child processes (Blender) never inherit it
// `--key` still works and prints a warning.

#include <functional>
#include <istream>
#include <optional>
#include <string>
#include <vector>

namespace castlemist::character {

/// Name of the environment variable read by resolve_api_key().
constexpr const char* kApiKeyEnv = "GW2_API_KEY";

/// Overwrites the characters of `s` (in a way the optimiser keeps) and empties
/// it. Reduces how long a secret stays readable in this process's memory; it
/// cannot reach copies made elsewhere (WinHTTP, the JSON parser, argv).
void secure_wipe(std::string& s);
void secure_wipe(std::wstring& s);

/// R12: wipes @p s (secure_wipe) when the scope ends, also when an exception (an allocation
/// failure) unwinds it, so a buffer holding keys is never freed unwiped.
class WipeOnExit {
public:
    explicit WipeOnExit(std::string& s) : s_(s) {}
    WipeOnExit(const WipeOnExit&) = delete;
    WipeOnExit& operator=(const WipeOnExit&) = delete;
    ~WipeOnExit() { secure_wipe(s_); }

private:
    std::string& s_;
};

/// The key flags of one command line; nullopt / false when not given. The
/// --key value is wiped when the flags go (R10), also on an exception.
struct KeyFlags {
    std::optional<std::string> key;       // --key KEY
    bool key_stdin = false;               // --key-stdin
    std::optional<std::string> key_name;  // --key-name NAME

    KeyFlags() = default;
    KeyFlags(const KeyFlags&) = default;
    KeyFlags(KeyFlags&&) = default;
    KeyFlags& operator=(const KeyFlags&) = default;
    KeyFlags& operator=(KeyFlags&&) = default;
    ~KeyFlags() { clear(); }
    /// No flags; the --key value wiped first.
    void clear() {
        if (key) secure_wipe(*key);
        key.reset();
        key_stdin = false;
        key_name.reset();
    }
};

struct ResolvedKey {
    std::string key;      // empty when `error` is set; wiped when this goes (R10)
    std::string source;   // "--key", "--key-stdin", "--key-name", "GW2_API_KEY"
    std::string warning;  // non-empty for --key: print it, never the key
    std::string error;

    ResolvedKey() = default;
    ResolvedKey(const ResolvedKey&) = delete;
    ResolvedKey(ResolvedKey&&) = default;
    ResolvedKey& operator=(const ResolvedKey&) = delete;
    ResolvedKey& operator=(ResolvedKey&&) = default;
    ~ResolvedKey() { secure_wipe(key); }
};

/// R10: take the key flags out of a command line before anything else parses
/// it, so no general argument table ever holds the key. Scans argv[start..argc)
/// for --key VALUE, --key-stdin and --key-name VALUE (a value is the next
/// argument, which must not start with "--", as everywhere in the CLI); each
/// may appear at most once, and --key and --key-name need their value. The
/// --key value is wiped in argv once copied into @p flags (the process command
/// line the OS keeps is out of reach). Returns the remaining arguments in
/// order, as pointers into argv; on a repeated flag or a missing value,
/// @p error is set, @p flags holds nothing, and the result is empty.
std::vector<char*> take_key_flags(int argc, char** argv, int start, KeyFlags& flags, std::string& error);

/// Picks the key from exactly one source. More than one flag is an error;
/// with no flag, `env_key` (already taken out of the environment) is used.
/// `saved(name, error)` looks up a saved key, returning nullopt with `error`
/// set when it can't. Keys are trimmed of surrounding whitespace; an empty
/// key is an error. `env_key` is wiped whether used or not.
ResolvedKey resolve_api_key(const KeyFlags& flags, std::optional<std::string> env_key, std::istream& in,
                            const std::function<std::optional<std::string>(const std::string& name,
                                                                           std::string& error)>& saved);

/// Reads environment variable `name` (UTF-8) and removes it from this
/// process's environment (Win32 block and the C runtime's copy). nullopt when
/// it is unset.
std::optional<std::string> take_env_secret(const char* name);

} // namespace castlemist::character

#endif // CASTLEMIST_CHARACTER_KEY_SOURCE_H
