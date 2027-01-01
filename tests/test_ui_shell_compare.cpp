/// @file
/// @brief Tools > Compare (castlemist/ui/shell_compare.h): finding the two files, reading and
///        comparing them on a worker, the tabs and the jumps, over a made-up archive.

#include "test_framework.h"

#include "castlemist/ui/shell_compare.h"
#include "castlemist/ui/shell_windows.h"

#include <windows.h>

#include <chrono>
#include <functional>
#include <map>

namespace {
using namespace castlemist::ui::shell;
namespace ex = castlemist::extract;
using Tool = CompareTool;

bool pump_until(const std::function<bool()>& done, int budget_ms = 10000) {
    const auto start = std::chrono::steady_clock::now();
    while (!done()) {
        if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(budget_ms)) return false;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    }
    return true;
}

// Files 1 to 9 by base id; the file id is ten times that. File 5 is a texture, 9 does not read.
struct FakeApp {
    uint64_t archive = 1;
    std::string dat = "none.dat";
    std::atomic<int> reads{0};
    std::atomic<bool> hold{false};
    std::vector<uint32_t> opened;
    std::map<uint32_t, std::string> names{{1, "Raven Helm"}, {2, "Raven Boots"}, {3, "Owl"}};

    static std::vector<uint8_t> bytes_of(uint32_t base) {
        std::vector<uint8_t> b(1000);
        for (size_t i = 0; i < b.size(); ++i) b[i] = static_cast<uint8_t>(i * 7);
        if (base == 2) b[500] ^= 1, b[900] ^= 1;
        if (base == 5) b[0] ^= 1;
        if (base == 3) b.insert(b.begin() + 100, 10, uint8_t{9});
        return b;
    }

    Tool::Host host() {
        Tool::Host h;
        h.dat_path = [this] { return dat; };
        h.archive = [this] { return archive; };
        h.has = [](uint32_t base) { return base >= 1 && base <= 9; };
        h.base_of_file = [](uint32_t file) { return file % 10 == 0 && file <= 90 ? file / 10 : 0; };
        h.file_of_base = [](uint32_t base) { return base * 10; };
        h.search = [this](const std::string& text) {
            std::vector<uint32_t> out;
            for (const auto& [base, name] : names)
                if (name.find(text) != std::string::npos) out.push_back(base);
            return out;
        };
        h.of_link = [](const std::string& link, std::string& why) {
            if (link == "[&good]") return std::vector<uint32_t>{3, 5};
            why = "This link shows no file.";
            return std::vector<uint32_t>{};
        };
        h.name = [this](uint32_t base) { return names.contains(base) ? names[base] : std::string(); };
        h.open = [this](uint32_t base) { opened.push_back(base); };
        h.read = [this](Gw2Dat*, uint32_t base, const std::function<bool()>& stop, std::string& error) -> Tool::File {
            ++reads;
            while (hold && !stop()) Sleep(1);
            if (stop()) return nullptr;
            if (base == 9) {
                error = "File 9 could not be read.";
                return nullptr;
            }
            auto side = std::make_shared<ex::CompareSide>();
            side->base_id = base, side->file_id = base * 10;
            side->label = base == 5 ? "Texture" : "Binary";
            side->bytes = std::make_shared<const std::vector<uint8_t>>(bytes_of(base));
            if (base == 5) {
                side->view = Tool::View::Picture;
                side->picture.width = side->picture.height = 2;
                side->picture.rgba = std::make_shared<const std::vector<uint8_t>>(16, uint8_t{50});
            }
            return side;
        };
        return h;
    }
};

struct Open {
    FakeApp app;
    Tool tool{app.host()};
    bool pair(uint32_t left, uint32_t right) {
        tool.set(0, left);
        tool.set(1, right);
        return pump_until([this] { return !tool.busy(); });
    }
};

} // namespace

CM_TEST(shell_compare, finds_by_number_name_and_link) {
    FakeApp app;
    const Tool::Host host = app.host();
    std::string why;
    std::vector<Tool::Hit> hits = compare_hits(host, " 3 ", why);
    CHECK_EQ(hits.size(), size_t{1});
    CHECK_EQ(hits[0].title, std::string("Owl"));
    CHECK_EQ(hits[0].note, std::string("Base id 3, file id 30 (your number is the base id)"));
    hits = compare_hits(host, "40", why);
    CHECK_EQ(hits.size(), size_t{1});
    CHECK_EQ(hits[0].base, 4u);
    CHECK_EQ(hits[0].title, std::string("File 40"));
    CHECK_EQ(compare_hits(host, "Raven", why).size(), size_t{2});
    app.names[1] = "Helm of the Raven";
    CHECK_EQ(compare_hits(host, "raven", why).size(), size_t{0});   // the made-up search minds the case
    CHECK_EQ(compare_hits(host, "Raven", why)[0].base, 2u);          // begins with it
    CHECK_EQ(compare_hits(host, "[&good]", why)[1].base, 5u);
    CHECK(compare_hits(host, "[&bad]", why).empty());
    CHECK_EQ(why, std::string("This link shows no file."));
    CHECK(compare_hits(host, "777", why).empty());
    CHECK_FALSE(why.empty());
    CHECK(compare_hits(host, "", why).empty());
    CHECK(why.empty());
}

