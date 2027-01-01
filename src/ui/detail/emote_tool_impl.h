/// @file
/// @brief What EmoteTool (castlemist/ui/shell_emotes.h) keeps to itself.
/// @warning Not a public header -- internal to `src/ui/`.
#pragma once

#include "castlemist/ui/shell_emotes.h"

#include "detail/tool_worker.h"

#include <atomic>
#include <memory>
#include <unordered_map>
#include <vector>

namespace castlemist::ui::shell {

struct EmoteTool::Impl {
    std::shared_ptr<std::atomic<bool>> halt = std::make_shared<std::atomic<bool>>(false);   ///< of the reading under way
    std::unordered_map<uint32_t, std::vector<uint32_t>> by_model;   ///< the creatures with a model
    ToolWorker worker;
    ~Impl() { *halt = true; }
};

} // namespace castlemist::ui::shell
