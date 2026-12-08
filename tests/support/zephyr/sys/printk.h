#pragma once

#include <cstdarg>
#include <cstdio>
#include <string>

namespace test_support {
inline std::string consoleLog;
}

inline void printk(const char *format, ...)
{
    char line[256];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    test_support::consoleLog += line;
}
