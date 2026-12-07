#include "framework/test_framework.h"

#include "castlemist/format/template_generator.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>
#include <string_view>
#include <thread>
#include <windows.h>

namespace {

namespace fs = std::filesystem;
using namespace castlemist::format;
using Json = nlohmann::json;

constexpr uint64_t kBase = 0x140000000;
constexpr uint64_t kRdata = kBase + 0x23000;
constexpr uint64_t kData = kBase + 0x35000;
constexpr size_t kRdataRaw = 0x200;
constexpr size_t kDataRaw = 0xa00;
constexpr uint32_t kTimestamp = 1234567890;
constexpr size_t kNt = 0x80;
constexpr size_t kOpt = kNt + 24;
constexpr size_t kSections = kOpt + 0xf0;
constexpr size_t kTab = 0x140;
constexpr size_t kOtherTab = 0x1b0;

struct Image {
    std::vector<uint8_t> bytes = std::vector<uint8_t>(0xe00);

    Image() {
        write(0, "MZ");
        put(0x3c, kNt, 4);
        write(kNt, "PE");
        put(kNt + 4, 0x8664, 2);
        put(kNt + 6, 2, 2);
        put(kNt + 8, kTimestamp, 4);
        put(kNt + 20, 0xf0, 2);
        put(kOpt, 0x20b, 2);
        put(kOpt + 24, kBase, 8);
        put(kOpt + 32, 0x1000, 4);
        put(kOpt + 36, 0x200, 4);
        put(kOpt + 56, 0x36000, 4);
        put(kOpt + 60, 0x200, 4);
        section(kSections, ".rdata", kRdata, 0x7a0, kRdataRaw, 0x800);
        section(kSections + 40, ".data", kData, 0x800, kDataRaw, 0x400);

        chunk(0x20, "TEST", 3, kRdata + kTab);
        chunk(0x30, "SHAR", 3, kRdata + kTab);
        chunk(0x40, "tri", 1, kRdata + kOtherTab);
        chunk(0x50, "INV!", 1, kRdata + kOtherTab);
        chunk(0x80, "NEXT", 1, kRdata + kOtherTab);
        chunk(0x90, "SHAR", 1, kRdata + kOtherTab);
        chunk(0xa0, "tri", 1, kRdata + kOtherTab);
        chunk(0xc0, "TEST", 3, kRdata + kTab);
        chunk(0xd0, "MORE", 1, kRdata + kOtherTab);
        put(kRdataRaw + kTab, kData, 8);
        put(kRdataRaw + kTab + 48, kData + 0x100, 8);
        put(kRdataRaw + kOtherTab, kData + 0x100, 8);

        write(kRdataRaw + 0x300, "Fixture");
        write(kRdataRaw + 0x310, "values");
        write(kRdataRaw + 0x320, "nested");
        write(kRdataRaw + 0x330, "choice");
        write(kRdataRaw + 0x340, "byte");
        field(0x00, 0x01, kRdata + 0x310, kData + 0x200, 4);
        field(0x20, 0x14, kRdata + 0x320, kData + 0x100);
        field(0x40, 0x1c, kRdata + 0x330, kData + 0x220, 1);
        field(0x60, 0, kRdata + 0x300);
        field(0x100, 0x05, kRdata + 0x340);
        field(0x120, 0, kRdata + 0x300);
        field(0x200, 0x0a, 0);  // an unnamed primitive wrapper
        put(kDataRaw + 0x220, kData + 0x100, 8);
    }

    void write(size_t offset, std::string_view s) {
        std::memcpy(bytes.data() + offset, s.data(), s.size());
    }

    void put(size_t offset, uint64_t value, size_t width) {
        for (size_t i = 0; i < width; ++i) bytes[offset + i] = (value >> (i * 8)) & 0xff;
    }

    void section(size_t off, std::string_view name, uint64_t va, uint32_t virtual_size,
                 size_t raw, size_t raw_size) {
        write(off, name);
        put(off + 8, virtual_size, 4);
        put(off + 12, va - kBase, 4);
        put(off + 16, raw_size, 4);
        put(off + 20, raw, 4);
    }

