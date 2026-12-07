/// @file
/// @brief Tests for where the CLI takes an API key from and for key wiping (key_source.h,
///        T09b-F04). Synthetic keys only; nothing here goes online or reads a real key file.

#include "test_framework.h"

#include "castlemist/character/key_source.h"
#include "castlemist/character/key_store.h"

#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <sstream>
#include <string>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

using namespace castlemist::character;

namespace {

// A saved-key lookup that knows one synthetic name and counts its calls.
struct FakeSaved {
    int calls = 0;
    std::optional<std::string> operator()(const std::string& name, std::string& error) {
        ++calls;
        if (name == "Main") return std::string("TEST-KEY-SAVED-0004");
        error = "no saved key named '" + name + "' in <test>";
        return std::nullopt;
    }
};

ResolvedKey resolve(const KeyFlags& f, std::optional<std::string> env, const std::string& stdin_text,
                    FakeSaved& saved) {
    std::istringstream in(stdin_text);
    return resolve_api_key(f, std::move(env), in, [&](const std::string& n, std::string& e) { return saved(n, e); });
}

} // namespace

CM_TEST(key_source, key_flag_still_works_and_warns_without_echoing_the_key) {
    FakeSaved saved;
    KeyFlags f;
    f.key = "  TEST-KEY-FLAG-0001 \r\n";
    ResolvedKey r = resolve(f, std::nullopt, "", saved);
    CHECK(r.error.empty());
    CHECK(r.key == "TEST-KEY-FLAG-0001");
    CHECK(r.source == "--key");
    CHECK(!r.warning.empty());
    CHECK(r.warning.find("TEST-KEY") == std::string::npos);
    CHECK(r.warning.find(kApiKeyEnv) != std::string::npos);
}

CM_TEST(key_source, key_stdin_reads_the_first_line) {
    FakeSaved saved;
    KeyFlags f;
    f.key_stdin = true;
    ResolvedKey r = resolve(f, std::nullopt, "TEST-KEY-STDIN-0002\r\nnot read\n", saved);
    CHECK(r.error.empty());
    CHECK(r.key == "TEST-KEY-STDIN-0002");
    CHECK(r.source == "--key-stdin");
    CHECK(r.warning.empty());
}

CM_TEST(key_source, empty_stdin_is_an_error) {
    FakeSaved saved;
    KeyFlags f;
    f.key_stdin = true;
    ResolvedKey r = resolve(f, std::nullopt, "   \n", saved);
    CHECK(!r.error.empty());
    CHECK(r.key.empty());
}

CM_TEST(key_source, environment_is_used_only_without_a_key_flag) {
    FakeSaved saved;
    ResolvedKey r = resolve(KeyFlags{}, std::string("TEST-KEY-ENV-0003"), "", saved);
    CHECK(r.error.empty());
    CHECK(r.key == "TEST-KEY-ENV-0003");
    CHECK(r.source == kApiKeyEnv);
    CHECK(r.warning.empty());

    KeyFlags named;
    named.key_name = "Main";
    r = resolve(named, std::string("TEST-KEY-ENV-0003"), "", saved);
    CHECK(r.error.empty());
    CHECK(r.key == "TEST-KEY-SAVED-0004");
    CHECK(r.source == "--key-name");
    CHECK_EQ(saved.calls, 1);
}

CM_TEST(key_source, unknown_saved_name_reports_the_lookup_error) {
    FakeSaved saved;
    KeyFlags f;
    f.key_name = "Nope";
    ResolvedKey r = resolve(f, std::nullopt, "", saved);
    CHECK(r.key.empty());
    CHECK(r.error.find("Nope") != std::string::npos);
}

CM_TEST(key_source, more_than_one_flag_is_refused_before_any_lookup) {
    FakeSaved saved;
    KeyFlags f;
    f.key = "TEST-KEY-FLAG-0001";
    f.key_name = "Main";
    ResolvedKey r = resolve(f, std::nullopt, "", saved);
    CHECK(!r.error.empty());
    CHECK(r.key.empty());
    CHECK_EQ(saved.calls, 0);

    KeyFlags g;
    g.key_stdin = true;
    g.key_name = "Main";
    r = resolve(g, std::nullopt, "TEST-KEY-STDIN-0002\n", saved);
    CHECK(!r.error.empty());
    CHECK(r.key.empty());
}

CM_TEST(key_source, no_source_names_every_way_to_give_a_key) {
    FakeSaved saved;
    ResolvedKey r = resolve(KeyFlags{}, std::nullopt, "TEST-KEY-STDIN-0002\n", saved);   // stdin unread without the flag
    CHECK(r.key.empty());
    CHECK(r.error.find("--key-name") != std::string::npos);
    CHECK(r.error.find("--key-stdin") != std::string::npos);
    CHECK(r.error.find(kApiKeyEnv) != std::string::npos);
}

// The CLI hands the variable's value over and drops it from both environment copies, so a
// child process (Blender) cannot inherit it.
CM_TEST(key_source, take_env_secret_removes_the_variable) {
    const char* name = "CM_TEST_API_KEY_SOURCE";
    CHECK_EQ(_putenv_s(name, "TEST-KEY-ENV-0005"), 0);
    CHECK(std::getenv(name) != nullptr);
    std::optional<std::string> v = take_env_secret(name);
    CHECK(v.has_value());
    CHECK(v && *v == "TEST-KEY-ENV-0005");
    CHECK(std::getenv(name) == nullptr);
    CHECK_EQ(GetEnvironmentVariableW(L"CM_TEST_API_KEY_SOURCE", nullptr, 0), 0ul);
    CHECK(!take_env_secret(name).has_value());
}

