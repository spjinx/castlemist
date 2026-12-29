// Research aid: make the names a word model finds likely in one folder, likeliest first, and
// print those whose code an object of that folder carries. grow.py trains the model on the
// proven names, runs this and weighs the hits (docs/research/gw2-content-objects.md).
//
// Build (from the repository root): as search.cpp, with grammar.cpp in its place.
//
// Usage: name_grammar <corpus.tsv> <train.tsv> <jobs.tsv> [threads]
//   corpus.tsv  count <TAB> words of a phrase of general text, one space between them
//   train.tsv   context ids, comma separated <TAB> weight <TAB> a proven name
//   jobs.tsv    id <TAB> context ids, nearest first <TAB> least probability <TAB> about how
//               many names to try at most <TAB> what goes between two words <TAB> prefix (a folder path and its
//               dot, or nothing) <TAB> codes, comma separated, with their decoys <TAB> the
//               job's own words, comma separated: "$a" in a trained name stands for the first
// Output: "H" <TAB> id <TAB> code <TAB> probability <TAB> name            for every match
//         "J" <TAB> id <TAB> names tried <TAB> their probability in all   for every job
//
// The model: the next word follows from the word before it, looked up in the job's contexts
// from the nearest to the widest, then from the words of those contexts wherever they stand,
// then from general text (Witten-Bell smoothing all the way). A run of digits in a word is a
// class ("Ch01" is Ch + two digits), so an unseen number is as likely as a seen one.
#include "name_code.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <vector>

using namespace name_code;

namespace {

constexpr uint32_t kBegin = 0, kEnd = 1;
constexpr size_t kMaxWords = 9;
constexpr double kFew = 3;  // a context with fewer words than this says little

struct Followers {
    double total = 0;
    std::vector<std::pair<uint32_t, float>> words;  // most frequent first once sealed
    void add(uint32_t w, float n) { words.emplace_back(w, n); }
    void seal() {
        std::sort(words.begin(), words.end());
        size_t out = 0;
        for (size_t i = 0; i < words.size();) {
            auto sum = words[i];
            while (++i < words.size() && words[i].first == sum.first) sum.second += words[i].second;
            words[out++] = sum;
            total += sum.second;
        }
        words.resize(out);
        std::sort(words.begin(), words.end(), [](const auto& a, const auto& b) {
            return a.second != b.second ? a.second > b.second : a.first < b.first;
        });
    }
};

std::unordered_map<std::string, uint32_t> g_ids{{"<", kBegin}, {">", kEnd}};
std::vector<std::string> g_words{"<", ">"};
std::unordered_map<uint64_t, Followers> g_pairs;    // context, previous word
std::unordered_map<uint32_t, Followers> g_singles;  // context
std::unordered_map<uint32_t, Followers> g_text_pairs;
Followers g_text;

/// A word's id; its digits stand as '\1' each, so every number of one width is one word.
uint32_t word_id(std::string w) {
    for (char& c : w)
        if (c >= '0' && c <= '9') c = '\1';
    const auto [it, fresh] = g_ids.emplace(w, static_cast<uint32_t>(g_words.size()));
    if (fresh) g_words.push_back(w);
    return it->second;
}

std::vector<uint32_t> word_ids(const std::string& name) {
    std::vector<uint32_t> out;
    std::istringstream in(name);
    for (std::string w; in >> w;) out.push_back(word_id(w));
    return out;
}

std::vector<std::string> split(const std::string& line, char by) {
    std::vector<std::string> out;
    std::istringstream in(line);
    for (std::string s; std::getline(in, s, by);) out.push_back(s);
    return out;
}

struct Job {
    std::string id, join, prefix;
    std::vector<uint32_t> contexts;
    double least = 0;
    size_t most = 0;
    std::vector<uint32_t> codes;
    std::vector<std::string> own;  // what "$a", "$b"... stand for
};

class Search {
public:
    explicit Search(bool fast) : fast_(fast), sum_(g_words.size()), seen_(1 << 16) {}

