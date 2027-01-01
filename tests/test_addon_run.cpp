/// @file
/// @brief Running an add-on: what it gets, what it does not get, and every way it can go wrong.

#include "addon_fixture.h"
#include "test_framework.h"

#include "castlemist/addon/run.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>

namespace addon = castlemist::addon;
namespace fs = std::filesystem;
using castlemist::test::AddonFolder;

namespace {

const std::string kPack = [] {
    std::string s("PF\5\0\0\0\14\0MODLGEOM", 16);
    const uint32_t size = 24;
    s.append(reinterpret_cast<const char*>(&size), 4);
    s += std::string("\7\0", 2) + std::string(22, '\0');
    return s;
}();

struct Run : AddonFolder {
    addon::Limits limits;
    std::atomic<bool> stop{false};
    addon::Outcome go(const fs::path& folder, const std::string& on = {}) {
        addon::Request r;
        r.bytes = {reinterpret_cast<const uint8_t*>(kPack.data()), kPack.size()};
        r.base_id = 7;
        r.file_ids = {12, 34};
        return addon::run(folder, on, r, limits, &stop, dir / "temp");
    }
    addon::Outcome go(const char* args, const std::string& more = "") { return go(fake("fake", args, more)); }
    /// Nothing of a run stays behind.
    bool clean() const { return fs::is_empty(dir / "temp" / "castlemist-addons"); }
    std::string json_path(const char* name) const { return (dir / name).generic_string(); }
};

const addon::Part* part(const addon::Outcome& o, const char* name) {
    for (const addon::Part& p : o.answer.parts)
        if (p.name == name) return &p;
    return nullptr;
}

/// Whether the process whose number stands in @p file still runs.
bool child_runs(const fs::path& file) {
    const DWORD pid = static_cast<DWORD>(std::strtoul(AddonFolder::read(file).c_str(), nullptr, 10));
    CHECK(pid != 0);
    const HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!h) return false;
    const bool runs = WaitForSingleObject(h, 3000) == WAIT_TIMEOUT;
    CloseHandle(h);
    return runs;
}

} // namespace

CM_TEST(addon_run, it_gets_the_file_and_its_answer_is_read) {
    Run r;
    const addon::Outcome o = r.go(R"(["answer", "two words", "a \"quoted\" one", "C:\\ends with\\", "", "%PATH% & dir > x", "größe"])");
    CHECK_EQ(o.error, std::string());
    CHECK(o.ok);
    CHECK_EQ(o.said, std::string("all good"));
    // Each argument as it was written, whatever is in it; the request comes last.
    const addon::Part* arguments = part(o, "arguments.txt");
    CHECK(arguments != nullptr);
    CHECK(arguments->text.starts_with("[answer]\n[two words]\n[a \"quoted\" one]\n[C:\\ends with\\]\n[]\n[%PATH% & dir > x]\n[größe]\n["));
    CHECK(arguments->text.ends_with("request.json]\n"));

    const addon::Part* request = part(o, "request.txt");
    CHECK(request != nullptr);
    const auto j = nlohmann::json::parse(request->text);
    CHECK_EQ(j["contract"].get<int>(), 1);
    CHECK_EQ(j["base_id"].get<int>(), 7);
    CHECK_EQ(j["file_ids"].size(), size_t(2));
    CHECK_EQ(j["size"].get<size_t>(), kPack.size());
    CHECK_EQ(j["type"].get<std::string>(), std::string("packfile"));
    CHECK_EQ(j["code"].get<std::string>(), std::string("MODL"));
    CHECK_EQ(j["chunks"].size(), size_t(1));
    CHECK_EQ(j["chunks"][0]["name"].get<std::string>(), std::string("GEOM"));
    CHECK_EQ(j["chunks"][0]["version"].get<int>(), 7);
    // These and no more: a new field has to be thought about.
    CHECK_EQ(j.size(), size_t(9));

    const addon::Part* table = part(o, "file.csv");
    CHECK(table && table->kind == addon::Part::Kind::Table);
    CHECK_EQ(table->table.rows.at(0).at(1), std::to_string(kPack.size()));
    CHECK_EQ(o.answer.notes.size(), size_t(1));   // other.xyz
    CHECK(r.clean());
}