    void chunk(size_t off, std::string_view name, uint32_t nver, uint64_t tab) {
        write(kRdataRaw + off, name);
        put(kRdataRaw + off + 4, nver, 4);
        put(kRdataRaw + off + 8, tab, 8);
    }

    void field(size_t off, uint16_t kind, uint64_t name, uint64_t child = 0, uint64_t count = 0) {
        put(kDataRaw + off, kind, 2);
        put(kDataRaw + off + 8, name, 8);
        put(kDataRaw + off + 16, child, 8);
        put(kDataRaw + off + 24, count, 8);
    }
};

struct Files {
    fs::path dir = fs::temp_directory_path() /
        ("cm-template-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path exe = dir / L"Gw2-64.exe";
    fs::path out = dir / L"gw2_packfile.json";

    Files() { CHECK(fs::create_directory(dir)); }
    ~Files() {
        std::error_code ignored;
        fs::remove_all(dir, ignored);
    }

    void write(const Image& image) const {
        std::ofstream f(exe, std::ios::binary);
        f.write(reinterpret_cast<const char*>(image.bytes.data()), image.bytes.size());
        f.close();
        CHECK(f.good());
    }
};

TemplateGenResult generate_image(const Image& image, const TemplateGenOptions& options = {}) {
    Files files;
    files.write(image);
    return generate_struct_template(files.exe, options);
}

} // namespace

CM_TEST(template_generator, reads_tables_and_types) {
    Files files;
    files.write(Image{});
    std::vector<float> progress;
    const auto r = generate_struct_template_file(files.exe, files.out,
        {.progress = [&](float p) { progress.push_back(p); }});
    if (!r.ok) castlemist::test::fail(__FILE__, __LINE__, r.error);
    CHECK_EQ(r.pe_timestamp, kTimestamp);
    CHECK_EQ(r.exe_size, 0xe00u);
    CHECK_EQ(r.chunk_count, 4u);
    CHECK_EQ(r.type_count, 2u);
    CHECK(!progress.empty());
    CHECK(std::is_sorted(progress.begin(), progress.end()));
    CHECK(progress.front() >= 0.0f);
    CHECK_NEAR(progress.back(), 1.0f, 0.0001f);

    std::ifstream in(files.out, std::ios::binary);
    const auto j = Json::parse(in);
    CHECK(j == Json::parse(r.json));
    CHECK_EQ(j.at("format").get<std::string>(), "gw2packfile");
    CHECK_EQ(j.at("pointerSize").get<int>(), 64);
    CHECK_EQ(j.at("source").at("exe").get<std::string>(), "Gw2-64.exe");
    CHECK_EQ(j.at("source").at("tool").get<std::string>(), "castlemist");
    CHECK_EQ(j.at("source").at("peTimestamp").get<uint32_t>(), kTimestamp);
    CHECK_EQ(j.at("source").at("size").get<uint64_t>(), 0xe00u);

    CHECK_EQ(j.at("fileTypes").size(), 2u);
    const auto& test = j.at("fileTypes").at("TEST");
    CHECK(test.at("TEST") == (Json{{"0", "Fixture"}, {"2", "Fixture_35100"}}));
    CHECK(test.at("tri") == (Json{{"0", "Fixture_35100"}}));
    CHECK(test.at("MORE") == test.at("tri"));
    CHECK(!test.contains("INV!"));
    CHECK(j.at("fileTypes").at("NEXT").at("SHAR") == test.at("tri"));
    CHECK(!j.at("chunks").contains("SHAR"));
    CHECK(j.at("chunks").at("TEST") == test.at("TEST"));

    const auto& tables = j.at("strucTabs").at("SHAR");
    CHECK(tables == Json::array({
        {{"tab", "0x140023140"}, {"nver", 3}, {"usedBy", {"TEST"}}, {"versions", test.at("TEST")}},
        {{"tab", "0x1400231B0"}, {"nver", 1}, {"usedBy", {"NEXT"}}, {"versions", test.at("tri")}}
    }));
    CHECK(j.at("strucTabs").at("tri").at(0).at("usedBy") == Json::array({"NEXT", "TEST"}));

    const auto& fields = j.at("types").at("Fixture").at("fields");
    CHECK(fields == Json::array({
        {{"name", "values"}, {"kind", "array"}, {"element", "dword"}, {"count", 4}},
        {{"name", "nested"}, {"kind", "struct"}, {"type", "Fixture_35100"}},
        {{"name", "choice"}, {"kind", "variant"}, {"alternatives", {"Fixture_35100"}}}
    }));
}

CM_TEST(template_generator, falls_back_to_text_and_uses_virtual_boundary) {
    Image image;
    image.write(kSections, std::string_view(".text\0", 6));
    // The script stops strictly before the last possible record in the mapped section.
    image.chunk(0x790, "ENDD", 1, kRdata + kOtherTab);
    image.chunk(0x7b0, "PAD", 1, kRdata + kOtherTab);
    // An overlapping-looking record on the wrong alignment is ignored.
    image.chunk(0xe1, "ODD", 1, kRdata + kOtherTab);
    const auto r = generate_image(image);
    if (!r.ok) castlemist::test::fail(__FILE__, __LINE__, r.error);
    const auto j = Json::parse(r.json);
    CHECK_EQ(j.at("fileTypes").size(), 2u);
    CHECK_EQ(j.at("chunks").size(), 4u);
}

CM_TEST(template_generator, rejects_non_pe_and_pe32) {
    Image image;
    image.write(0, "NO");
    auto r = generate_image(image);
    CHECK(!r.ok);
    CHECK(r.error.find("DOS header") != std::string::npos);
    image.write(0, "MZ");
    image.put(kOpt, 0x10b, 2);
    r = generate_image(image);
    CHECK(!r.ok);
    CHECK(r.error.find("PE32+") != std::string::npos);
}

CM_TEST(template_generator, rejects_truncated_image) {
    Image image;
    image.bytes.resize(kSections + 10);
    auto r = generate_image(image);
    CHECK(!r.ok);
    CHECK(!r.error.empty());
    image = Image{};
    image.bytes.pop_back();
    r = generate_image(image);
    CHECK(!r.ok);
    CHECK(r.error.find("truncated") != std::string::npos);
}

CM_TEST(template_generator, rejects_unmapped_reflection_pointers) {
    Image image;
    image.put(kRdataRaw + kTab, kData + 0x400, 8); // within the virtual zero-fill
    image.put(kRdataRaw + kOtherTab, kBase + 0x32000, 8); // RVA gap
    auto r = generate_image(image);
    CHECK(!r.ok);
    CHECK(r.error.find("No chunk_info") != std::string::npos);

    // Fixture.nested points nowhere: the three records of kTab are dropped, with what they
    // registered, and kOtherTab's records stand alone.
    image = Image{};
    image.field(0x20, 0x14, kRdata + 0x320, std::numeric_limits<uint64_t>::max());
    r = generate_image(image);
    if (!r.ok) castlemist::test::fail(__FILE__, __LINE__, r.error);
    CHECK_EQ(r.warnings.size(), 3u);
    CHECK(r.warnings.at(0).find("TEST at 0x140023020 (table 0x140023140)") != std::string::npos);
    CHECK(r.warnings.at(1).find("SHAR at 0x140023030") != std::string::npos);
    CHECK(r.warnings.at(2).find("TEST at 0x1400230C0") != std::string::npos);
    CHECK(r.warnings.at(0).find("outside") != std::string::npos);
    const auto j = Json::parse(r.json);
    // No trace of the dropped walk: Fixture_35100 is plain Fixture now.
    CHECK(j.at("types") == (Json{{"Fixture", {{"fields", {{{"name", "byte"}, {"kind", "byte"}}}}}}}));
    CHECK(!j.at("chunks").contains("TEST"));
    CHECK(j.at("chunks").contains("tri"));
    CHECK_EQ(j.at("strucTabs").at("SHAR").size(), 1u);

    // When every record is dropped, the run fails with the reason.
    image.field(0x100, 0x14, kRdata + 0x340, std::numeric_limits<uint64_t>::max());
    r = generate_image(image);
    CHECK(!r.ok);
    CHECK(r.error.find("outside") != std::string::npos);
}

CM_TEST(template_generator, preserves_cycles_as_references) {
    Image image;
    image.field(0x100, 0x10, kRdata + 0x340, kData); // back edge
    image.put(kDataRaw + 0x220, kData, 8); // self edge
    const auto r = generate_image(image);
    if (!r.ok) castlemist::test::fail(__FILE__, __LINE__, r.error);
    const auto types = Json::parse(r.json).at("types").get<Json>();
    CHECK_EQ(types.size(), 2u);
    CHECK_EQ(types.at("Fixture_35100").at("fields").at(0).at("target").at("struct").get<std::string>(),
             "Fixture");
    CHECK_EQ(types.at("Fixture").at("fields").at(2).at("alternatives").at(0).get<std::string>(),
             "Fixture");
}

CM_TEST(template_generator, bounds_counts_before_traversal) {
    Image image;
    const auto enormous = std::numeric_limits<uint64_t>::max();
    image.field(0x00, 0x01, kRdata + 0x310, kData + 0x200, enormous);
    const auto r = generate_image(image);
    if (!r.ok) castlemist::test::fail(__FILE__, __LINE__, r.error);
    const auto j = Json::parse(r.json);
    CHECK_EQ(j.at("types").at("Fixture").at("fields").at(0).at("count").get<uint64_t>(), enormous);

    image.field(0x40, 0x1c, kRdata + 0x330, kData + 0x220, enormous);
    const auto bad = generate_image(image);
    CHECK(!bad.ok);
    CHECK(bad.error.find("too many alternatives") != std::string::npos);

    // Both strucTabs are now unreachable via valid candidate version counts.
    for (size_t offset : {0x20, 0x30, 0x40, 0x80, 0x90, 0xa0, 0xc0, 0xd0})
        image.put(kRdataRaw + offset + 4, 0xffffffff, 4);
    const auto invalid = generate_image(image);
    CHECK(!invalid.ok);
    CHECK(invalid.error.find("No chunk_info") != std::string::npos);
}

CM_TEST(template_generator, cancel_preserves_published_template) {
    Files files;
    files.write(Image{});
    const auto original = generate_struct_template_file(files.exe, files.out);
    if (!original.ok) castlemist::test::fail(__FILE__, __LINE__, original.error);
    std::atomic<bool> cancel{true};
    const auto stopped = generate_struct_template(files.exe, {.progress = {}, .cancel = &cancel});
    CHECK(stopped.cancelled);
    CHECK(!stopped.ok);

    for (const float stop_at : {0.2f, 0.98f}) {
        cancel.store(false);
        const auto r = generate_struct_template_file(files.exe, files.out,
            {.progress = [&](float p) { if (p >= stop_at) cancel.store(true); }, .cancel = &cancel});
        CHECK(!r.ok);
        CHECK(r.cancelled);
        CHECK(!r.error.empty());
        CHECK(r.json.empty());
        std::ifstream in(files.out, std::ios::binary);
        const std::string published{std::istreambuf_iterator<char>(in), {}};
        CHECK(published == original.json);
        CHECK_EQ(std::distance(fs::directory_iterator(files.dir), fs::directory_iterator{}), 2);
    }

    // 1.0 comes after the rename: a cancel then is too late to keep the old file, and the
    // result says what happened, a published template.
    cancel.store(false);
    float last = 0;
    const auto late = generate_struct_template_file(files.exe, files.out,
        {.progress = [&](float p) { last = p; if (p >= 1.0f) cancel.store(true); }, .cancel = &cancel});
    if (!late.ok) castlemist::test::fail(__FILE__, __LINE__, late.error);
    CHECK(!late.cancelled);
    CHECK_EQ(last, 1.0f);
}

CM_TEST(template_generator, write_failures_do_not_replace_the_executable) {
    Files files;
    const Image image;
    files.write(image);
    auto r = generate_struct_template_file(files.exe, files.exe);
    CHECK(!r.ok);
    CHECK(r.error.find("output path identifies the client") != std::string::npos);
    CHECK_EQ(fs::file_size(files.exe), image.bytes.size());

    r = generate_struct_template_file(files.exe, files.dir / "missing" / "template.json");
    CHECK(!r.ok);
    CHECK(!r.error.empty());
    CHECK(r.json.empty());
    CHECK(!fs::exists(files.out));
}

// A target another process holds open for a moment is replaced once it is let go (R26 L3).
CM_TEST(template_generator, waits_for_a_briefly_held_target) {
    Files files;
    files.write(Image{});
    {
        std::ofstream f(files.out, std::ios::binary);
        f << "previous template";
    }
    HANDLE held = CreateFileW(files.out.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(held != INVALID_HANDLE_VALUE);
    std::thread release([held] {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CloseHandle(held);
    });
    const auto r = generate_struct_template_file(files.exe, files.out);
    release.join();
    if (!r.ok) castlemist::test::fail(__FILE__, __LINE__, r.error);
    std::ifstream in(files.out, std::ios::binary);
    const std::string published{std::istreambuf_iterator<char>(in), {}};
    CHECK(published == r.json);
}

CM_TEST(template_generator, rejects_a_read_only_target) {
    Files files;
    files.write(Image{});
    {
        std::ofstream f(files.out, std::ios::binary);
        f << "previous template";
    }
    fs::permissions(files.out, fs::perms::owner_write, fs::perm_options::remove);
    const auto r = generate_struct_template_file(files.exe, files.out);
    fs::permissions(files.out, fs::perms::owner_write, fs::perm_options::add);
    CHECK(!r.ok);
    CHECK(!r.error.empty());
    std::ifstream in(files.out, std::ios::binary);
    const std::string kept{std::istreambuf_iterator<char>(in), {}};
    CHECK(kept == "previous template");
    CHECK_EQ(std::distance(fs::directory_iterator(files.dir), fs::directory_iterator{}), 2);
}

CM_TEST(template_generator, rejects_bad_section_tables) {
    Image image;
    image.put(kNt + 6, 0, 2);  // no sections
    auto r = generate_image(image);
    CHECK(!r.ok);
    CHECK(r.error.find("invalid PE section table") != std::string::npos);

    image = Image{};
    image.section(kSections, ".rdata", kBase + 0x100, 0x7a0, kRdataRaw, 0x800);  // inside the headers
    r = generate_image(image);
    CHECK(!r.ok);
    CHECK(r.error.find("overlapping PE sections") != std::string::npos);

    image = Image{};
    image.section(kSections + 40, ".data", kRdata + 0x400, 0x800, kDataRaw, 0x400);  // inside .rdata
    r = generate_image(image);
    CHECK(!r.ok);
    CHECK(r.error.find("overlapping PE sections") != std::string::npos);
}

// A chain of nested structs from version 1 of kTab, `levels` deep, in an enlarged .data.
Image deep_chain(size_t levels) {
    Image image;
    image.bytes.resize(kDataRaw + 0x4800);
    image.section(kSections + 40, ".data", kData, 0x4800, kDataRaw, 0x4800);
    image.write(kRdataRaw + 0x360, "n");
    image.write(kRdataRaw + 0x368, "S");
    for (size_t i = 0; i < levels; ++i) {
        const size_t at = 0x400 + i * 0x40;
        if (i + 1 < levels) image.field(at, 0x14, kRdata + 0x360, kData + at + 0x40);
        else image.field(at, 0x05, kRdata + 0x360);
        image.field(at + 0x20, 0, kRdata + 0x368);
    }
    image.put(kRdataRaw + kTab + 24, kData + 0x400, 8);
    return image;
}

CM_TEST(template_generator, limits_depth_and_field_count) {
    // Depths 0 to 255 are walked; a 257th level is too deep, and that fails the run.
    auto r = generate_image(deep_chain(256));
    if (!r.ok) castlemist::test::fail(__FILE__, __LINE__, r.error);
    CHECK_EQ(r.type_count, 2u + 256u);
    r = generate_image(deep_chain(257));
    CHECK(!r.ok);
    CHECK(r.error.find("too large or too deep") != std::string::npos);

    // A nested struct with more fields than the cap and no terminator: its records are
    // dropped (kTab's), the others kept.
    Image image;
    image.bytes.resize(kDataRaw + 0x8800);
    image.section(kSections + 40, ".data", kData, 0x8800, kDataRaw, 0x8800);
    image.write(kRdataRaw + 0x360, "n");
    image.field(0x20, 0x14, kRdata + 0x320, kData + 0x400);  // Fixture.nested -> the long struct
    for (size_t i = 0; i <= 1024; ++i) image.field(0x400 + i * 0x20, 0x05, kRdata + 0x360);
    r = generate_image(image);
    if (!r.ok) castlemist::test::fail(__FILE__, __LINE__, r.error);
    CHECK_EQ(r.warnings.size(), 3u);
    CHECK(r.warnings.at(0).find("too many fields or no terminator") != std::string::npos);
}

// Records the scripts skip are reported, and the document stays what the scripts write.
CM_TEST(template_generator, warns_about_skipped_records) {
    Image image;
    // Room for a 100-slot table: .rdata's raw range may overlap .data's; only RVAs may not.
    image.bytes.resize(0x1800);
    image.section(kSections, ".rdata", kRdata, 0x1600, kRdataRaw, 0x1600);
    const auto plain = generate_image(image);
    if (!plain.ok) castlemist::test::fail(__FILE__, __LINE__, plain.error);
    CHECK(plain.warnings.empty());

    // A root with a token64 field (0x25), as in the client's MODL TOOL records.
    image.chunk(0x100, "TOOL", 1, kRdata + 0x1d0);
    image.put(kRdataRaw + 0x1d0, kData + 0x300, 8);
    image.field(0x300, 0x25, kRdata + 0x340);
    image.field(0x320, 0, kRdata + 0x300);
    // A table with 100 versions, one above the scripts' limit.
    image.chunk(0x120, "BIGV", 100, kRdata + 0xc00);
    image.put(kRdataRaw + 0xc00, kData + 0x100, 8);
    // A version count far past any table is not explained (nor read).
    image.chunk(0x130, "HUGE", 0xffffffff, kRdata + 0xc00);
    const auto r = generate_image(image);
    if (!r.ok) castlemist::test::fail(__FILE__, __LINE__, r.error);
    CHECK(r.json == plain.json);
    CHECK_EQ(r.warnings.size(), 2u);
    CHECK(r.warnings.at(0).find("TOOL at 0x140023100 (table 0x1400231D0)") != std::string::npos);
    CHECK(r.warnings.at(0).find("token field") != std::string::npos);
    CHECK(r.warnings.at(1).find("BIGV at 0x140023120") != std::string::npos);
    CHECK(r.warnings.at(1).find("100 versions") != std::string::npos);
}

CM_TEST(template_generator, warns_about_unknown_kinds_and_shared_names) {
    Image image;
    image.field(0x200, 0x31, 0);                               // the unnamed element of Fixture.values
    image.field(0x100, 0x10, kRdata + 0x340, kData + 0x300);   // Fixture_35100.byte -> nested
    image.field(0x300, 0x30, kRdata + 0x340);                  // a nested struct: roots reject 0x30
    image.field(0x320, 0, kRdata + 0x320);
    auto r = generate_image(image);
    if (!r.ok) castlemist::test::fail(__FILE__, __LINE__, r.error);
    const auto types = Json::parse(r.json).at("types");
    CHECK_EQ(types.at("Fixture").at("fields").at(0).at("element").get<std::string>(), "dword");
    CHECK_EQ(types.at("nested").at("fields").at(0).at("kind").get<std::string>(), "dword");
    CHECK_EQ(r.warnings.size(), 2u);
    CHECK(r.warnings.at(0).find("0x31 (first seen in Fixture)") != std::string::npos);
    CHECK(r.warnings.at(1).find("0x30 (first seen in nested)") != std::string::npos);

    // A struct literally named like another's collision key: both get "Fixture_35100".
    image = Image{};
    image.write(kRdataRaw + 0x350, "Fixture_35100");
    image.put(kRdataRaw + kTab + 24, kData + 0x140, 8);
    image.field(0x140, 0, kRdata + 0x350);
    r = generate_image(image);
    if (!r.ok) castlemist::test::fail(__FILE__, __LINE__, r.error);
    CHECK_EQ(r.warnings.size(), 1u);
    CHECK(r.warnings.at(0).find("0x140035100 and 0x140035140 both got the type name Fixture_35100") !=
          std::string::npos);
}

// The installed client, whatever its build: the template generated from it must be one the
// loaders accept. Nothing here depends on the build, so a game patch keeps it valid.
CM_TEST(template_generator, client_exe) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("executable disabled by gate");
    const wchar_t* exe = _wgetenv(L"GW2_TEST_EXE");
    if (!exe || !*exe) SKIP_NO_DATA("Set GW2_TEST_EXE to the installed Gw2-64.exe");

    const auto start = std::chrono::steady_clock::now();
    const auto r = generate_struct_template(exe);
    const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start);
    if (!r.ok) castlemist::test::fail(__FILE__, __LINE__, r.error);
    std::printf("  Generated %zu chunks and %zu types in %.3f s (%llu bytes, timestamp %u, %zu warnings)\n",
                r.chunk_count, r.type_count, seconds.count(),
                static_cast<unsigned long long>(r.exe_size), r.pe_timestamp, r.warnings.size());
    for (const auto& w : r.warnings) std::printf("  warning: %s\n", w.c_str());

