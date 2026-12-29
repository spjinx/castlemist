/// @file
/// @brief The shell's search for similar models and their pictures (castlemist/ui/shell_similar.h).

#include "castlemist/ui/shell_similar.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/ui/shell_catalog.h"

#include "detail/app_state.h"
#include "detail/map_window_loader.h"

#include <mutex>
#include <thread>
#include <utility>

namespace castlemist::ui::shell {

struct SimilarSearch::State {
    std::mutex m;
    uint32_t wanted = 0;    ///< 0: nothing waits
    uint64_t asked = 0;     ///< counts ask(); an answer to an older one is dropped
    bool running = false;
    bool stop = false;
    std::optional<SimilarFound> done;
};

SimilarSearch::~SimilarSearch() {
    if (!s_) return;
    const std::lock_guard<std::mutex> lock(s_->m);
    s_->stop = true;
}

void SimilarSearch::ask(uint32_t base_id) {
    if (!s_) s_ = std::make_shared<State>();
    const std::lock_guard<std::mutex> lock(s_->m);
    s_->wanted = base_id;
    s_->done.reset();
    ++s_->asked;
    if (s_->running || !base_id) return;
    s_->running = true;
    std::thread([s = s_] {
        MapWinLiveThread live;   // the application's shutdown waits for it
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        std::unique_lock<std::mutex> lock(s->m);
        while (!s->stop && s->wanted) {
            SimilarFound f;
            f.base_id = std::exchange(s->wanted, 0);
            const uint64_t asked = s->asked;
            lock.unlock();
            try {
                f.answer = castlemist::extract::similar_models(f.base_id);
            } catch (...) {
                f.answer = {};
                f.answer.state = castlemist::extract::SimilarAnswer::Failed;
                f.answer.why = "The search did not work. Close this list and open it again.";
            }
            lock.lock();
            if (asked == s->asked) s->done = std::move(f);
        }
        s->running = false;
    }).detach();
}

std::optional<SimilarFound> SimilarSearch::take() {
    if (!s_) return std::nullopt;
    const std::lock_guard<std::mutex> lock(s_->m);
    return std::exchange(s_->done, std::nullopt);
}

bool SimilarJump::ask(uint32_t base, uint32_t selected) {
    to_ = base;
    opening_ = base != selected;
    return opening_;
}

void SimilarJump::entry_opened(uint32_t base) {
    if (base && base == to_) opening_ = false;
    else if (!base || !opening_) to_ = 0;
}

bool SimilarJump::arrived(uint32_t base) {
    if (!to_ || opening_ || base != to_) return false;
    to_ = 0;
    return true;
}

std::unique_ptr<MapPropPictures> similar_pictures(int size) {
    if (!g_app || g_app->data_gw2.file_info.file_path.empty()) return nullptr;
    // Its own copy of the archive's tables: the window's may be swapped while it draws.
    struct Own {
        std::string path;
        Gw2Dat dat;
        bool read = false;
    };
    auto own = std::make_shared<Own>();
    own->path = g_app->data_gw2.file_info.file_path;
    return std::make_unique<MapPropPictures>([own, size](const MapPropWant& w) {
        if (!own->read) {
            load_dat_file(own->dat, own->path);
            own->read = true;
        }
        return make_map_prop_picture(own->dat, w, size);
    });
}

std::string similar_title(const castlemist::extract::SimilarAnswer& a) {
    if (a.state != castlemist::extract::SimilarAnswer::Ready) return a.why;
    // Thousands can share a skeleton: they are not counted as alike.
    const size_t rig = a.found[static_cast<size_t>(castlemist::extract::SimilarKind::SameSkeleton)];
    const size_t like = a.total - rig;
    std::string s = !like ? std::string("No other model looks like this one.")
                          : format_count(like) + (like == 1 ? " similar model." : " similar models.");
    if (rig) s += " " + format_count(rig) + (like ? " more" : "") + (rig == 1 ? " has" : " have") + " the same skeleton.";
    if (a.total > a.models.size()) s += " The closest " + format_count(a.models.size()) + " are listed.";
    return s;
}

} // namespace castlemist::ui::shell
