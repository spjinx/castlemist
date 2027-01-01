/// @file
/// @brief The Inspect panel's Variants (VariantsView in ui/variants.slint).
///
/// UI thread. What it knows is castlemist/ui/shell_variants.h's.

#pragma once

#include "castlemist/ui/shell_variants.h"


namespace castlemist::shell {

class App;

class VariantsPanel {
public:
    explicit VariantsPanel(App& app);
    /// Ten times a second while the pane shows a model.
    void refresh();
    const castlemist::ui::shell::VariantFollower& looks() const { return looks_; }
    void pick(int row);

private:
    void fill();

    App& app_;
    castlemist::ui::shell::VariantFollower looks_;
    bool all_ = false;                          ///< every row, however many
};

} // namespace castlemist::shell
