// Homestead layouts in the Map Window: which map one opens on, and files dropped on a window.

#include "test_framework.h"

#include "detail/homestead_open.h"

#include <shlobj.h>

#include <filesystem>
#include <fstream>

using namespace castlemist::ui;
using castlemist::world::HomesteadPlan;

namespace {
HomesteadPlan plan(uint32_t mapId, uint32_t file, const char* name = "Hill House") {
    HomesteadPlan p;
    p.layout.mapId = mapId;
    p.layout.mapName = name;
    p.mapFileId = file;
    return p;
}
bool has(const std::wstring& s, const wchar_t* part) { return s.find(part) != std::wstring::npos; }
} // namespace

CM_TEST(homestead, opens_on_the_map_the_file_names) {
    HomesteadTarget t = homestead_target(plan(7, 100), 0, false);   // no map open
    CHECK_EQ(t.mapFileId, 100u);
    CHECK(t.text.empty());
    t = homestead_target(plan(7, 100), 100, true);   // already on it
    CHECK_EQ(t.mapFileId, 100u);
    CHECK(t.text.empty());
    t = homestead_target(plan(7, 100), 55, false);   // another map: changed, and said
    CHECK_EQ(t.mapFileId, 100u);
    CHECK(has(t.text, L"Hill House"));
    t = homestead_target(plan(7, 0), 55, false);     // a map this game does not have
    CHECK_EQ(t.mapFileId, 0u);
    CHECK(has(t.text, L"do not have"));
    t = homestead_target(plan(7, 0, ""), 0, false);  // nameless: its number
    CHECK(has(t.text, L"map 7"));
}

CM_TEST(homestead, without_a_map_id_needs_an_open_map) {
    HomesteadTarget t = homestead_target(plan(0, 0), 55, false);
    CHECK_EQ(t.mapFileId, 55u);
    CHECK_FALSE(t.text.empty());
    t = homestead_target(plan(0, 0), 0, false);
    CHECK_EQ(t.mapFileId, 0u);
    CHECK_FALSE(t.text.empty());
}

CM_TEST(homestead, nothing_waits_for_an_ordinary_open) {
    forget_homestead();
    CHECK_FALSE(static_cast<bool>(take_homestead(55).plan));
    CHECK_FALSE(static_cast<bool>(homestead_on_map(55)));
}

CM_TEST(homestead, dropped_files_arrive_after_the_drop) {
    CHECK(SUCCEEDED(OleInitialize(nullptr)));
    const std::filesystem::path file = std::filesystem::temp_directory_path() / L"cm_test_drop_\u00e9.xml";
    std::ofstream(file) << "<x/>";
    IDataObject* data = nullptr;
    if (PIDLIST_ABSOLUTE id = ILCreateFromPathW(file.c_str())) {
        IShellFolder* folder = nullptr;
        PCUITEMID_CHILD child = nullptr;
        if (SUCCEEDED(SHBindToParent(id, IID_PPV_ARGS(&folder), &child))) {   // what the Explorer drags
            folder->GetUIObjectOf(nullptr, 1, &child, IID_IDataObject, nullptr, reinterpret_cast<void**>(&data));
            folder->Release();
        }
        ILFree(id);
    }
    CHECK(data != nullptr);

    std::vector<std::wstring> got;
    int calls = 0;
    IDropTarget* target = make_file_drop([&](const std::vector<std::wstring>& f) { got = f; ++calls; });
    DWORD effect = DROPEFFECT_COPY | DROPEFFECT_MOVE;
    target->DragEnter(nullptr, 0, {}, &effect);   // no files: refused
    CHECK_EQ(effect, static_cast<DWORD>(DROPEFFECT_NONE));
    if (data) {
        effect = DROPEFFECT_COPY | DROPEFFECT_MOVE;
        target->DragEnter(data, 0, {}, &effect);
        CHECK_EQ(effect, static_cast<DWORD>(DROPEFFECT_COPY));   // never a move: the file stays
        effect = DROPEFFECT_COPY | DROPEFFECT_MOVE;
        target->Drop(data, 0, {}, &effect);
        CHECK_EQ(calls, 0);   // the dragging program is not kept waiting
        const ULONGLONG end = GetTickCount64() + 5000;
        while (!calls && GetTickCount64() < end) {
            MSG m;
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
            Sleep(5);
        }
        CHECK_EQ(calls, 1);
        CHECK_EQ(got.size(), size_t{1});
        if (got.size() == 1) CHECK(std::filesystem::equivalent(got[0], file));
        data->Release();
    }
    CHECK_EQ(target->Release(), 0ul);
    stop_homestead();
    std::error_code ec;
    std::filesystem::remove(file, ec);
    OleUninitialize();
}
