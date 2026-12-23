// Research aid: hash candidate object names and print every one whose name code is carried
// by some content object. An object's code is the hash of its bare name, with no folder in
// front. A hit proves nothing by itself: recover.py weighs it against the number of names
// tried (docs/research/gw2-content-objects.md).
//
// Build (from the repository root, optimised, -static so it runs without the MinGW DLLs on
// PATH; it is not part of the CMake build):
//   g++ -O2 -static -std=c++20 -Iinclude tools/object_names/search.cpp src/format/content_names.cpp
//       src/format/content_namespace_table.cpp src/core/sha256.cpp -o <scratch>/obj_search.exe
//
// Usage: obj_search <codes.txt> <bases.txt> <plain|numbered> [threads]
//   codes.txt  one five-character object code per line (distinct)
//   bases.txt  one candidate name per line (printable ASCII, at most 96 characters)
//   plain      hash each base as written
//   numbered   hash each base followed by a separator ("", " ", "_", "-") and a number:
//              0..999 as written, 00..09 and 000..099; also "base (n)"
// Output: code <TAB> name <TAB> base <TAB> format <TAB> number, one line per match
// (format and number are -1 for plain). "#attempts <n>" on stderr counts the hashes made.
#include "castlemist/format/content_names.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

namespace {

constexpr const char* kSeparators[] = {"", " ", "_", "-"};

uint32_t pack_code(const std::u16string& code) {
    uint32_t out = 0;
    for (const char16_t c : code) out = out * 128 + static_cast<uint32_t>(c & 127);
    return out;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 4) {
        std::cerr << "usage: obj_search <codes.txt> <bases.txt> <plain|numbered> [threads]\n";
        return 2;
    }
    std::unordered_set<uint32_t> codes;
    std::string line;
    for (std::ifstream in(argv[1]); std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() == 5) codes.insert(pack_code(std::u16string(line.begin(), line.end())));
    }
    std::vector<std::string> bases;
    for (std::ifstream in(argv[2]); std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        bool ok = !line.empty() && line.size() <= 96;
        for (const unsigned char c : line) ok = ok && c >= 0x20 && c <= 0x7e;
        if (ok) bases.push_back(line);
    }
    const bool numbered = std::string(argv[3]) == "numbered";
    const unsigned threads = argc > 4 ? std::max(1, std::atoi(argv[4])) : 4;

    std::atomic<size_t> next{0};
    std::atomic<unsigned long long> attempts{0};
    std::mutex out;
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < threads; ++t) {
        pool.emplace_back([&] {
            std::string found;
            std::u16string wide;
            unsigned long long mine = 0;
            const auto try_name = [&](const std::string& name, const std::string& base, int format,
                                      int number) {
                wide.assign(name.begin(), name.end());
                ++mine;
                const std::u16string code = castlemist::cschema::mangle_name(wide);
                if (!codes.contains(pack_code(code))) return;
                found.append(code.begin(), code.end());
                found += '\t' + name + '\t' + base + '\t' + std::to_string(format) + '\t' +
                         std::to_string(number) + '\n';
            };
            for (size_t i; (i = next.fetch_add(1)) < bases.size();) {
                const std::string& base = bases[i];
                if (!numbered) {
                    try_name(base, base, -1, -1);
                } else {
                    char digits[16];
                    for (int s = 0; s < 4; ++s) {
                        const std::string stem = base + kSeparators[s];
                        for (int n = 0; n < 1000; ++n) {
                            std::snprintf(digits, sizeof digits, "%d", n);
                            try_name(stem + digits, base, s * 4, n);
                            if (n < 10) {
                                std::snprintf(digits, sizeof digits, "%02d", n);
                                try_name(stem + digits, base, s * 4 + 1, n);
                            }
                            if (n < 100) {
                                std::snprintf(digits, sizeof digits, "%03d", n);
                                try_name(stem + digits, base, s * 4 + 2, n);
                            }
                        }
                    }
                    for (int n = 0; n < 100; ++n)
                        try_name(base + " (" + std::to_string(n) + ")", base, 16, n);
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
