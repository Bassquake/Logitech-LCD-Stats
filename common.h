// Shared bits: Windows headers, logging.
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <string>
#include <vector>

extern bool g_debug;
std::wstring EnvDir(const wchar_t *var);          // %var%\Stats  (not created)
void Log(const char *level, const char *fmt, ...);  // appends to %LOCALAPPDATA%\Stats\stats.log
