/// @file
/// @brief end_process: the end of a program that may still have threads running.
/// @ingroup core
#pragma once

#include <windows.h>

#include <cstdio>
#include <cstdlib>

namespace castlemist::core {

/// @brief Ends this process with @p code once what was printed is written.
///
/// The last step of main(), for a program whose helper threads are not joined. Neither return nor ExitProcess will do:
/// Windows stops the other threads wherever they are, and then the DLLs still destroy their globals. A thread that was
/// stopped while it held a lock of the thread library leaves one of them waiting for good, and the program stays in the
/// task manager after its window has closed. Nothing may be left to do in a global's destructor or atexit.
[[noreturn]] inline void end_process(int code) {
    std::fflush(nullptr);
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(code));
    std::abort();   // not reached
}

} // namespace castlemist::core
