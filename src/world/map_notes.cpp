/// @file
/// @brief The notes about all maps (map_notes.h).

#include "castlemist/world/map_notes.h"

#include "castlemist/core/squeeze.h"
#include "castlemist/db/archive_identity.h"
#include "castlemist/extract/model_similar.h"
#include "castlemist/format/map_markers.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/map_markers.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>
#include <utility>

namespace castlemist::world {
namespace {

constexpr size_t kModelsToRead = 4000;         // a map that is another one altogether is no reason to read for minutes

NotedModel model_of(const castlemist::extract::ModelPrint& print) {
    NotedModel m;
    double sum = 0;
    uint64_t shape = 0;
    for (const uint16_t s : print.size) sum += std::pow(std::exp2(s / 1024.0 - 6), 2);
    for (const auto& mesh : print.meshes) shape += mesh.hash * 0x9E3779B97F4A7C15ull;
    m.reach = static_cast<float>(std::sqrt(sum) / 2);
    m.shape = std::max<uint32_t>(1, static_cast<uint32_t>(shape >> 32));
    return m;
}

constexpr size_t kMostUnpacked = 256u << 20;   // of one note: a damaged one must not eat the memory

} // namespace

std::vector<uint8_t> squeezed_note(const MapNote& note) { return core::squeeze(pack_note(note)); }

std::optional<MapNote> unsqueezed_note(const std::vector<uint8_t>& bytes) {
    const auto raw = core::unsqueeze(bytes, kMostUnpacked);
    return raw ? unpack_note(*raw) : std::nullopt;
}

MapsToNote maps_to_note(const std::filesystem::path& index_db, const std::string& revision, std::string& error) {
    MapsToNote out;
    if (!db::model_shapes_of_index(index_db, revision, [&](uint32_t base, std::span<const uint8_t> bytes) {
            const auto print = castlemist::extract::unpack_model_print(bytes);
            if (print && !print->meshes.empty()) out.models[base] = model_of(*print);
        }, error))
        return {};
    out.maps = db::maps_of_index(index_db, revision, error);
    return out;
}

NotedModel noted_model(Gw2Dat& dat, uint32_t file_id, const std::unordered_map<uint32_t, NotedModel>& models) {
    const auto it = models.empty() ? models.end() : models.find(get_by_base_id(dat, file_id));
    NotedModel m = it == models.end() ? NotedModel{} : it->second;
    m.file_id = lowest_file_id(dat, file_id);
    return m;
}

MapNote map_as_it_is(Gw2Dat& dat, const nlohmann::json& struct_template, uint32_t file, const std::unordered_map<uint32_t, NotedModel>& models,
                     bool exact) {
    const auto bytes = read_file_bytes(dat, file);
    if (!bytes) throw std::runtime_error("this map is not in that Gw2.dat");
    return read_map_note(*bytes, struct_template, [&](uint32_t f) { return noted_model(dat, f, models); }, exact ? kFineSquares : kNoteSquares);
}

MapChanges compare_with_models(MapNote& was, Gw2Dat* was_dat, MapNote& now, Gw2Dat& now_dat, const nlohmann::json& struct_template,
                               const std::function<bool()>& stop) {
    MapChanges first = compare_maps(was, now);
    std::map<uint32_t, NotedModel> models;
    size_t read = 0;
    const auto learn = [&](const NotedProp& p, Gw2Dat& dat) {
        if (!p.file_id || p.shape || models.contains(p.file_id) || read >= kModelsToRead || (stop && stop())) return;
        NotedModel& m = models[p.file_id];
        try {
            const auto bytes = read_file_bytes(dat, p.file_id);
            castlemist::extract::ModelPrint print;
            if (!bytes) return;
            ++read;
            if (castlemist::extract::read_model_print(*bytes, struct_template, print) == castlemist::extract::GuessRead::Ok) m = model_of(print);
        } catch (const std::exception&) {
            // It keeps the size it had.
        }
    };
    for (const MapChange& c : first.all) {
        if (c.what != MapChange::What::Prop) continue;
        if (c.how != MapChange::How::New) learn(c.before, was_dat ? *was_dat : now_dat);
        if (c.how != MapChange::How::Gone) learn(c.after, now_dat);
    }
    std::erase_if(models, [](const auto& m) { return !m.second.shape; });
    if (models.empty() || (stop && stop())) return first;
    for (MapNote* n : {&was, &now})
        for (NotedProp& p : n->props)
            if (const auto it = models.find(p.file_id); it != models.end() && !p.shape) {
                p.shape = it->second.shape;
                p.reach = it->second.reach * std::fabs(p.size);
            }
    return compare_maps(was, now);
}

NoteMapsResult note_maps(Gw2Dat& dat, const nlohmann::json& struct_template, db::MapNoteStore& store, const MapsToNote& index,
                         const std::string& revision, const NoteMapsOptions& options) {
    NoteMapsResult out;
    const std::vector<db::MapFile>& maps = index.maps;
    const int reader = index.models.empty() ? kNoteWithoutShapes : kNoteWithShapes;
    out.maps = maps.size();
    const auto stopped = [&] { return options.stop && options.stop->load(); };
    const auto versions = store.versions(out.error);
    if (!out.error.empty()) return out;
    out.first = versions.empty();
    const auto known = std::ranges::find(versions, revision, &db::MapNoteStore::Version::revision);
    const auto before = store.newest(reader, out.error);
    if (!out.error.empty()) return out;
    // Done already, unless what was noted without the shapes can have them now. Notes of an older version stay as they are.
    out.done = known != versions.end() && (known + 1 != versions.end() || (known->complete && before.size() == store.newest(kNoteWithoutShapes, out.error).size()));
    if (out.done || stopped()) {
        out.bytes = store.bytes();
        return out;
    }
    if (maps.empty()) return out.error = "the index has no maps", out;
    if (db::archive_identity_of(dat).to_string() != revision) return out.error = "Gw2.dat is not the version of the index", out;

    if (!store.begin(revision, options.seen_utc, out.error)) return out;
    std::map<uint32_t, db::MapFile> had;
    for (const db::MapFile& f : before) had.emplace(f.map, f);
    std::vector<db::MapFile> todo;
    for (const db::MapFile& f : maps)
        if (const auto it = had.find(f.map); it == had.end() || !it->second.same_bytes(f)) todo.push_back(f);
    std::set<uint32_t> there;
    for (const db::MapFile& f : maps) there.insert(f.map);
    for (const db::MapFile& f : store.newest(kNoteWithoutShapes, out.error))
        if (f.map && !there.contains(f.map) && !store.gone(revision, f.map, out.error)) return out;
    // The largest first: at the end no thread waits for one that has just begun a large one.
    std::ranges::stable_sort(todo, std::greater{}, &db::MapFile::unpacked);

    std::mutex lock;   // the store, `out` and `error`
    std::atomic<size_t> next{0};
    size_t done = 0;
    const auto work = [&] {
        if (options.quiet) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
        for (size_t i; !stopped() && (i = next++) < todo.size();) {
            std::vector<uint8_t> note;
            try {
                note = squeezed_note(map_as_it_is(dat, struct_template, todo[i].map, index.models, false));
            } catch (const std::exception&) {
                // A map that can not be read has no note, and is tried again after the next update.
            }
            const std::scoped_lock hold(lock);
            if (!out.error.empty()) return;
            if (note.empty()) ++out.unreadable;
            else if (!store.add(revision, todo[i], reader, note, out.error)) return;
            ++out.read;
            if (options.progress) options.progress(++done, todo.size());
        }
    };
    {
        std::vector<std::jthread> threads;
        for (unsigned i = 1; i < std::min<size_t>(std::max(1u, options.threads), todo.size()); ++i) threads.emplace_back(work);
        work();
    }
    if (!out.error.empty() || stopped()) return out;

    // The markers are not in the map files. Any update can change them, and they are one small note for all maps.
    const auto markers = read_map_markers(dat, std::max(1u, options.threads), stopped);
    if (stopped()) return out;
    if (markers.error.empty() && !markers.all.empty()) {
        auto of = marker_notes(markers);
        for (auto& [file, list] : of) file = lowest_file_id(dat, file);
        const std::vector<uint8_t> note = core::squeeze(pack_marker_notes(of));
        if (!note.empty() && !store.add(revision, {}, reader, note, out.error)) return out;
    }
    out.done = store.finish(revision, options.most_bytes, out.error);
    out.bytes = store.bytes();
    return out;
}

std::optional<MapNote> noted_map(const db::MapNoteStore& store, const std::string& revision, uint32_t map) {
    std::string error;
    const auto bytes = store.note(revision, map, kNoteWithoutShapes, error);
    auto out = bytes ? unsqueezed_note(*bytes) : std::nullopt;
    if (!out) return out;
    if (const auto markers = store.note(revision, 0, kNoteWithoutShapes, error))
        if (const auto raw = core::unsqueeze(*markers, kMostUnpacked))
            if (const auto all = unpack_marker_notes(*raw)) {
                out->markers_known = true;
                for (const auto& [file, list] : *all)
                    if (file == map) out->markers = list;
            }
    return out;
}

} // namespace castlemist::world
