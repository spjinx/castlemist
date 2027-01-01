/// @file
/// @brief CASTLEMIST_SHELL_LONG_TOUR (windows_panel.h): hours of use in some minutes. Does what <dir>/plan.txt says
///        and writes after each part what the program holds: memory, handles, windows, threads, graphics memory.
///
/// One line of the plan for one part:
///   rest <seconds>
///   windows <times> <seconds open> [command...]   each window of the table (or those) opened and closed that often;
///                                                 "photo" for photo mode of the model on show
///   keep <command...>                             opened, and left open
///   open models|textures|all <count>              that many entries, spread over the archive
///   bases <times> <base id>...                    these entries, with the time each took
///   maps <seconds open> <map file id>...          one after the other in the Map Window, which then closes
///   archives <times>                              the archive of CASTLEMIST_SHELL_TOUR_SECOND and the first one again
///   close <milliseconds>                          the application closes that long after the part before
/// Without a line "close" it closes at the end.

#include "photo_window.h"
#include "shell_app.h"
#include "shell_win32.h"
#include "windows_panel.h"

#include "castlemist/ui/shell_map_window.h"
#include "castlemist/ui/shell_photo.h"
#include "castlemist/ui/shell_windows.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <vector>

#include <windows.h>
#include <dxgi1_4.h>
#include <psapi.h>
#include <tlhelp32.h>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Then = std::function<void()>;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

size_t thread_count() {
    size_t n = 0;
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    THREADENTRY32 t{};
    t.dwSize = sizeof t;
    for (BOOL more = Thread32First(snap, &t); more; more = Thread32Next(snap, &t)) n += t.th32OwnerProcessID == GetCurrentProcessId();
    CloseHandle(snap);
    return n;
}