    void run(const Job& job, std::string& out) {
        job_ = &job;
        out_ = &out;
        std::fill(seen_.begin(), seen_.end(), 0);
        for (const uint32_t c : job.codes) seen_[c & 0xffff] = 1;
        // Ten times deeper each time, until the job's floor or its number of names is reached.
        const size_t before = out.size();
        for (least_ = job.least * 1000;; least_ = std::max(least_ / 10, job.least)) {
            out.resize(before);
            text_ = job.prefix;
            tried_ = 0;
            mass_ = 0;
            walk(kBegin, 1, 0);
            if (least_ <= job.least || tried_ * 12 > job.most) break;
        }
        char line[128];
        std::snprintf(line, sizeof line, "\t%zu\t%.6g\n", tried_, mass_);
        out += "J\t" + job.id + line;
        next_.clear();
    }

private:
    using Next = std::vector<std::pair<uint32_t, double>>;

    /// Every word that may follow @p prev with at least probability @p floor.
    const Next& follow(uint32_t prev, double floor) {
        auto& entry = next_[prev];
        if (entry.floor <= floor) return entry.words;
        floor /= 4;  // the next to ask may want a little more
        entry.floor = floor;
        entry.words.clear();
        touched_.clear();
        double left = 1;
        const auto mix = [&](const Followers* f, double few) {
            if (!f || f->total <= 0) return;
            const double fresh = few + static_cast<double>(f->words.size());
            const double share = left / (f->total + fresh);
            for (const auto& [w, n] : f->words) {
                if (n * share < floor / 8) break;
                if (sum_[w] == 0) touched_.push_back(w);
                sum_[w] += n * share;
            }
            left *= fresh / (f->total + fresh);
        };
        for (const uint32_t c : job_->contexts) mix(find(g_pairs, uint64_t{c} << 32 | prev), kFew);
        for (const uint32_t c : job_->contexts) mix(find(g_singles, c), kFew);
        if (left > 0) {
            const Followers* pairs = find(g_text_pairs, prev);
            const double before = left;
            if (pairs) {
                left = before * 0.5;
                mix(pairs, 0);
                left += before * 0.5;
            }
            mix(&g_text, 0);
        }
        for (const uint32_t w : touched_) {
            if (sum_[w] >= floor && !(prev == kBegin && w == kEnd)) entry.words.emplace_back(w, sum_[w]);
            sum_[w] = 0;
        }
        std::sort(entry.words.begin(), entry.words.end(), [](const auto& a, const auto& b) {
            return a.second != b.second ? a.second > b.second : a.first < b.first;
        });
        return entry.words;
    }

    template <class Map, class Key> static const Followers* find(const Map& map, Key key) {
        const auto it = map.find(key);
        return it == map.end() ? nullptr : &it->second;
    }

    void walk(uint32_t prev, double p, size_t depth) {
        // Safe to hold: the same word further down asks for less, so its list stays.
        const Next& words = follow(prev, least_ / p);
        for (const auto& [w, q] : words) {
            if (p * q < least_) break;
            if (w == kEnd) {
                try_text(p * q);
                continue;
            }
            if (depth >= kMaxWords) continue;
            const size_t size = text_.size();
            if (depth) text_ += job_->join;
            if (g_words[w][0] == '$') {
                const size_t n = static_cast<size_t>(g_words[w][1] - 'a');
                if (n >= job_->own.size() || job_->own[n].empty()) {
                    text_.resize(size);
                    continue;
                }
                text_ += job_->own[n];
                walk(w, p * q, depth + 1);
            } else {
                spell(w, 0, p * q, depth);
            }
            text_.resize(size);
        }
    }

    /// Put word @p w behind the text, every digit in turn, and go on from there.
    void spell(uint32_t w, size_t at, double p, size_t depth) {
        const std::string& word = g_words[w];
        const size_t size = text_.size();
        while (at < word.size() && word[at] != '\1') text_ += word[at++];
        if (at == word.size()) {
            walk(w, p, depth + 1);
        } else if (p / 10 >= least_) {
            for (char d = '0'; d <= '9'; ++d) {
                text_ += d;
                spell(w, at + 1, p / 10, depth);
                text_.pop_back();
            }
        }
        text_.resize(size);
    }

