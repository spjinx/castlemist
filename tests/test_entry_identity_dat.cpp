/// @file
/// @brief identify_payload() and `gw2dat_cli sniff` / `extract` on a real Gw2.dat: the
///        entries the old command-line sniffer called "binary" although the browser
///        knows them (a Bink video, text files, sounds), by base id.
///
/// The base ids are those of the 2026-12 archive. A patch can move an entry, so each
/// case first checks the entry still starts with the bytes recorded here and is left
/// out (and named) when it does not; the test skips when fewer than half are left.
///
/// Skips without a Gw2.dat (GW2_TEST_DAT).

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/sniff.h"
#include "castlemist/extract/entry_identity.h"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <cstdlib>
#include <process.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

constexpr const char* kDefaultDat = R"(C:\Program Files (x86)\Steam\steamapps\common\Guild Wars 2\Gw2.dat)";

Gw2Dat& identity_dat() {
    static Gw2Dat dat;
    static bool tried = false, ok = false;
    if (!tried) {
        tried = true;
        if (!::castlemist::test::gate_data_free()) {
            const char* env = std::getenv("GW2_TEST_DAT");
            const std::string path = (env && *env) ? env : kDefaultDat;
            if (FILE* f = std::fopen(path.c_str(), "rb")) {
                std::fclose(f);
                try {
                    load_dat_file(dat, path);
                    ok = !dat.mft_data_list.empty();
                } catch (const std::exception&) {
                    ok = false;
                }
            }
        }
    }
    if (!ok) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

/// One known entry: its base id, the magic it had (as the index spells it), and what
/// the browser files it as.
struct Known {
    uint32_t base_id;
    const char* magic;
    const char* type;
    const char* category;
    const char* extension;
    const char* preview_audio;  ///< "" for none
};

constexpr Known kKnown[] = {
    {41893, "KB2i", "bink", "Bink Videos", ".bk2", ""},
    {17, "(fun", "text", "Texts / Text / JavaScript", ".js", ""},
    {19, ".vie", "text", "Texts / Text / CSS", ".css", ""},
    {173, "<!do", "text", "Texts / Text / HTML", ".html", ""},
    {179592, "..Td", "mp3", "Sounds / MP3", ".mp3", ""},
    {122164, "asnd", "asnd", "Sounds / asndMP3", ".asnd", ""},
    {487748, "....", "jpeg", "Textures / JPEG", ".jpg", ""},
    {58, "....", "ttf", "Fonts / TrueType", ".ttf", ""},
    // An ID3 tag and then an ASND packfile: an mp3 since parser 5 (binary before).
    // The sound inside is still named, so `extract --convert` can take it out.
    {122156, "ID3.", "mp3", "Sounds / MP3", ".mp3", "mp3"},
};

/// The entry's bytes when it is still the one recorded; empty (and a note) otherwise.
std::vector<uint8_t> known_bytes(Gw2Dat& dat, const Known& k) {
    if (k.base_id == 0 || k.base_id > dat.mft_data_list.size()) return {};
    std::vector<uint8_t> d;
    try {
        // As the index builder and gw2dat_cli read an entry: the CRC framing stripped
        // whether or not it is compressed (a Bink video is stored uncompressed).
        const MftData& e = dat.mft_data_list[k.base_id - 1];
        d = castlemist::cmp::decode_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0);
    } catch (const std::exception&) {
        return {};
    }
    if (castlemist::db::payload_magic(d) != k.magic) {
        std::printf("    base id %u is no longer the recorded entry (magic %s): left out\n", k.base_id,
                    castlemist::db::payload_magic(d).c_str());
        return {};
    }
    return d;
}

#define CHECK_CASE(expr, k)                                                                              \
    do {                                                                                                 \
        if (!(expr)) ::castlemist::test::fail(__FILE__, __LINE__, "base id " + std::to_string((k).base_id) + ": " #expr); \
    } while (0)

} // namespace

CM_TEST(entry_identity_dat, known_entries_are_what_the_browser_says) {
    Gw2Dat& dat = identity_dat();
    size_t checked = 0;
    for (const Known& k : kKnown) {
        const std::vector<uint8_t> d = known_bytes(dat, k);
        if (d.empty()) continue;
        ++checked;
        const castlemist::extract::EntryIdentity id = castlemist::extract::identify_payload(d);
        std::printf("    %-7u %-8s %-28s %-6s %s\n", k.base_id, id.input.type.c_str(), id.category.c_str(),
                    id.extension.c_str(), id.preview_audio.c_str());
        CHECK_CASE(id.input.type == k.type, k);
        CHECK_CASE(id.category == k.category, k);
        CHECK_CASE(id.extension == k.extension, k);
        CHECK_CASE(id.preview_audio == k.preview_audio, k);
    }
    if (checked * 2 < std::size(kKnown)) SKIP_NO_DATA("this archive no longer has the recorded entries");
}

