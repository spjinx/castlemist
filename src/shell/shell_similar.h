/// @file
/// @brief The Inspect panel's "Similar models" (SimilarView in ui/viewer.slint): models that
///        are the same thing as the one on show, share meshes with it, or look like it.
///
/// UI thread. Nothing runs while the section is closed; the search and the pictures are
/// castlemist/ui/shell_similar.h's, on workers.

#pragma once

#include <cstdint>
#include <memory>

namespace castlemist::shell {

class App;

class SimilarPanel {
public:
    explicit SimilarPanel(App& app);
    ~SimilarPanel();
    /// Ten times a second while a model is on show; pushes only what changed.
    void refresh();
    /// The window went to a screen of another scale: the pictures are made again.
    void rescaled();
    /// Opens @p base when it is not on show, then the section, and scrolls to it.
    void show(uint32_t base);
    /// An index update started or ended.
    void index_build_changed();
    /// An entry starts to load; 0: a loose file is on show, or nothing.
    void entry_opened(uint32_t base);

private:
    struct Impl;
    std::unique_ptr<Impl> i_;
};

} // namespace castlemist::shell
