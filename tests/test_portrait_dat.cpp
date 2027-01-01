/// @file
/// @brief The portrait cameras of models in the real archive (castlemist/extract/portrait_camera.h).

#include "test_framework.h"
#include "gw2_fixture.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/portrait_camera.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/collectibles.h"
#include "castlemist/npc/catalogue.h"
#include "castlemist/npc/export.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/photo.h"
#include "castlemist/render/portrait_view.h"
#include "castlemist/ripper/thumbnail.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace ex = castlemist::extract;

Gw2Dat& shared_dat() {
    static Gw2Dat dat;
    static bool tried = false;
    if (!tried) {
        tried = true;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            try { load_dat_file(dat, path); } catch (const std::exception&) {}
        }
    }
    if (dat.mft_data_list.empty()) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    return dat;
}

} // namespace

// Human women, a dog and a snowman: the head about in the middle of both pictures, and the width there.
CM_TEST(portrait_dat, known_models_have_their_head_in_the_picture) {
    struct Known { uint32_t file; float eye[3], wide; };
    Gw2Dat& dat = shared_dat();
    for (const Known& k : {Known{2014473, {-35.03f, -50.65f, -96.29f}, 22.9f}, {3628514, {-16.0f, -37.2f, -72.0f}, 15.2f},
                           {2476479, {-156.9f, -238.1f, -101.0f}, 80.5f}, {524375, {-48.8f, -112.0f, -87.6f}, 44.0f}}) {
        FIXTURE_ROW(dat, k.file, "MODL");
        ModelLoadOptions options;
        options.wantGame = false;
        options.resolveAnimImports = false;
        const auto m = load_model_by_fileid(dat, k.file, options);
        CHECK(m != nullptr);
        const ex::PortraitBones b = ex::portrait_bones(*m);
        CHECK(b.head >= 0 && b.spots.size() == 2 && b.spots[0].side == 'L' && b.spots[1].side == 'R');
        const auto rest = ex::pose_of(*m, -1);
        for (int i = 0; i < 2; ++i) {
            const auto c = ex::portrait_camera(b, i, rest, 0, m->center);
            CHECK(c && c->own);
            if (!c) return;
            const float* head = rest[static_cast<size_t>(b.head)].pos;
            const float half = c->distance * ex::portrait_half_tan();
            float x = 0, y = 0;
            for (int n = 0; n < 3; ++n) x += (head[n] - c->eye[n]) * c->right[n], y += (head[n] - c->eye[n]) * c->up[n];
            CHECK(std::fabs(x / half) < 0.25f && std::fabs(y / half) < 0.25f);
            CHECK((c->eye[0] < 0) == (i == 0));
            if (i) continue;
            for (int n = 0; n < 3; ++n) CHECK_NEAR(c->eye[n], k.eye[n], 0.1f);
            CHECK_NEAR(2 * half, k.wide, 0.1f);
        }
    }
}

// CM_PORTRAIT_FILES="1 2 3": prints what those models hold, to look for new ones.
CM_TEST(portrait_dat, print_the_models_asked_for) {
    const char* files = std::getenv("CM_PORTRAIT_FILES");
    if (!files) return;
    Gw2Dat& dat = shared_dat();
    std::istringstream in(files);
    for (uint32_t file; in >> file;) {
        for (const bool imports : {false, true}) {
            ModelLoadOptions options;
            options.wantGame = false;
            options.resolveAnimImports = imports;
            const auto m = load_model_by_fileid(dat, file, options);
            if (!m) { std::printf("%u: no model\n", file); break; }
            const ex::PortraitBones b = ex::portrait_bones(*m);
            const int clip = ex::portrait_clip(*m, false);
            const float tall = ex::body_height(*m);
            std::printf("%u imports %d: tall %.1f, head %d, spots %zu, clips %zu, pose %d %s\n", file, imports, tall, b.head,
                        b.spots.size(), m->animClips.size(), clip, clip >= 0 ? m->animClips[static_cast<size_t>(clip)].name.c_str() : "");
            for (const int pose_clip : {-1, clip}) {
                const auto pose = ex::pose_of(*m, pose_clip);
                for (int i = 0; i < b.count(); ++i)
                    if (const auto c = ex::portrait_camera(b, i, pose, tall, m->center)) {
                        const float* h = b.head >= 0 ? pose[static_cast<size_t>(b.head)].pos : m->center;
                        float x = 0, y = 0;
                        for (int k = 0; k < 3; ++k) x += (h[k] - c->eye[k]) * c->right[k], y += (h[k] - c->eye[k]) * c->up[k];
                        const float half = c->distance * ex::portrait_half_tan();
                        std::printf("   clip %d, %d%c%d: eye %.1f %.1f %.1f, head %.1f %.1f %.1f, away %.1f, wide %.1f, head at %.2f %.2f\n",
                                    pose_clip, i, i < static_cast<int>(b.spots.size()) && b.spots[size_t(i)].side ? b.spots[size_t(i)].side : '-',
                                    i < static_cast<int>(b.spots.size()) ? b.spots[size_t(i)].set : 0, c->eye[0], c->eye[1], c->eye[2],
                                    h[0], h[1], h[2], c->distance, 2 * half, x / half, y / half);
                    }
                if (clip < 0) break;
            }
        }
    }
}

