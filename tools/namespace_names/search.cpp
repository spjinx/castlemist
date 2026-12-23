// Research aid: hash many candidate words under many known parent names and print every
// word whose name code is one a child of that parent carries. It proves nothing by itself:
// recover.py weighs each hit against the number of words tried (see
// docs/research/gw2-content-namespaces.md).
//
// Build (from the repository root, optimised; it is not part of the CMake build):
//   g++ -O2 -std=c++20 -Iinclude tools/namespace_names/search.cpp src/format/content_names.cpp
//       src/format/content_namespace_table.cpp src/core/sha256.cpp -o <scratch>/ns_search.exe
//
// Usage: ns_search <targets.tsv> <parents.tsv> <words.txt> [threads]
//   targets.tsv  parent row <TAB> code <TAB> id       a child (namespace row or object) to find
//   parents.tsv  parent row <TAB> full name           the proven name of that parent; an empty
//                                                     name hashes the bare word (object names)
//   words.txt    one candidate segment per line (ASCII; others are skipped)
// Output: parent row <TAB> id <TAB> word, one line per (word, child) whose code matches.
// A last line "#attempts <n>" on stderr counts the hashes made.
#include "castlemist/format/content_names.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

struct Parent {
    std::u16string name;
    std::unordered_multimap<std::u16string, std::string> children;  // code -> id
};

std::vector<std::string> split(const std::string& line) {
    std::vector<std::string> out;
    size_t at = 0;
    while (true) {
        const size_t tab = line.find('\t', at);
        out.push_back(line.substr(at, tab == std::string::npos ? tab : tab - at));
        if (tab == std::string::npos) return out;
        at = tab + 1;
    }
}

bool usable(const std::string& word) {
    if (word.empty() || word.size() > castlemist::cschema::kNamespaceSegmentLimit) return false;
    if (word.front() == ' ' || word.back() == ' ') return false;
    for (const unsigned char c : word)
        if (c < 0x20 || c > 0x7e || c == '.') return false;
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 4) {
        std::cerr << "usage: ns_search <targets.tsv> <parents.tsv> <words.txt> [threads]\n";
        return 2;
    }
    std::unordered_map<long, Parent> by_row;
    std::string line;
    for (std::ifstream in(argv[2]); std::getline(in, line);) {
        const auto f = split(line);
        if (f.size() != 2) continue;  // "row<TAB>" gives an empty name
        by_row[std::atol(f[0].c_str())].name.assign(f[1].begin(), f[1].end());
    }
    for (std::ifstream in(argv[1]); std::getline(in, line);) {
        const auto f = split(line);
        if (f.size() != 3) continue;
        const auto it = by_row.find(std::atol(f[0].c_str()));
        if (it == by_row.end()) continue;
        it->second.children.emplace(std::u16string(f[1].begin(), f[1].end()), f[2]);
    }
    std::vector<std::pair<long, const Parent*>> parents;
    for (const auto& [row, parent] : by_row)
        if (!parent.children.empty()) parents.emplace_back(row, &parent);

    std::vector<std::u16string> words;
    for (std::ifstream in(argv[3]); std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (usable(line)) words.emplace_back(line.begin(), line.end());
    }

    const unsigned threads = argc > 4 ? std::max(1, std::atoi(argv[4])) : 4;
    std::atomic<size_t> next{0};
    std::atomic<unsigned long long> attempts{0};
    std::mutex out;
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < threads; ++t) {
        pool.emplace_back([&] {
            std::string found;
            unsigned long long mine = 0;
            for (size_t i; (i = next.fetch_add(1)) < parents.size();) {
                const auto& [row, parent] = parents[i];
                std::u16string full = parent->name.empty() ? std::u16string() : parent->name + u'.';
                const size_t prefix = full.size();
                for (const auto& word : words) {
                    if (prefix + word.size() > 300) continue;
                    full.resize(prefix);
                    full.append(word);
                    ++mine;
                    const auto range = parent->children.equal_range(castlemist::cschema::mangle_name(full));
                    for (auto it = range.first; it != range.second; ++it) {
                        found += std::to_string(row) + '\t' + it->second + '\t';
                        found.append(word.begin(), word.end());
                        found += '\n';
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
