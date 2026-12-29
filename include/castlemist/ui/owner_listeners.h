/// @file
/// @brief Who a window tells when something changed: one callback for each window that asked.
/// @ingroup ui

#pragma once

#include <windows.h>

#include <functional>
#include <utility>
#include <vector>

namespace castlemist::ui {

class OwnerListeners {
public:
    /// @p owner is told through @p tell from now on, in place of what it gave before.
    void set(HWND owner, std::function<void()> tell) {
        for (auto& [who, old] : list_)
            if (who == owner) return void(old = std::move(tell));
        list_.emplace_back(owner, std::move(tell));
    }
    /// Tells everyone; one that asks again meanwhile is heard from the next time on.
    void tell() const {
        const auto now = list_;
        for (const auto& [who, fn] : now)
            if (fn) fn();
    }
    void clear() { list_.clear(); }

private:
    std::vector<std::pair<HWND, std::function<void()>>> list_;
};

} // namespace castlemist::ui
