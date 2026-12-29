// Research aid: read the word lists grow.py learns from out of the game files: the game texts
// that lie open in the files, and the labels inside the models. The lists are game data: write
// them to a scratch folder, never into the repository.
//
// Build (from the repository root, after gw2dat_cli; it is not part of the CMake build; run it
// with build/fast/bin on PATH):
//   g++ -O2 -std=c++20 -DUNICODE -Iinclude -I<nlohmann-json>/include tools/object_names/read_words.cpp
//       -Lbuild/fast/lib -lcastlemist_extract -lcastlemist_format -lcastlemist_native
//       -lcastlemist_core -o <scratch>/read_words.exe
//
// Usage: read_words <Gw2.dat> texts <strs_textbase.csv> <texts.tsv>
//        read_words <Gw2.dat> labels <gw2_packfile.json> <models.txt> <labels.tsv>
//   strs_textbase.csv  `gw2dat_cli text-base`
//   models.txt         one base id per line: entries of container MODL in the index
//   texts.tsv          text number <TAB> text
//   labels.tsv         base id <TAB> "mesh" or "mat" <TAB> label
#include <atomic>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "castlemist/extract/name_guess.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/native/gw2dat.h"

namespace {

std::vector<uint8_t> read(Gw2Dat& dat, uint32_t base_id) {
  const auto& row = dat.mft_data_list.at(base_id - 1);
  return castlemist::cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, row), row.compression_flag != 0);
}

std::string utf8(const uint8_t* at, size_t bytes) {
  std::string out;
  for (size_t i = 0; i + 1 < bytes; i += 2) {
    unsigned c = at[i] | at[i + 1] << 8;
    if (!c) break;
    if (c < 32) c = ' ';
    if (c < 0x80) {
      out += char(c);
    } else if (c < 0x800) {
      out += char(0xC0 | c >> 6);
      out += char(0x80 | (c & 63));
    } else {
      out += char(0xE0 | c >> 12);
      out += char(0x80 | (c >> 6 & 63));
      out += char(0x80 | (c & 63));
    }
  }
  return out;
}

// A strs file: "strs", then per text its size (u16, these six bytes with it), two u16 that are
// 0 and 16 for a text that is not locked, and the text.
int texts(Gw2Dat& dat, const char* bases, const char* out_path) {
  std::ifstream in(bases);
  std::ofstream out(out_path, std::ios::binary);
  std::string line;
  std::getline(in, line);
  size_t open = 0, locked = 0;
  while (std::getline(in, line)) {
    const uint32_t file_id = std::stoul(line), first = std::stoul(line.substr(line.find(',') + 1));
    const uint32_t base_id = get_by_base_id(dat, file_id);
    if (!base_id) continue;
    std::vector<uint8_t> data;
    try {
      data = read(dat, base_id);
    } catch (const std::exception&) {
      continue;
    }
    if (data.size() < 4 || std::memcmp(data.data(), "strs", 4) != 0) continue;
    uint32_t number = first;
    for (size_t at = 4; at + 6 <= data.size(); ++number) {
      const uint8_t* text = data.data() + at;
      const size_t size = text[0] | text[1] << 8;
      if (size < 6 || at + size > data.size()) break;
      if (!text[2] && !text[3] && text[4] == 16) {
        const std::string shown = utf8(text + 6, size - 6);
        if (!shown.empty()) {
          out << number << '\t' << shown << '\n';
          ++open;
        }
      } else {
        ++locked;
      }
      at += size;
    }
  }
  std::cerr << open << " texts, " << locked << " locked\n";
  return out ? 0 : 1;
}

int labels(Gw2Dat& dat, const char* layouts_path, const char* models, const char* out_path) {
  std::ifstream layouts_in(layouts_path);
  const nlohmann::json layouts = nlohmann::json::parse(layouts_in);
  std::vector<uint32_t> ids;
  std::ifstream in(models);
  for (uint32_t id; in >> id;) ids.push_back(id);
  std::ofstream out(out_path, std::ios::binary);
  std::mutex lock;
  std::atomic<size_t> next{0}, done{0};
  auto work = [&] {
    for (size_t i; (i = next++) < ids.size();) {
      try {
        castlemist::extract::NameClues clues;
        if (castlemist::extract::read_guess_clues(read(dat, ids[i]), layouts, clues,
                                                  castlemist::extract::index_clue_limits()) !=
            castlemist::extract::GuessRead::Ok)
          continue;
        std::string rows;
        for (const auto& name : clues.mesh_names)
          if (!name.empty()) rows += std::to_string(ids[i]) + "\tmesh\t" + name + "\n";
        for (const auto& name : clues.material_names)
          if (!name.empty()) rows += std::to_string(ids[i]) + "\tmat\t" + name + "\n";
        ++done;
        const std::lock_guard guard(lock);
        out << rows;
      } catch (const std::exception&) {
        // a model that does not read has no labels to give
      }
    }
  };
  std::vector<std::thread> pool;
  for (int t = 0; t < 8; ++t) pool.emplace_back(work);
  for (auto& thread : pool) thread.join();
  std::cerr << done << " of " << ids.size() << " models\n";
  return out ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
  const std::string mode = argc > 2 ? argv[2] : "";
  if (!(mode == "texts" && argc == 5) && !(mode == "labels" && argc == 6)) {
    std::cerr << "usage: read_words <Gw2.dat> texts <strs_textbase.csv> <texts.tsv>\n"
                 "       read_words <Gw2.dat> labels <gw2_packfile.json> <models.txt> <labels.tsv>\n";
    return 2;
  }
  Gw2Dat dat;
  load_dat_file(dat, argv[1]);
  return mode == "texts" ? texts(dat, argv[3], argv[4]) : labels(dat, argv[3], argv[4], argv[5]);
}
