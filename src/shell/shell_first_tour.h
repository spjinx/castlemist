/// @file
/// @brief The short tour for new users (ui/first_tour.slint) over
///        castlemist/ui/shell_first_tour.h.

#pragma once

#include <memory>

namespace castlemist::shell {

class App;

/// UI thread. Made before the classic window starts: a first start is one without any saved
/// setting, and the start may save some.
class FirstTourPanel {
public:
    explicit FirstTourPanel(App& app);
    ~FirstTourPanel();
    /// From App::pulse(): brings the offer or takes it away, and keeps the words right when
    /// a file was opened or closed.
    void tick();
    /// Help > Short tour.
    void start();
    bool running() const;
    /// A key that went to the classic view while the tour runs. True: the tour took it.
    bool key(unsigned vk);

private:
    struct Impl;
    std::unique_ptr<Impl> i_;
};

} // namespace castlemist::shell