    const auto j = Json::parse(r.json);
    CHECK_EQ(j.at("format").get<std::string>(), "gw2packfile");
    CHECK_EQ(j.at("source").at("tool").get<std::string>(), "castlemist");
    CHECK_EQ(j.at("source").at("peTimestamp").get<uint32_t>(), r.pe_timestamp);
    CHECK_EQ(j.at("source").at("size").get<uint64_t>(), r.exe_size);
    CHECK(r.chunk_count > 0);
    CHECK(r.type_count > 0);
    // What the consumers look up: castlemist::tpl requires `types`, the model reader `fileTypes.MODL`.
    CHECK(j.at("types").is_object());
    CHECK(j.at("fileTypes").contains("MODL"));
}

// A frozen exe and the Ghidra template made from it: the port must reproduce the script's
// output exactly. Its own pair of variables, apart from GW2_TEST_EXE and GW2_TEST_TEMPLATE,
// so neither a game patch nor a natively generated GW2_TEST_TEMPLATE can turn it red.
CM_TEST(template_generator, ghidra_oracle) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("executable and template disabled by gate");
    const wchar_t* exe = _wgetenv(L"GW2_TEST_ORACLE_EXE");
    const wchar_t* oracle = _wgetenv(L"GW2_TEST_ORACLE_TEMPLATE");
    const bool has_exe = exe && *exe;
    const bool has_oracle = oracle && *oracle;
    if (!has_exe && !has_oracle)
        SKIP_OPT_IN("Set GW2_TEST_ORACLE_EXE and GW2_TEST_ORACLE_TEMPLATE to a frozen exe and its Ghidra template");
    if (!has_exe || !has_oracle)
        castlemist::test::fail(__FILE__, __LINE__,
            "GW2_TEST_ORACLE_EXE and GW2_TEST_ORACLE_TEMPLATE must be set together");

    std::ifstream in(fs::path(oracle), std::ios::binary);
    CHECK(in.good());
    auto expected = Json::parse(in);
    CHECK_EQ(expected.at("source").at("tool").get<std::string>(), "ghidra");
    const auto start = std::chrono::steady_clock::now();
    const auto r = generate_struct_template(exe);
    const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start);
    if (!r.ok) castlemist::test::fail(__FILE__, __LINE__, r.error);
    std::printf("  Generated %zu chunks and %zu types in %.3f s (%llu bytes, timestamp %u)\n",
                r.chunk_count, r.type_count, seconds.count(),
                static_cast<unsigned long long>(r.exe_size), r.pe_timestamp);

    auto actual = Json::parse(r.json);
    CHECK_EQ(actual.at("source").at("tool").get<std::string>(), "castlemist");
    expected.at("source").at("tool") = "castlemist";
    if (actual != expected) {
        const auto diff = Json::diff(expected, actual);
        castlemist::test::fail(__FILE__, __LINE__,
            "Oracle mismatch at " + diff.at(0).at("path").get<std::string>());
    }
}