CM_TEST(addon_run, its_environment_has_nothing_of_ours) {
    SetEnvironmentVariableW(L"CASTLEMIST_TEST_SECRET", L"1");
    SetEnvironmentVariableW(L"GW2_TEST_SECRET", L"E:/Gw2.dat");
    SetEnvironmentVariableW(L"SOME_TOKEN", L"abc");
    Run r;
    const addon::Outcome o = r.go(R"(["answer"])");
    for (const wchar_t* n : {L"CASTLEMIST_TEST_SECRET", L"GW2_TEST_SECRET", L"SOME_TOKEN"}) SetEnvironmentVariableW(n, nullptr);
    const addon::Part* env = part(o, "environment.txt");
    CHECK(env != nullptr);
    std::string upper = "\n" + env->text;
    std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    for (const char* no : {"\nCASTLEMIST_", "\nGW2_", "SECRET", "\nSOME_TOKEN", "GW2.DAT", "\nAPPDATA=", "\nLOCALAPPDATA=", "\nUSERPROFILE=", "\nUSERNAME="})
        CHECK(upper.find(no) == std::string::npos);
    CHECK(upper.find("\nSYSTEMROOT=") != std::string::npos);
    CHECK(upper.find("\nPATH=") != std::string::npos);
    // Its TEMP is in the folder that goes away.
    CHECK(env->text.find("castlemist-addons") != std::string::npos);
}

CM_TEST(addon_run, only_what_was_switched_on_starts) {
    Run r;
    const fs::path folder = r.fake("fake", R"(["answer"])");
    std::string error;
    const std::string print = addon::fingerprint(folder, error);
    CHECK(r.go(folder, print).ok);
    r.write("fake/extra.txt", "new");
    const addon::Outcome o = r.go(folder, print);
    CHECK_FALSE(o.ok);
    CHECK(o.changed);
    CHECK(o.error.find("off again") != std::string::npos);
    CHECK(r.clean());
}

CM_TEST(addon_run, one_that_fails_says_so) {
    Run r;
    addon::Outcome o = r.go(R"(["error"])");
    CHECK_FALSE(o.ok);
    CHECK(o.error.find("number 3") != std::string::npos);
    CHECK(o.said.find("something is wrong with the file") != std::string::npos);
    CHECK(r.clean());
    Run n;
    o = n.go(R"(["nothing"])");
    CHECK(!o.ok && o.error.find("no answer") != std::string::npos);
    Run gone;
    o = gone.go(gone.dir / "not there");
    CHECK(!o.ok && !o.error.empty());
}

CM_TEST(addon_run, a_crash_is_only_an_error) {
    Run r;
    const addon::Outcome o = r.go(R"(["crash"])");
    CHECK_FALSE(o.ok);
    CHECK(o.error.find("crashed") != std::string::npos);
    CHECK(o.seconds < 15);
    CHECK(r.clean());
}

CM_TEST(addon_run, one_that_hangs_is_ended) {
    Run r;
    r.limits.seconds = 1;
    const addon::Outcome o = r.go(R"(["hang"])");
    CHECK_FALSE(o.ok);
    CHECK(o.error.find("longer than 1 seconds") != std::string::npos);
    CHECK(o.seconds >= 1 && o.seconds < 15);
    CHECK(r.clean());
    // By addon.json's own number.
    Run own;
    CHECK(own.go(R"(["hang"])", R"(, "seconds": 1)").error.find("longer than 1 seconds") != std::string::npos);
}

CM_TEST(addon_run, stop_ends_it) {
    Run r;
    std::thread later([&r] {
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        r.stop = true;
    });
    const addon::Outcome o = r.go(R"(["hang"])");
    later.join();
    CHECK(o.stopped);
    CHECK(o.seconds < 15);
    CHECK(r.clean());
}