// CM_PORTRAIT_SHEET=<folder>: the picture lists use and the portrait of many models, for the eye. Mounts and
// minis from the game's own lists, and the files of CM_PORTRAIT_FILES.
CM_TEST(portrait_dat, draw_both_pictures_of_many_models) {
    const char* folder = std::getenv("CM_PORTRAIT_SHEET");
    if (!folder) return;
    using namespace castlemist;
    Gw2Dat& dat = shared_dat();
    std::vector<std::pair<std::string, uint32_t>> files;
    if (const char* more = std::getenv("CM_PORTRAIT_FILES")) {
        std::istringstream in(more);
        for (uint32_t f; in >> f;) files.emplace_back("file", f);
    }
    const auto all = collect::load_collectibles([&](uint32_t file) -> std::vector<uint8_t> {
        const uint32_t base = get_by_base_id(dat, file);
        if (!base || base > dat.mft_data_list.size()) return {};
        const MftData& e = dat.mft_data_list[base - 1];
        return cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0);
    });
    std::map<std::string, std::vector<uint32_t>> lists;
    for (const collect::Collectible& c : all.list) {
        if (!c.model()) continue;
        if (c.kind == collect::Kind::Mount) lists[std::string("mount-") + collect::mount_name(c.mount())].push_back(c.model());
        else if (c.kind != collect::Kind::Outfit) lists[collect::kind_word(c.kind)].push_back(c.model());
    }
    for (const auto& [name, models] : lists) {
        const size_t want = name == "Mini" ? 40 : name == "Novelty" || name == "Glider" ? 8 : 3;
        for (size_t i = 0; i < want && i < models.size(); ++i) files.emplace_back(name, models[i * models.size() / want]);
    }
    double load = 0, old_ms = 0, new_ms = 0;
    auto ms = [t = std::chrono::steady_clock::now()]() mutable {
        const auto now = std::chrono::steady_clock::now();
        const double d = std::chrono::duration<double, std::milli>(now - t).count();
        t = now;
        return d;
    };
    const auto save = [&](const std::string& name, const ripper::ImageRgba& img) {
        if (img.px.empty()) return;
        FILE* f = std::fopen((std::string(folder) + "/" + name + ".ppm").c_str(), "wb");
        if (!f) return;
        std::fprintf(f, "P6 %d %d 255\n", img.w, img.h);
        for (size_t i = 0; i < img.px.size(); i += 4) std::fwrite(&img.px[i], 1, 3, f);
        std::fclose(f);
    };
    for (const auto& [name, file] : files) {
        ModelLoadOptions options;
        options.wantGame = false;
        options.resolveAnimImports = false;
        options.clothMeshes = true;
        (void)ms();
        const auto m = load_model_by_fileid(dat, file, options);
        load += ms();
        if (!m || m->meshes.empty()) { std::printf("%s %u: no model\n", name.c_str(), file); continue; }
        ripper::ThumbnailView view = ripper::three_quarter_top_view();
        view.frame_drawn = true;
        save(name + "_" + std::to_string(file) + "_old", ripper::render_thumbnail(*m, 160, view));
        old_ms += ms();
        const auto portrait = ripper::render_portrait(*m, 160, 0, view);
        new_ms += ms();
        save(name + "_" + std::to_string(file) + "_new", portrait);
        save(name + "_" + std::to_string(file) + "_right", ripper::render_portrait(*m, 160, 1, view));
        const bool taken = ripper::render_list_picture(*m, 160).px == portrait.px;
        size_t ground = 0;
        for (size_t i = 0; i < portrait.px.size(); i += 4) ground += std::equal(view.background.begin(), view.background.end(), &portrait.px[i]);
        const int clip = ex::portrait_clip(*m, false);
        std::printf("%s %u: joints %zu, spots %zu, head %d, clip %s, drawn %.2f, %s\n", name.c_str(), file, m->joints.size(),
                    ex::portrait_bones(*m).spots.size(), ex::portrait_bones(*m).head,
                    clip >= 0 ? m->animClips[static_cast<size_t>(clip)].name.c_str() : "none",
                    portrait.px.empty() ? 0.0 : 1 - ground / (portrait.px.size() / 4.0), taken ? "portrait" : "whole");
        (void)ms();
    }
    // Characters dressed from their look, in the 3D view with its own light.
    namespace r = castlemist::render;
    const HWND wnd = CreateWindowExA(0, "STATIC", "portraits", WS_POPUP, 0, 0, 320, 320, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
    int dressed = 0;
    if (r::initialize(wnd)) {
        r::on_resize(320, 320);
        for (const collect::Collectible& c : all.list) {
            if (c.no_model != collect::NoModel::Dressed || dressed >= 8) continue;
            const npc::NpcModel body = npc::npc_model(dat, npc::character_looks(c.look));
            if (!body.model) continue;
            r::set_model(*body.model);
            r::set_gizmo_mode(r::GizmoMode::None);
            const int clip = ex::portrait_clip(*body.model, true);
            if (clip >= 0) r::set_animation(clip);
            r::set_playing(false);
            r::set_anim_time(0);
            std::printf("dressed %u: %zu parts, %d portraits, clip %s\n", c.id, body.model->meshes.size(), r::portrait_count(),
                        clip >= 0 ? body.model->animClips[static_cast<size_t>(clip)].name.c_str() : "none");
            const auto camera = r::portrait_camera(1);
            if (!camera) continue;
            ++dressed;
            r::place_portrait(*camera);
            std::string error;
            auto shot = r::PhotoShot::begin(320, 320, false, 8, error);
            while (shot && !shot->done() && shot->step()) {}
            if (!shot || !shot->done()) continue;
            const r::PhotoPixels p = r::resolve_photo(shot->take());
            save("dressed_" + std::to_string(c.id), {p.width, p.height, p.rgba});
        }
        r::shutdown();
    }
    DestroyWindow(wnd);
    std::printf("%zu models: read %.0f ms, picture %.0f ms, portrait %.0f ms\n", files.size(), load, old_ms, new_ms);
}
