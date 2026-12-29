#pragma once
#ifdef _WIN32
#include <windows.h>
#endif

inline void initConsole() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
}