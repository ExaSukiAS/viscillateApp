#pragma once

#include <cstdio>
#include <iostream>

#define DEBUG_MODE true

template <typename... Args>
int debug_printf(const char* format, Args... args) {
#if DEBUG_MODE
    return std::printf(format, args...);
#else
    (void)format;
    return 0;
#endif
}

struct DebugCout {
    template <typename T>
    DebugCout& operator<<(const T& value) {
#if DEBUG_MODE
        std::cout << value;
#else
        (void)value;
#endif
        return *this;
    }

    // Needed for stream manipulators like std::endl and std::flush
    DebugCout& operator<<(std::ostream& (*manip)(std::ostream&)) {
#if DEBUG_MODE
        std::cout << manip;
#else
        (void)manip;
#endif
        return *this;
    }
};

static DebugCout debug_cout;