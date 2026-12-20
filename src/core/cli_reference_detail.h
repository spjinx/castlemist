/// @file
/// @brief The data behind castlemist/core/cli_reference.h, built once.

#pragma once

#include "castlemist/core/cli_reference.h"

#include <vector>

namespace castlemist::cli::detail {

/// cli_reference_commands.cpp
std::vector<Command> build_commands();
std::vector<const char*> build_groups();

/// cli_reference_env.cpp
std::vector<EnvHook> build_env_hooks();
std::vector<const char*> build_hook_areas();

} // namespace castlemist::cli::detail