// Of this program, on all cards.
uint64_t graphics_memory() {
    static const auto create = reinterpret_cast<HRESULT(WINAPI*)(REFIID, void**)>(
        reinterpret_cast<void*>(GetProcAddress(LoadLibraryW(L"dxgi.dll"), "CreateDXGIFactory1")));
    IDXGIFactory1* factory = nullptr;
    if (!create || FAILED(create(IID_PPV_ARGS(&factory)))) return 0;
    uint64_t sum = 0;
    IDXGIAdapter1* card = nullptr;
    for (UINT i = 0; SUCCEEDED(factory->EnumAdapters1(i, &card)); ++i) {
        IDXGIAdapter3* c3 = nullptr;
        if (SUCCEEDED(card->QueryInterface(IID_PPV_ARGS(&c3)))) {
            DXGI_QUERY_VIDEO_MEMORY_INFO info{};
            if (SUCCEEDED(c3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) sum += info.CurrentUsage;
            c3->Release();
        }
        card->Release();
    }
    factory->Release();
    return sum;
}

class LongTour {
public:
    LongTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "long-tour.txt");
        std::ifstream in(dir / "plan.txt");
        for (std::string line; std::getline(in, line);)
            if (!line.empty() && line[0] != '#') plan.push_back(line);
        log << "what: MB in use, handles, GDI objects, windows and other USER objects, threads, MB on the graphics card; the window stood still for at most\n";
        beat.start(slint::TimerMode::Repeated, milliseconds(10), [this] {
            still = std::max(still, ms_since(last_beat));
            last_beat = Clock::now();
        });
        until([this] { return ready() && app.cat->indexed; }, [this] {
            note("start");
            next();
        }, 180000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::string> plan;
    size_t at = 0;
    slint::Timer timer, beat;
    Clock::time_point last_beat = Clock::now();
    double still = 0;

    bool ready() const { return app.core_ready && app.cat && !app.list_busy && !app.catalog_loading && !app.ui->get_status_busy(); }

    void until(std::function<bool()> cond, Then then, int budget_ms) {
        const auto start = Clock::now();
        timer.start(slint::TimerMode::Repeated, milliseconds(10), [this, cond, then, start, budget_ms] {
            const bool late = ms_since(start) > budget_ms;
            if (!cond() && !late) return;
            if (late) log << "  (waited " << budget_ms << " ms in vain)\n";
            const Then go = then;   // stopping the timer lets go of this function
            timer.stop();
            go();
        });
    }
    void rest(int ms, Then then) {
        const auto start = Clock::now();
        until([start, ms] { return ms_since(start) >= ms; }, std::move(then), ms + 60000);
    }

    void note(const std::string& what) {
        PROCESS_MEMORY_COUNTERS_EX m{};
        m.cb = sizeof m;
        GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof m);
        DWORD handles = 0;
        GetProcessHandleCount(GetCurrentProcess(), &handles);
        log << what << ": " << (m.PrivateUsage >> 20) << " MB, " << handles << " handles, " << GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS)
            << " GDI, " << GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS) << " USER, " << thread_count() << " threads, "
            << (graphics_memory() >> 20) << " MB card, still " << static_cast<int>(still) << " ms\n";
        log.flush();
        still = 0;
        last_beat = Clock::now();
    }

    void next() {
        if (at >= plan.size()) {
            log << "done\n";
            log.close();
            cm::request_close();
            return;
        }
        std::istringstream in(plan[at++]);
        std::string what;
        in >> what;
        const auto words = [&in] {
            std::vector<std::string> w;
            for (std::string s; in >> s;) w.push_back(s);
            return w;
        };
        const auto numbers = [&in] {
            std::vector<uint32_t> n;
            for (uint32_t i; in >> i;) n.push_back(i);
            return n;
        };
        if (what == "rest") {
            double s = 0;
            in >> s;
            rest(static_cast<int>(s * 1000), [this] {
                note("rested");
                next();
            });
        } else if (what == "windows") {
            int times = 0;
            double open = 0;
            in >> times >> open;
            std::vector<std::string> ids = words();
            if (ids.empty())
                for (const cm::WindowRow& w : cm::windows())
                    // Not those that ask for a file, go online or need a model.
                    if (w.legacy_id && std::string_view(w.id) != "tools.homestead" && std::string_view(w.id) != "tools.download-names" &&
                        std::string_view(w.id) != "tools.pose" && std::string_view(w.id) != "tools.map-window")
                        ids.push_back(w.id);
            open_close(ids, 0, 0, times, static_cast<int>(open * 1000));
        } else if (what == "keep") {
            for (const std::string& id : words()) app.run_command(id);
            next();
        } else if (what == "open") {
            std::string kind;
            size_t count = 0;
            in >> kind >> count;
            std::vector<uint32_t> all;
            for (uint32_t r = 0; r < app.cat->rows(); ++r) {
                const cm::Kind k = app.cat->kind_of_row(r);
                if (kind == "models" ? castlemist::db::is_mesh_kind(k) : kind == "textures" ? k >= cm::Kind::TexAtec && k <= cm::Kind::TexWebp : true)
                    all.push_back(app.cat->base_id[r]);
            }
            std::vector<uint32_t> some;
            for (size_t i = 0; i < count && !all.empty(); ++i) some.push_back(all[i * all.size() / count]);
            open_entries(std::move(some), 0, kind, false);
        } else if (what == "bases") {
            size_t times = 0;
            in >> times;
            const std::vector<uint32_t> once = numbers();
            std::vector<uint32_t> list;
            for (size_t i = 0; i < times; ++i) list.insert(list.end(), once.begin(), once.end());
            open_entries(std::move(list), 0, "entries", true);
        } else if (what == "maps") {
            double open = 0;
            in >> open;
            open_maps(numbers(), 0, static_cast<int>(open * 1000));
        } else if (what == "archives") {
            int times = 0;
            in >> times;
            const char* const second = std::getenv("CASTLEMIST_SHELL_TOUR_SECOND");
            if (!second) return next();
            swap_archives(cm::archive_path(), std::filesystem::path(second).wstring(), 0, 2 * times);
        } else if (what == "close") {
            int ms = 0;
            in >> ms;
            rest(ms, [this] {
                note("closing");
                log << "done\n";
                log.close();
                cm::request_close();
            });
        } else {
            log << "not known: " << what << "\n";
            next();
        }
    }

    void open_close(std::vector<std::string> ids, size_t i, int time, int times, int open_ms) {
        if (i >= ids.size()) return next();
        const size_t before = tool_windows(app.top).size();
        const auto asked = Clock::now();
        if (ids[i] == "photo") open_photo_window(app.top, cm::viewer_photo());
        else app.run_command(ids[i]);
        until([this, before] { return tool_windows(app.top).size() > before; }, [=, this] {
            const double shown = ms_since(asked);
            rest(open_ms, [=, this] {
                const auto closing = Clock::now();
                const std::vector<HWND> open = tool_windows(app.top);
                for (size_t w = 0; w + before < open.size(); ++w) PostMessageW(open[w], WM_CLOSE, 0, 0);
                until([this, before] { return tool_windows(app.top).size() <= before; }, [=, this] {
                    const double gone = ms_since(closing);
                    rest(300, [=, this] {
                        const int n = time + 1;
                        if (n == 1 || n == 2 || n == times / 2 || n == times)
                            note(ids[i] + " " + std::to_string(n) + " (there after " + std::to_string(static_cast<int>(shown)) + " ms, gone after " +
                                 std::to_string(static_cast<int>(gone)) + " ms)");
                        if (n < times) open_close(ids, i, n, times, open_ms);
                        else open_close(ids, i + 1, 0, times, open_ms);
                    });
                }, 10000);
            });
        }, 10000);
    }

    void open_entries(std::vector<uint32_t> bases, size_t i, std::string what, bool each) {
        if (i >= bases.size()) return next();
        const auto asked = Clock::now();
        const uint32_t base = bases[i];
        const uint64_t before = app.applied_serial;
        app.open_base(base);
        until([this, base, before] { return app.applied_base == base && app.applied_serial != before; }, [=, this] {
            const double took = ms_since(asked);
            rest(each ? 400 : 60, [=, this] {
                if (each) note(std::to_string(base) + " (" + std::to_string(static_cast<int>(took)) + " ms)");
                else if ((i + 1) % std::max<size_t>(1, bases.size() / 6) == 0) note(what + " " + std::to_string(i + 1));
                open_entries(bases, i + 1, what, each);
            });
        }, 30000);
    }

    void open_maps(std::vector<uint32_t> files, size_t i, int open_ms) {
        if (i >= files.size()) {
            for (const HWND w : tool_windows(app.top)) PostMessageW(w, WM_CLOSE, 0, 0);
            return until([] { return !cm::map_is_open(); }, [this] {
                rest(2000, [this] {
                    note("the Map Window closed");
                    next();
                });
            }, 20000);
        }
        const auto asked = Clock::now();
        cm::map_open(files[i]);
        until([file = files[i]] {
            const cm::MapStatus s = cm::map_status();
            return s.open && s.file_id == file && (s.progress >= 0 || s.failed || !s.loading);
        }, [=, this] {
            const double ground = ms_since(asked);
            until([] { return !cm::map_status().loading; }, [=, this] {
                const double all = ms_since(asked);
                rest(open_ms, [=, this] {
                    note("map " + std::to_string(files[i]) + " (ground after " + std::to_string(static_cast<int>(ground)) + " ms, all after " +
                         std::to_string(static_cast<int>(all)) + " ms)");
                    open_maps(files, i + 1, open_ms);
                });
            }, 180000);
        }, 60000);
    }

    void swap_archives(std::wstring first, std::wstring second, int i, int times) {
        if (i >= times) return next();
        const bool away = i % 2 == 0;
        if (!cm::open_archive(away ? second : first)) log << "NOT opened\n";
        rest(1000, [=, this] {
            until([this, away] { return ready() && (away || app.cat->indexed); }, [=, this] {
                rest(away ? 1500 : 6000, [=, this] {
                    if (!away) note("another archive and back " + std::to_string(i / 2 + 1));
                    swap_archives(first, second, i + 1, times);
                });
            }, 60000);
        });
    }
};

} // namespace

std::shared_ptr<void> make_long_tour(App& app, const std::string& dir) { return std::make_shared<LongTour>(app, dir); }

} // namespace castlemist::shell
