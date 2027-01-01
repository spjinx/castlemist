#pragma once

#include <windows.h>
#include <string>

namespace castlemist::shell {
void open_problem_window(HWND owner, bool gpu, unsigned scale);
void close_problem_window();
int problem_tour(const std::string& dir);
} // namespace castlemist::shell