CM_TEST(key_source, secure_wipe_zeroes_the_whole_buffer) {
    std::string s = "TEST-KEY-WIPE-0006-0000-0000-0000-0000-0000-0000-0000-0000-0000-0000-0000";
    s.resize(20);   // characters past the end stay in the buffer
    const char* p = s.data();
    const size_t cap = s.capacity();
    secure_wipe(s);
    CHECK(s.empty());
    CHECK(s.data() == p);   // same buffer, still owned: safe to inspect
    bool all_zero = true;
    for (size_t i = 0; i < cap; ++i) all_zero = all_zero && p[i] == '\0';
    CHECK(all_zero);

    std::wstring w = L"TEST-KEY-WIPE-0007-0000-0000-0000";
    secure_wipe(w);
    CHECK(w.empty());
}

CM_TEST(key_store, clear_forgets_every_key) {
    KeyStore ks;
    ks.add("One", "TEST-KEY-0008");
    ks.add("Two", "TEST-KEY-0009");
    ks.clear();
    CHECK(ks.list().empty());
    CHECK(ks.get("One") == nullptr);
}

// ---- R10: the key flags come out of the command line before anything else parses it ----------

namespace {

// A writable argv over @p words (take_key_flags wipes the --key value in place).
struct Argv {
    std::vector<std::vector<char>> store;
    std::vector<char*> ptrs;
    explicit Argv(std::initializer_list<const char*> words) {
        for (const char* w : words) store.emplace_back(w, w + std::strlen(w) + 1);
        for (auto& s : store) ptrs.push_back(s.data());
    }
    int argc() const { return static_cast<int>(ptrs.size()); }
    char** argv() { return ptrs.data(); }
};

std::vector<std::string> strings(const std::vector<char*>& v) {
    std::vector<std::string> out;
    for (const char* p : v) out.emplace_back(p);
    return out;
}

} // namespace

CM_TEST(key_source, key_flags_are_taken_out_and_the_rest_kept_in_order) {
    Argv a{"cli", "character", "--character", "Someone", "--key", "TEST-KEY-ARGV-0004", "--tab", "2"};
    KeyFlags f;
    std::string err;
    const std::vector<char*> rest = take_key_flags(a.argc(), a.argv(), 2, f, err);
    CHECK(err.empty());
    CHECK(f.key.has_value() && *f.key == "TEST-KEY-ARGV-0004");
    CHECK_FALSE(f.key_stdin);
    CHECK(!f.key_name.has_value());
    CHECK(strings(rest) == (std::vector<std::string>{"--character", "Someone", "--tab", "2"}));
    // argv's copy of the key is wiped (same length, all zero bytes)
    const std::vector<char>& v = a.store[5];
    bool zero = true;
    for (size_t i = 0; i + 1 < v.size(); ++i) zero = zero && v[i] == '\0';
    CHECK(zero);

    Argv b{"cli", "character", "--key-stdin", "--key-name", "Main"};
    KeyFlags g;
    const std::vector<char*> rest2 = take_key_flags(b.argc(), b.argv(), 2, g, err);
    CHECK(err.empty());
    CHECK(g.key_stdin);
    CHECK(g.key_name.has_value() && *g.key_name == "Main");   // two different flags: resolve_api_key refuses
    CHECK(rest2.empty());
}

CM_TEST(key_source, repeated_key_flags_are_refused) {
    const std::vector<std::initializer_list<const char*>> lines = {
        {"cli", "character", "--key-stdin", "--key-stdin"},
        {"cli", "character", "--key", "TEST-KEY-A", "--key", "TEST-KEY-B"},
        {"cli", "character", "--key-name", "One", "--character", "X", "--key-name", "Two"},
    };
    for (const auto& words : lines) {
        Argv a(words);
        KeyFlags f;
        std::string err;
        const std::vector<char*> rest = take_key_flags(a.argc(), a.argv(), 2, f, err);
        CHECK(err.find("more than once") != std::string::npos);
        CHECK(rest.empty());
        CHECK(!f.key.has_value());
        CHECK_FALSE(f.key_stdin);
        CHECK(!f.key_name.has_value());
    }
}

CM_TEST(key_source, a_key_flag_without_its_value_is_refused) {
    for (const auto& words : std::vector<std::initializer_list<const char*>>{
             {"cli", "character", "--key"},
             {"cli", "character", "--key", "--character", "X"},   // not the key "true", nor "--character"
             {"cli", "character", "--key-name"}}) {
        Argv a(words);
        KeyFlags f;
        std::string err;
        take_key_flags(a.argc(), a.argv(), 2, f, err);
        CHECK(err.find("needs") != std::string::npos);
        CHECK(!f.key.has_value());
        CHECK(!f.key_name.has_value());
    }
}

// R12: --key-stdin takes no value; a stray word after it is refused, not dropped.
CM_TEST(key_source, a_value_after_key_stdin_is_refused) {
    Argv a({"gw2dat_cli", "character", "--key-stdin", "stray", "--out", "x"});
    KeyFlags f;
    std::string err;
    const std::vector<char*> rest = take_key_flags(a.argc(), a.argv(), 2, f, err);
    CHECK(err.find("--key-stdin takes no value") != std::string::npos);
    CHECK(rest.empty());
    CHECK_FALSE(f.key_stdin);
    Argv b({"gw2dat_cli", "character", "--key-stdin", "--out", "x"});
    const std::vector<char*> rest2 = take_key_flags(b.argc(), b.argv(), 2, f, err);
    CHECK(err.empty());
    CHECK(f.key_stdin);
    CHECK_EQ(rest2.size(), size_t{2});
}
