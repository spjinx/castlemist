/// @file
/// @brief The Inspect panel's "On these maps": the maps the model on show stands on, from the index
///        (castlemist/ui/shell_prop_finder.h).

#pragma once

#include <memory>

namespace castlemist::shell {

class App;

class ModelMapsPanel {
public:
    explicit ModelMapsPanel(App& app);
    ~ModelMapsPanel();
    /// Ten times a second while a model is on show; pushes only what changed.
    void refresh();

private:
    struct Impl;
    std::unique_ptr<Impl> i_;
};

} // namespace castlemist::shell
