#include "castlemist/character/key_source.h"

#include <cstdlib>
#include <cstring>
#include <utility>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace castlemist::character {

namespace {

// Trimmed copy of `s`, for keys pasted with a stray space or a CRLF.
std::string trimmed(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    const size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::wstring widen(const char* s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (n <= 1) return {};
    std::wstring w(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
    return w;
}

} // namespace

// The whole buffer, not just size(): an erase or a shorter assignment leaves old
// characters past the end. resize() up to capacity() never reallocates.
void secure_wipe(std::string& s) {
    s.resize(s.capacity());
    SecureZeroMemory(s.data(), s.size());
    s.clear();
}

void secure_wipe(std::wstring& s) {
    s.resize(s.capacity());
    SecureZeroMemory(s.data(), s.size() * sizeof(wchar_t));
    s.clear();
}

ResolvedKey resolve_api_key(const KeyFlags& flags, std::optional<std::string> env_key, std::istream& in,
                            const std::function<std::optional<std::string>(const std::string&, std::string&)>& saved) {
    ResolvedKey r;
    const int given = int(flags.key.has_value()) + int(flags.key_stdin) + int(flags.key_name.has_value());
    if (given > 1) {
        r.error = "give only one of --key-name, --key-stdin and --key";
    } else if (flags.key) {
        r.source = "--key";
        r.key = trimmed(*flags.key);
        r.warning = "--key puts the API key on the command line, where other programs and shell history can "
                    "read it; prefer --key-name, --key-stdin or the " + std::string(kApiKeyEnv) +
                    " environment variable";
    } else if (flags.key_stdin) {
        r.source = "--key-stdin";
        std::string line;
        line.reserve(256);   // one allocation for any real key, so no freed copy is left behind
        std::getline(in, line);
        r.key = trimmed(line);
        secure_wipe(line);
    } else if (flags.key_name) {
        r.source = "--key-name";
        std::optional<std::string> k = saved(*flags.key_name, r.error);
        if (k) {
            r.key = trimmed(*k);
            secure_wipe(*k);
        } else if (r.error.empty()) {
            r.error = "no saved key named '" + *flags.key_name + "'";
        }
    } else if (env_key) {
        r.source = kApiKeyEnv;
        r.key = trimmed(*env_key);
    } else {
        r.error = "need --key-name NAME, --key-stdin or the " + std::string(kApiKeyEnv) +
                  " environment variable (or --key KEY, which other programs can see)";
    }
    if (env_key) secure_wipe(*env_key);
    if (r.error.empty() && r.key.empty()) r.error = "the API key from " + r.source + " is empty";
    if (!r.error.empty()) secure_wipe(r.key);
    return r;
}

std::vector<char*> take_key_flags(int argc, char** argv, int start, KeyFlags& flags, std::string& error) {
    error.clear();
    flags.clear();
    std::vector<char*> rest;
    const auto refuse = [&](const std::string& why) {
        error = why;
        flags.clear();
        rest.clear();
        return rest;
    };
    bool seen_key = false, seen_stdin = false, seen_name = false;
    for (int i = start; i < argc; ++i) {
        const char* tok = argv[i];
        const bool is_key = std::strcmp(tok, "--key") == 0, is_name = std::strcmp(tok, "--key-name") == 0;
        if (std::strcmp(tok, "--key-stdin") == 0) {
            if (seen_stdin) return refuse("--key-stdin is given more than once");
            // R12: it takes no value; a stray word after it was silently dropped before.
            if (i + 1 < argc && std::strncmp(argv[i + 1], "--", 2) != 0)
                return refuse("--key-stdin takes no value (the key is read from standard input)");
            seen_stdin = true;
            flags.key_stdin = true;
            continue;
        }
        if (!is_key && !is_name) {
            rest.push_back(argv[i]);
            continue;
        }
        bool& seen = is_key ? seen_key : seen_name;
        if (seen) return refuse(std::string(tok) + " is given more than once");
        seen = true;
        if (i + 1 >= argc || std::strncmp(argv[i + 1], "--", 2) == 0)
            return refuse(std::string(tok) + (is_key ? " needs the key after it" : " needs a saved key's name after it"));
        char* value = argv[++i];
        if (is_key) {
            flags.key.emplace(value);
            SecureZeroMemory(value, std::strlen(value));   // argv's copy (not the OS command line)
        } else {
            flags.key_name.emplace(value);
        }
    }
    return rest;
}

std::optional<std::string> take_env_secret(const char* name) {
    const std::wstring wname = widen(name);
    if (wname.empty()) return std::nullopt;
    const DWORD n = GetEnvironmentVariableW(wname.c_str(), nullptr, 0);
    if (n == 0) return std::nullopt;   // unset (an empty value reads as unset too)
    std::wstring w(n, L'\0');
    const DWORD got = GetEnvironmentVariableW(wname.c_str(), w.data(), n);
    w.resize(got < n ? got : 0);
    std::string out;
    if (!w.empty()) {
        const int m = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        if (m > 0) {
            out.resize(static_cast<size_t>(m));
            WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), m, nullptr, nullptr);
        }
    }
    secure_wipe(w);
    // Both copies: the C runtime keeps its own environment table (getenv, _spawn*), Win32 the
    // block CreateProcess hands to children. An empty value removes the variable from both.
    _wputenv_s(wname.c_str(), L"");
    SetEnvironmentVariableW(wname.c_str(), nullptr);
    return out;
}

} // namespace castlemist::character
