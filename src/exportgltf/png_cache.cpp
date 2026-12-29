/// @file
/// @brief PngCache, ExportPngs and parallel_for (castlemist/exportgltf/png_cache.h).

#include "castlemist/exportgltf/png_cache.h"

#include "internal.h"
#include "sha1.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <exception>
#include <system_error>
#include <thread>

namespace castlemist::exportgltf {

namespace {

bool has_pixels(int width, int height, const std::vector<uint8_t>& rgba) {
    return width > 0 && height > 0 && rgba.size() >= static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
}

/// What encoding a picture needs beside it: the filtered copy and the PNG.
size_t encode_cost(const std::vector<uint8_t>& rgba) { return rgba.size() * 2; }

PngBytes encoded_png(int width, int height, const std::vector<uint8_t>& rgba) {
    return std::make_shared<const std::vector<uint8_t>>(
        has_pixels(width, height, rgba) ? encode_png_bytes(width, height, 4, rgba.data()) : std::vector<uint8_t>{});
}

} // namespace

void parallel_for(size_t n, const std::function<void(size_t)>& fn, const std::function<size_t(size_t)>& bytes,
                  const std::atomic<bool>* cancel) {
    std::mutex mu;
    std::condition_variable cv;
    size_t next = 0, inUse = 0;
    std::exception_ptr error;
    auto work = [&] {
        for (;;) {
            size_t i = 0, cost = 0;
            {
                std::unique_lock<std::mutex> lk(mu);
                cv.wait(lk, [&] {
                    if (error || next >= n) return true;
                    cost = bytes ? bytes(next) : 0;
                    return inUse == 0 || inUse + cost <= kParallelBytes;
                });
                if (error || next >= n || (cancel && cancel->load())) return;
                i = next++;
                inUse += cost;
            }
            cv.notify_all();   // the next item may fit too, and at the end nobody waits
            std::exception_ptr failed;
            try {
                fn(i);
            } catch (...) {
                failed = std::current_exception();
            }
            {
                std::lock_guard<std::mutex> lk(mu);
                inUse -= cost;
                if (failed && !error) error = failed;
            }
            cv.notify_all();
        }
    };
    const size_t cores = std::max(2u, std::thread::hardware_concurrency()) - 1;
    std::vector<std::thread> threads;
    for (size_t t = 1; t < std::min(n, cores); ++t) {
        try {
            threads.emplace_back(work);
        } catch (const std::system_error&) {
            break;   // fewer threads do the same work
        }
    }
    work();
    for (std::thread& t : threads) t.join();
    if (error) std::rethrow_exception(error);
}

PngBytes PngCache::get(int width, int height, const std::vector<uint8_t>& rgba) {
    if (!has_pixels(width, height, rgba)) return std::make_shared<const std::vector<uint8_t>>();
    const std::string key = std::to_string(width) + "x" + std::to_string(height) + " " +
                            sha1_hex(rgba.data(), static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
    std::promise<PngBytes> mine;
    std::shared_future<PngBytes> png;
    bool first = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        auto [it, isNew] = byPixels_.try_emplace(key);
        if (isNew) it->second = mine.get_future().share();
        first = isNew;
        png = it->second;
    }
    if (first) {
        try {
            mine.set_value(encoded_png(width, height, rgba));
        } catch (...) {
            mine.set_exception(std::current_exception());
        }
    }
    return png.get();
}

size_t PngCache::encoded() const {
    std::lock_guard<std::mutex> lk(mu_);
    return byPixels_.size();
}

void ExportPngs::encode_textures(const std::vector<ModelTextureCPU>& from, const std::atomic<bool>* cancel) {
    textures.assign(from.size(), nullptr);
    parallel_for(
        from.size(),
        [&](size_t i) {
            const ModelTextureCPU& t = from[i];
            if (has_pixels(t.width, t.height, t.rgba)) textures[i] = cache.get(t.width, t.height, t.rgba);
        },
        [&](size_t i) { return encode_cost(from[i].rgba); }, cancel);
}

void encode_built_images(PngCache* cache, size_t first, size_t last, const std::function<size_t(size_t)>& bytes,
                         const std::function<void(size_t, std::vector<ImageJob>&)>& build,
                         const std::atomic<bool>* cancel) {
    auto encode = [&](ImageJob& j) {
        *j.out = cache ? cache->get(j.width, j.height, j.rgba) : encoded_png(j.width, j.height, j.rgba);
        std::vector<uint8_t>().swap(j.rgba);
    };
    if (!cache) {
        for (size_t i = first; i < last; ++i) {
            std::vector<ImageJob> jobs;
            build(i, jobs);
            for (ImageJob& j : jobs) encode(j);
        }
        return;
    }
    while (first < last && !(cancel && cancel->load())) {
        size_t end = first, held = 0;   // as many as fit, their pictures kept until encoded
        do held += bytes(end++);
        while (end < last && held + bytes(end) <= kParallelBytes);
        std::vector<std::vector<ImageJob>> built(end - first);
        parallel_for(built.size(), [&](size_t k) { build(first + k, built[k]); }, {}, cancel);
        std::vector<ImageJob*> jobs;
        for (auto& b : built)
            for (ImageJob& j : b) jobs.push_back(&j);
        // The big ones first: a long one started last would leave the other cores idle.
        std::stable_sort(jobs.begin(), jobs.end(),
                         [](const ImageJob* a, const ImageJob* b) { return a->rgba.size() > b->rgba.size(); });
        parallel_for(jobs.size(), [&](size_t k) { encode(*jobs[k]); },
                     [&](size_t k) { return encode_cost(jobs[k]->rgba); }, cancel);
        first = end;
    }
}

size_t maps_bytes(const ModelPreview& model, const ModelMaterialCPU& mat) {
    size_t biggest = 0;
    auto see = [&](int i) {
        if (i >= 0 && static_cast<size_t>(i) < model.textures.size())
            biggest = std::max(biggest, model.textures[static_cast<size_t>(i)].rgba.size());
    };
    see(mat.diffuseTex);
    see(mat.normalTex);
    for (const auto& ex : mat.extraTextures) see(ex.texIndex);
    return biggest * (4 + mat.extraTextures.size());
}

} // namespace castlemist::exportgltf
