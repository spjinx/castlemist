/// @file
/// @brief The decorations' lists for the model on show (detail/decoration_list.h).

#include "detail/decoration_list.h"

#include "detail/app_state.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_content_tree.h"

#include <atomic>
#include <exception>
#include <thread>

namespace castlemist::ui {

namespace cs = castlemist::cschema;

namespace {

struct Reader {
    uint64_t archive = 0;
    std::shared_ptr<cs::DecorationTable> table = std::make_shared<cs::DecorationTable>();   // the worker's until `done`
    std::atomic<bool> done{false};
    std::jthread worker;

    Reader(uint64_t of, std::unique_ptr<shell::ContentTreeSource> source, HWND tell) : archive(of) {
        worker = std::jthread([this, src = std::move(source), tell](std::stop_token stop) {
            try {
                *table = cs::read_decorations([&](uint32_t file) { return src->read_pack(file); }, [&] { return stop.stop_requested(); });
            } catch (const std::exception&) {
                *table = {};   // the archive is busy or damaged: no model is called a decoration
            }
            done = true;
            if (tell && !stop.stop_requested()) PostMessageW(tell, WM_APP_DECORATIONS_READ, 0, 0);
        });
    }
};
std::unique_ptr<Reader> g_reader;

} // namespace

std::shared_ptr<const cs::DecorationTable> known_decorations() {
    if (!g_app || !g_app->dat_loaded) return nullptr;
    if (!g_reader || g_reader->archive != shell::archive_generation()) {
        g_reader.reset();
        std::unique_ptr<shell::ContentTreeSource> source = shell::content_tree_dat_source();
        if (!source) return nullptr;
        g_reader = std::make_unique<Reader>(shell::archive_generation(), std::move(source), g_app->hwnd_main);
    }
    return g_reader->done ? g_reader->table : nullptr;
}

uint32_t decoration_sound(const cs::DecorationTable& table, uint32_t model) {
    if (!model) return 0;
    for (const bool shown_in_list : {false, true})
        for (const auto* list : {&table.homestead, &table.guild}) {
            // The lowest id of those with this model, so that the answer is always the same.
            const cs::Decoration* found = nullptr;
            for (const auto& [id, d] : *list)
                if (d.sound && (shown_in_list ? d.own_model : d.model) == model && (!found || id < found->id)) found = &d;
            if (found) return found->sound;
        }
    return 0;
}

uint32_t decoration_sound_of_entry(uint32_t mft_index) {
    const auto table = mft_index == UINT32_MAX ? nullptr : known_decorations();
    if (!table) return 0;
    // Asked on every frame: the last answer is kept.
    static std::weak_ptr<const cs::DecorationTable> of;
    static uint32_t entry = UINT32_MAX, sound = 0;
    if (entry == mft_index && of.lock() == table) return sound;
    of = table;
    entry = mft_index;
    sound = 0;
    for (const uint32_t file : shell::file_ids_of_base(mft_index + 1))
        if (!sound) sound = decoration_sound(*table, file);
    return sound;
}

const cs::DoorSkin* door_of_entry(uint32_t mft_index) {
    const auto table = mft_index == UINT32_MAX ? nullptr : known_decorations();
    if (!table) return nullptr;
    for (const uint32_t file : shell::file_ids_of_base(mft_index + 1))
        if (const cs::DoorSkin* door = table->door(file)) return door;   // the reader keeps the table
    return nullptr;
}

void on_decorations_read() {
    if (!g_app || !g_app->has_loaded_entry || g_app->current_entry().kind != PreviewKind::Model || !g_app->current_entry().model) return;
    if (put_on_door_dyes()) rebake_armor_dyes();
    sync_anim_timer();   // it may have sounds now
}

} // namespace castlemist::ui