#ifdef CM_GW2DAT_CLI
namespace {

/// Run gw2dat_cli with @p args; its stdout, and its exit code in @p rc.
std::string run_identity_cli(const std::string& args, int& rc) {
    // cmd /c strips one pair of outer quotes: wrap the whole line in one more.
    const std::string cmd = "\"\"" + std::string(CM_GW2DAT_CLI) + "\" " + args + " 2>NUL\"";
    std::string out;
    FILE* p = _popen(cmd.c_str(), "rb");
    if (!p) return out;
    char buf[65536];
    for (size_t n; (n = std::fread(buf, 1, sizeof buf, p)) > 0;) out.append(buf, n);
    rc = _pclose(p);
    return out;
}

std::vector<uint8_t> file_bytes(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

} // namespace

// sniff prints what identify_payload() says, and keeps the fields it always had.
CM_TEST(entry_identity_dat, cli_sniff_matches_the_shared_function) {
    Gw2Dat& dat = identity_dat();
    const std::string quoted = "\"" + dat.file_info.file_path + "\"";
    size_t checked = 0;
    for (const Known& k : kKnown) {
        const std::vector<uint8_t> d = known_bytes(dat, k);
        if (d.empty()) continue;
        ++checked;
        int rc = -1;
        const nlohmann::json j = nlohmann::json::parse(
            run_identity_cli("sniff --dat " + quoted + " --base-id " + std::to_string(k.base_id), rc), nullptr, false);
        CHECK_CASE(rc == 0 && j.is_object(), k);
        if (!j.is_object()) continue;
        CHECK_CASE(j.value("ok", false), k);
        CHECK_CASE(j.value("type", std::string()) == k.type, k);
        CHECK_CASE(j.value("category", std::string()) == k.category, k);
        CHECK_CASE(j.value("extension", std::string()) == k.extension, k);
        CHECK_CASE(j.value("previewAudio", std::string()) == k.preview_audio, k);
        // The fields from before the change.
        CHECK_CASE(j.value("magic", std::string()) == k.magic, k);
        CHECK_CASE(j.value("index", 0u) == k.base_id - 1, k);
        CHECK_CASE(j.value("size", size_t{0}) == d.size(), k);
        CHECK_CASE(j.value("decompressedSize", size_t{0}) == d.size(), k);
    }
    if (checked * 2 < std::size(kKnown)) SKIP_NO_DATA("this archive no longer has the recorded entries");
}

// extract --out-dir names the file by the entry's type and writes the bytes unchanged;
// --out keeps the name it is given; --convert takes the sound out of a packed one.
CM_TEST(entry_identity_dat, cli_extract_names_the_file_by_its_type) {
    Gw2Dat& dat = identity_dat();
    const std::string quoted = "\"" + dat.file_info.file_path + "\"";
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("cm_t37_identity_" + std::to_string(std::rand()) + "_" + std::to_string(_getpid()));
    std::filesystem::create_directories(dir);
    size_t checked = 0;
    for (const Known& k : kKnown) {
        const std::vector<uint8_t> d = known_bytes(dat, k);
        if (d.empty()) continue;
        ++checked;
        int rc = -1;
        const nlohmann::json j = nlohmann::json::parse(
            run_identity_cli("extract --dat " + quoted + " --base-id " + std::to_string(k.base_id) + " --out-dir \"" +
                                 dir.string() + "\"", rc),
            nullptr, false);
        CHECK_CASE(rc == 0 && j.is_object(), k);
        const std::filesystem::path file = dir / (std::to_string(k.base_id) + k.extension);
        CHECK_CASE(std::filesystem::exists(file), k);
        CHECK_CASE(file_bytes(file) == d, k);  // the bytes are never changed
        if (j.is_object()) {
            CHECK_CASE(j.value("extension", std::string()) == k.extension, k);
            CHECK_CASE(j.value("bytesWritten", size_t{0}) == d.size(), k);
            CHECK_CASE(j.value("type", std::string()) == k.type, k);
        }
    }
    // --out: the name as given, the same bytes.
    if (const std::vector<uint8_t> d = known_bytes(dat, kKnown[0]); !d.empty()) {
        const std::filesystem::path file = dir / "as_given.anything";
        int rc = -1;
        run_identity_cli("extract --dat " + quoted + " --base-id " + std::to_string(kKnown[0].base_id) + " --out \"" +
                             file.string() + "\"", rc);
        CHECK_EQ(rc, 0);
        CHECK(file_bytes(file) == d);
    }
    // --convert: the sound inside the tagged packfile, as an .mp3.
    const Known& wrapped = kKnown[std::size(kKnown) - 1];
    if (const std::vector<uint8_t> d = known_bytes(dat, wrapped); !d.empty()) {
        const std::filesystem::path sub = dir / "converted";
        int rc = -1;
        const nlohmann::json j = nlohmann::json::parse(
            run_identity_cli("extract --dat " + quoted + " --base-id " + std::to_string(wrapped.base_id) +
                                 " --convert --out-dir \"" + sub.string() + "\"", rc),
            nullptr, false);
        CHECK_EQ(rc, 0);
        const std::vector<uint8_t> audio = file_bytes(sub / (std::to_string(wrapped.base_id) + ".mp3"));
        CHECK(!audio.empty() && audio.size() < d.size());
        CHECK(audio.size() >= 2 && audio[0] == 0xFF && (audio[1] & 0xE0) == 0xE0);  // an MPEG frame
        if (j.is_object()) {
            CHECK_EQ(j.value("extension", std::string()), std::string(".mp3"));
            CHECK_EQ(j.value("convertedFrom", std::string()), std::string(".mp3"));
        }
    }
    // --convert on a text file is refused: nothing but a packed sound is converted.
    if (const std::vector<uint8_t> d = known_bytes(dat, kKnown[1]); !d.empty()) {
        int rc = -1;
        const nlohmann::json j = nlohmann::json::parse(
            run_identity_cli("extract --dat " + quoted + " --base-id " + std::to_string(kKnown[1].base_id) +
                                 " --convert --out-dir \"" + (dir / "refused").string() + "\"", rc),
            nullptr, false);
        CHECK_EQ(rc, 1);
        CHECK(j.is_object() && !j.value("ok", true));
    }
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);  // files this test wrote, in a folder it made: no links inside
    if (checked * 2 < std::size(kKnown)) SKIP_NO_DATA("this archive no longer has the recorded entries");
}
#endif
