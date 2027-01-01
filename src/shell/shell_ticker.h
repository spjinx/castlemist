/// @file
/// @brief A FrameTicker for the shell: the tick comes from Slint's event loop.
#pragma once

#include "castlemist/ui/frame_pacer.h"

#include <slint.h>

#include <functional>
#include <memory>

namespace castlemist::shell {

/// Calls @p tick once per refresh of the screen a window is on (castlemist/ui/frame_pacer.h),
/// as a slint::Timer would: never from inside a dialog that a Slint callback has open.
class ShellTicker {
public:
    explicit ShellTicker(std::function<void()> tick)
        : tick_(std::make_shared<std::function<void()>>(std::move(tick))), ticker_([this] {
              if (asked_) return;
              asked_ = true;
              slint::invoke_from_event_loop([this, alive = std::weak_ptr<std::function<void()>>(tick_)] {
                  const auto run = alive.lock();
                  if (!run) return;
                  asked_ = false;
                  if (ticker_.running()) (*run)();
              });
          }) {}
    void run(HWND window) { ticker_.run(window); }
    void stop() { ticker_.stop(); }
    bool running() const { return ticker_.running(); }

private:
    std::shared_ptr<std::function<void()>> tick_;
    bool asked_ = false;
    castlemist::ui::FrameTicker ticker_;
};

} // namespace castlemist::shell