CM_TEST(shell_compare, two_files_of_bytes) {
    Open o;
    CHECK_EQ(o.tool.status(), std::string("Pick a file on both sides."));
    o.app.dat.clear();
    CHECK_EQ(o.tool.status(), castlemist::ui::shell::needs_dat());
    o.app.dat = "none.dat";
    CHECK(o.pair(1, 2));
    CHECK_EQ(o.tool.words(), std::string("2 places differ: 2 bytes changed"));
    CHECK(o.tool.tab() == Tool::Tab::Bytes);
    CHECK_FALSE(o.tool.has_tab(Tool::Tab::Look));
    CHECK_FALSE(o.tool.has_tab(Tool::Tab::Fields));
    CHECK_EQ(o.tool.title(0), std::string("Raven Helm"));
    CHECK_EQ(o.tool.about(1), std::string("Base id 2, file id 20. Binary"));
    o.tool.go(true);
    CHECK_EQ(o.tool.current(), 500 / 16);
    o.tool.go(true);
    CHECK_EQ(o.tool.current(), 900 / 16);
    o.tool.go(true);   // the last one stays
    CHECK_EQ(o.tool.current(), 900 / 16);
    o.tool.go(false);
    CHECK_EQ(o.tool.current(), 500 / 16);

    // The other side is not read again.
    CHECK(o.pair(1, 3));
    CHECK_EQ(o.app.reads.load(), 3);
    CHECK_EQ(o.tool.words(), std::string("1 place differs: 10 bytes only on the right"));
    o.tool.swap();
    CHECK(pump_until([&] { return !o.tool.busy(); }));
    CHECK_EQ(o.app.reads.load(), 3);
    CHECK_EQ(o.tool.title(0), std::string("Owl"));
    CHECK_EQ(o.tool.words(), std::string("1 place differs: 10 bytes only on the left"));
    o.tool.open_file(1);
    CHECK_EQ(o.app.opened.at(0), 1u);
}

CM_TEST(shell_compare, same_file_two_kinds_and_one_that_does_not_read) {
    Open o;
    CHECK(o.pair(4, 4));
    CHECK_EQ(o.tool.words(), std::string("Both sides are the same file"));
    CHECK(o.pair(4, 5));
    CHECK_EQ(o.tool.words(), std::string("Two kinds of file: Binary and Texture"));
    CHECK(o.tool.tab() == Tool::Tab::Bytes);
    CHECK(o.pair(4, 9));
    CHECK(o.tool.result() == nullptr);
    CHECK(o.tool.failed(1));
    CHECK_EQ(o.tool.about(1), std::string("File 9 could not be read."));
    CHECK(o.pair(4, 1));
    CHECK_EQ(o.tool.words(), std::string("Same bytes"));
}

CM_TEST(shell_compare, a_tab_picked_by_hand_stays) {
    Open o;
    CHECK(o.pair(5, 5));
    CHECK(o.tool.tab() == Tool::Tab::Look);
    CHECK(o.tool.bytes() == nullptr);   // nobody asked for them
    o.tool.set_tab(Tool::Tab::Bytes);
    CHECK(pump_until([&] { return !o.tool.busy(); }));
    CHECK(o.tool.bytes() != nullptr);
    o.tool.swap();
    CHECK(pump_until([&] { return !o.tool.busy(); }));
    CHECK(o.tool.tab() == Tool::Tab::Bytes);
}

CM_TEST(shell_compare, stops_and_goes_on) {
    Open o;
    o.app.hold = true;
    o.tool.set(0, 1);
    o.tool.set(1, 2);
    CHECK(o.tool.busy());
    CHECK_EQ(o.tool.status(), std::string("Reading both files\u2026"));
    o.tool.swap();   // while they are read
    o.tool.stop();
    CHECK(pump_until([&] { return !o.tool.busy(); }));
    CHECK_EQ(o.tool.status(), std::string("Stopped."));
    CHECK(o.tool.result() == nullptr);
    o.app.hold = false;
    o.tool.again();
    CHECK(pump_until([&] { return !o.tool.busy(); }));
    CHECK(o.tool.result() != nullptr);
    CHECK_EQ(o.tool.title(0), std::string("Raven Boots"));

    // Another archive: both are read again.
    const int before = o.app.reads;
    o.app.archive = 2;
    o.tool.refresh();
    CHECK(pump_until([&] { return !o.tool.busy(); }));
    CHECK_EQ(o.app.reads.load(), before + 2);
    CHECK(o.tool.result() != nullptr);
}