CM_TEST(addon_run, one_that_writes_or_prints_without_end_is_ended) {
    Run r;
    r.limits.written = 5 << 20;
    r.limits.seconds = 60;
    addon::Outcome o = r.go(R"(["write"])");
    CHECK(o.error.find("too much") != std::string::npos);
    CHECK(r.clean());
    Run many;
    many.limits.files = 200;
    many.limits.seconds = 60;
    o = many.go(R"(["many"])");
    CHECK(o.error.find("too much") != std::string::npos);
    Run print;
    print.limits.seconds = 1;
    o = print.go(R"(["print"])");
    CHECK(o.error.find("longer than") != std::string::npos);
    CHECK(o.said.size() <= 8 * 1024);
    Run memory;
    memory.limits.memory = 200ull << 20;
    memory.limits.seconds = 60;
    o = memory.go(R"(["memory"])");
    CHECK(!o.ok && o.error.find("ended with an error") != std::string::npos);
}

CM_TEST(addon_run, what_it_started_ends_with_it) {
    Run r;
    const std::string file = r.json_path("child.txt");
    // It ends by itself; its child would go on, with the output held open.
    addon::Outcome o = r.go(("[\"child\", \"" + file + "\"]").c_str());
    CHECK_EQ(o.error, std::string());
    CHECK(o.ok);
    CHECK(o.seconds < 15);
    CHECK_FALSE(child_runs(file));
    CHECK(r.clean());
    Run hang;
    hang.limits.seconds = 1.5;
    const std::string other = hang.json_path("child.txt");
    o = hang.go(("[\"child-hang\", \"" + other + "\"]").c_str());
    CHECK_FALSE(o.ok);
    CHECK_FALSE(child_runs(other));
    // One process at a time: the child cannot start at all.
    Run alone;
    alone.limits.processes = 1;
    CHECK(alone.go(("[\"child\", \"" + alone.json_path("none.txt") + "\"]").c_str()).ok);
    CHECK_FALSE(fs::exists(alone.dir / "none.txt"));
}

CM_TEST(addon_run, an_answer_outside_its_folder_is_not_read) {
    Run r;
    const fs::path secret = r.write("private/secret.txt", "only for me");
    addon::Outcome o = r.go(("[\"links\", \"" + secret.generic_string() + "\"]").c_str());
    CHECK_FALSE(o.ok);
    CHECK(o.answer.parts.empty());
    CHECK(o.answer.notes.size() >= 2);   // a soft link needs a right not every user has
    for (const std::string& n : o.answer.notes) CHECK(n.find("link") != std::string::npos);
    CHECK(r.clean());
    CHECK_EQ(AddonFolder::read(secret), std::string("only for me"));   // and deleting its folder left it alone

    Run swap;
    const fs::path other = swap.write("private/secret.txt", "only for me");
    o = swap.go(("[\"swap\", \"" + other.parent_path().generic_string() + "\"]").c_str());
    CHECK_FALSE(o.ok);
    CHECK(o.answer.parts.empty());
    CHECK(swap.clean());
    CHECK_EQ(AddonFolder::read(other), std::string("only for me"));
}

CM_TEST(addon_run, the_examples_answer) {
    if (addon::find_language("python").empty()) SKIP("Python is not installed");
    for (const char* example : {"chunk-table", "byte-picture"}) {
        Run r;
        const addon::Outcome o = r.go(fs::path(CM_SOURCE_DIR) / "tools" / "addons" / example);
        CHECK_EQ(o.error + o.said, std::string());
        CHECK_EQ(o.answer.parts.size(), size_t(1));
        const addon::Part& p = o.answer.parts[0];
        if (std::string(example) == "chunk-table") {
            CHECK_EQ(p.table.rows.size(), size_t(1));
            CHECK_EQ(p.table.rows[0][1], std::string("GEOM"));
        } else {
            CHECK(p.kind == addon::Part::Kind::Picture);
            CHECK(p.picture.width > 0 && p.picture.rgba.size() == size_t(p.picture.width) * p.picture.height * 4);
        }
        CHECK(r.clean());
    }
}
