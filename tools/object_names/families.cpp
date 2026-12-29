// Research aid: find names that come in sets ("Cave 01", "Cave 02"... or "Skin X Axe", "Skin
// X Bow"...) when the part they share is not known. Every base is every line of one or more
// word lists put together; a base counts when enough of one set's endings give a code that
// some object carries. grammar.py then asks that they lie in one folder.
//
// Build (from the repository root): as search.cpp, with families.cpp in its place.
//
// Usage: name_families <codes.txt> <sets.tsv> <joiner> <threads> <words.txt>...
//   sets.tsv   one set of endings per line: endings tried first, how many of them must hit,
//              then the endings, all <TAB> separated; an ending brings its own separator
//   joiner     what goes between two lists' words (may be empty)
// Output: set's line number <TAB> base <TAB> endings that hit, comma separated by number.
// "#attempts <n>" on stderr counts the hashes made.
#include "name_code.h"

#include <atomic>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

using namespace name_code;

namespace {

struct Set {
    size_t probes = 0, need = 0;
    std::vector<std::string> ends;
};

std::vector<std::string> lines(const char* path) {
    std::vector<std::string> out;
    std::string line;
    for (std::ifstream in(path, std::ios::binary); std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(line);
    }
    return out;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 6) {
        std::cerr << "usage: name_families <codes.txt> <sets.tsv> <joiner> <threads> <words.txt>...\n";
        return 2;
    }
    std::vector<uint64_t> codes(size_t{1} << 24);
    for (const std::string& line : lines(argv[1]))
        if (line.size() == 5) {
            const uint32_t code = unpack_code(line);
            codes[code >> 6] |= uint64_t{1} << (code & 63);
        }
    std::vector<Set> sets;
    for (const std::string& line : lines(argv[2])) {
        std::istringstream in(line);
        std::string cell;
        Set set;
        std::getline(in, cell, '\t');
        set.probes = std::stoul(cell);
        std::getline(in, cell, '\t');
        set.need = std::stoul(cell);
        while (std::getline(in, cell, '\t')) set.ends.push_back(cell);
        sets.push_back(set);
    }
    const std::string joiner = argv[3];
    std::vector<std::vector<std::string>> lists;
    for (int i = 5; i < argc; ++i) lists.push_back(lines(argv[i]));
    const bool fast = has_fast_code();

    std::atomic<size_t> next{0};
    std::atomic<unsigned long long> attempts{0};
    std::mutex out;
    std::vector<std::thread> pool;
    for (int t = 0; t < std::max(1, std::atoi(argv[4])); ++t)
        pool.emplace_back([&] {
            std::string text;
            unsigned long long mine = 0;
            const auto hits = [&](const std::string& end) {
                const size_t size = text.size();
                if (size + end.size() > kMaxName) return false;
                text += end;
                ++mine;
                const uint32_t code = fast ? fast_code(text.data(), text.size()) : slow_code(text.data(), text.size());
                text.resize(size);
                return (codes[code >> 6] >> (code & 63) & 1) != 0;
            };
            const auto try_base = [&] {
                for (size_t s = 0; s < sets.size(); ++s) {
                    const Set& set = sets[s];
                    size_t n = 0;
                    for (size_t i = 0; i < set.probes && n + set.probes - i >= set.need; ++i) n += hits(set.ends[i]);
                    if (n < set.need) continue;
                    std::string found;
                    for (size_t i = 0; i < set.ends.size(); ++i)
                        if (hits(set.ends[i])) found += (found.empty() ? "" : ",") + std::to_string(i);
                    const std::lock_guard lock(out);
                    std::printf("%zu\t%s\t%s\n", s, text.c_str(), found.c_str());
                }
            };
            const auto fill = [&](const auto& self, size_t list) -> void {
                if (list == lists.size()) {
                    try_base();
                    return;
                }
                const size_t size = text.size();
                if (size) text += joiner;
                const size_t stem = text.size();
                for (const std::string& word : lists[list]) {
                    text += word;
                    self(self, list + 1);
                    text.resize(stem);
                }
                text.resize(size);
            };
            for (size_t i; (i = next.fetch_add(1)) < lists[0].size();) {
                text = lists[0][i];
                fill(fill, 1);
            }
            attempts += mine;
        });
    for (auto& t : pool) t.join();
    std::cerr << "#attempts " << attempts.load() << "\n";
    return 0;
}
