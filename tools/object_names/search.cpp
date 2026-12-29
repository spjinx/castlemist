// Research aid: hash candidate object names and print every one whose name code is carried
// by some content object. An object's code is the hash of its bare name, with no folder in
// front. A hit proves nothing by itself: the Python tools weigh it against the number of
// names tried (docs/research/gw2-content-objects.md).
//
// Build (from the repository root, optimised, -static so it runs without the MinGW DLLs on
// PATH; it is not part of the CMake build):
//   g++ -O2 -static -std=c++20 -Iinclude tools/object_names/search.cpp src/format/content_names.cpp
//       src/format/content_namespace_table.cpp src/core/sha256.cpp -o <scratch>/obj_search.exe
//
// Usage: obj_search <codes.txt> <bases.txt> <plain|numbered> [threads]
//        obj_search <codes.txt> <bases.txt> join <tails.txt> [threads]
//   codes.txt  one five-character object code per line (distinct)
//   bases.txt  one candidate name per line (printable ASCII, at most 200 characters)
//   plain      hash each base as written
//   numbered   hash each base followed by a separator ("", " ", "_", "-") and a number:
//              0..999 as written, 00..09 and 000..099; also "base (n)"
//   join       hash each base followed by each line of tails.txt, taken as written (a tail
//              keeps the spaces in front of it, so it brings its own separator)
// Output: code <TAB> name <TAB> base <TAB> format <TAB> number, one line per match
// (format and number are -1 for plain; for join they are -2 and the tail's line number).
// "#attempts <n>" on stderr counts the hashes made.
#include "name_code.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace name_code;

namespace {

constexpr const char* kSeparators[] = {"", " ", "_", "-"};
std::vector<std::string> read_names(const char* path) {
    std::vector<std::string> out;
    std::string line;
    for (std::ifstream in(path); std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        bool ok = !line.empty() && line.size() <= kMaxName;
        for (const unsigned char c : line) ok = ok && c >= 0x20 && c <= 0x7e;
        if (ok) out.push_back(line);
    }
    return out;
}

/// What is put behind a base, and how the output names it.
struct Tail {
    std::string text;
    int format = -1;
    int number = -1;
};

/// Every separator and number of the "numbered" mode.
std::vector<Tail> number_tails() {
    std::vector<Tail> out;
    const auto add = [&](const char* before, const char* shape, int format, int n) {
        char digits[16];
        std::snprintf(digits, sizeof digits, shape, n);
        out.push_back({std::string(before) + digits, format, n});
    };
    for (int s = 0; s < 4; ++s)
        for (int n = 0; n < 1000; ++n) {
            add(kSeparators[s], "%d", s * 4, n);
            if (n < 10) add(kSeparators[s], "%02d", s * 4 + 1, n);
            if (n < 100) add(kSeparators[s], "%03d", s * 4 + 2, n);
        }
    for (int n = 0; n < 100; ++n) add("", " (%d)", 16, n);
    return out;
}

} // namespace

int main(int argc, char** argv) {
    const std::string mode = argc > 3 ? argv[3] : "";
    const bool join = mode == "join";
    if ((mode != "plain" && mode != "numbered" && !join) || (join && argc < 5)) {
        std::cerr << "usage: obj_search <codes.txt> <bases.txt> <plain|numbered|join tails.txt> [threads]\n";
        return 2;
    }
    std::vector<uint64_t> codes(size_t{1} << 24);  // one bit per possible code
    std::string line;
    for (std::ifstream in(argv[1]); std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() != 5) continue;
        const uint32_t code = unpack_code(line);
        codes[code >> 6] |= uint64_t{1} << (code & 63);
    }
    const std::vector<std::string> bases = read_names(argv[2]);
    std::vector<Tail> tails;
    if (mode == "numbered") tails = number_tails();
    if (join)
        for (const std::string& text : read_names(argv[4])) tails.push_back({text, -2, static_cast<int>(tails.size())});
    const int threads_at = join ? 5 : 4;
    const unsigned threads = argc > threads_at ? static_cast<unsigned>(std::max(1, std::atoi(argv[threads_at]))) : 4;

    const bool fast = has_fast_code();
    std::atomic<size_t> next{0};
    std::atomic<unsigned long long> attempts{0};
    std::mutex out;
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < threads; ++t) {
        pool.emplace_back([&] {
            std::string found, name;
            unsigned long long mine = 0;
            const auto try_name = [&](const std::string& base, int format, int number) {
                if (name.size() > kMaxName) return;
                ++mine;
                const uint32_t code = fast ? fast_code(name.data(), name.size()) : slow_code(name.data(), name.size());
                if (!(codes[code >> 6] >> (code & 63) & 1)) return;
                found += pack_code(code) + '\t' + name + '\t' + base + '\t' + std::to_string(format) + '\t' +
                         std::to_string(number) + '\n';
            };
            for (size_t i; (i = next.fetch_add(1)) < bases.size();) {
                const std::string& base = bases[i];
                if (mode == "plain") {
                    name = base;
                    try_name(base, -1, -1);
                } else {
                    for (const Tail& tail : tails) {
                        name.assign(base).append(tail.text);
                        try_name(base, tail.format, tail.number);
                    }
                }
                if (found.size() > 1 << 16) {
                    const std::lock_guard lock(out);
                    std::fwrite(found.data(), 1, found.size(), stdout);
                    found.clear();
                }
            }
            const std::lock_guard lock(out);
            std::fwrite(found.data(), 1, found.size(), stdout);
            attempts += mine;
        });
    }
    for (auto& t : pool) t.join();
    std::cerr << "#attempts " << attempts.load() << "\n";
    return 0;
}