    void try_text(double p) {
        if (text_.size() > kMaxName) return;
        ++tried_;
        mass_ += p;
        const uint32_t code = fast_ ? fast_code(text_.data(), text_.size()) : slow_code(text_.data(), text_.size());
        if (!seen_[code & 0xffff] || !std::binary_search(job_->codes.begin(), job_->codes.end(), code)) return;
        char number[32];
        std::snprintf(number, sizeof number, "\t%.4g\t", p);
        *out_ += "H\t" + job_->id + '\t' + pack_code(code) + number + text_.substr(job_->prefix.size()) + '\n';
    }

    struct Entry {
        double floor = 1e9;
        Next words;
    };
    bool fast_;
    const Job* job_ = nullptr;
    std::string* out_ = nullptr;
    std::string text_;
    size_t tried_ = 0;
    double mass_ = 0, least_ = 0;
    std::vector<double> sum_;
    std::vector<uint32_t> touched_;
    std::vector<uint8_t> seen_;
    std::unordered_map<uint32_t, Entry> next_;
};

} // namespace

int main(int argc, char** argv) {
    if (argc < 4) {
        std::cerr << "usage: name_grammar <corpus.tsv> <train.tsv> <jobs.tsv> [threads]\n";
        return 2;
    }
    std::string line;
    for (std::ifstream in(argv[1], std::ios::binary); std::getline(in, line);) {
        const size_t tab = line.find('\t');
        const float n = std::strtof(line.c_str(), nullptr);
        const auto ids = word_ids(line.substr(tab + 1));
        for (size_t i = 0; i < ids.size(); ++i) {
            g_text.add(ids[i], n);
            if (i) g_text_pairs[ids[i - 1]].add(ids[i], n);
        }
    }
    for (std::ifstream in(argv[2], std::ios::binary); std::getline(in, line);) {
        const auto cells = split(line, '\t');
        if (cells.size() != 3) continue;
        const float n = std::strtof(cells[1].c_str(), nullptr);
        auto ids = word_ids(cells[2]);
        ids.push_back(kEnd);
        for (const std::string& context : split(cells[0], ',')) {
            const auto c = static_cast<uint32_t>(std::stoul(context));
            uint32_t prev = kBegin;
            for (const uint32_t w : ids) {
                g_pairs[uint64_t{c} << 32 | prev].add(w, n);
                g_singles[c].add(w, n);
                prev = w;
            }
        }
    }
    g_text.seal();
    for (auto* map : {&g_text_pairs, &g_singles})
        for (auto& [key, f] : *map) f.seal();
    for (auto& [key, f] : g_pairs) f.seal();

    std::vector<Job> jobs;
    for (std::ifstream in(argv[3], std::ios::binary); std::getline(in, line);) {
        const auto cells = split(line, '\t');
        if (cells.size() < 7) continue;
        Job job{cells[0], cells[4], cells[5], {}, std::stod(cells[2]), std::stoul(cells[3]), {}, {}};
        if (cells.size() > 7) job.own = split(cells[7], ',');
        for (const auto& c : split(cells[1], ',')) job.contexts.push_back(static_cast<uint32_t>(std::stoul(c)));
        for (const auto& c : split(cells[6], ',')) job.codes.push_back(unpack_code(c));
        std::sort(job.codes.begin(), job.codes.end());
        jobs.push_back(std::move(job));
    }

    const bool fast = has_fast_code();
    const int threads = argc > 4 ? std::max(1, std::atoi(argv[4])) : 4;
    std::atomic<size_t> next{0};
    std::mutex mutex;
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            Search search(fast);
            std::string out;
            for (size_t i; (i = next.fetch_add(1)) < jobs.size();) {
                search.run(jobs[i], out);
                if (out.size() < 1 << 16) continue;
                const std::lock_guard lock(mutex);
                std::fwrite(out.data(), 1, out.size(), stdout);
                out.clear();
            }
            const std::lock_guard lock(mutex);
            std::fwrite(out.data(), 1, out.size(), stdout);
        });
    for (auto& t : pool) t.join();
    return 0;
}
