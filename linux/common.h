// Shared helpers: logging, files, running programs.
#pragma once
#include <string>
#include <vector>

extern bool g_debug;
void Log(const char *level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

std::string XdgDir(const char *var, const char *homeFallback);   // $var/lcdstats or ~/<fallback>/lcdstats
void MakeDirs(const std::string &path);
std::string Sys(const std::string &path);                        // honours $LCDSTATS_SYSROOT (for testing)
std::string ReadFile(const std::string &path);                   // "" if unreadable
bool ReadNumber(const std::string &path, double &out);
std::vector<std::string> ListDir(const std::string &path);       // sorted names, no . or ..
std::string Trim(const std::string &s);
std::vector<std::string> Split(const std::string &s, char sep);
std::string BaseName(const std::string &path);
bool InPath(const char *program);
// Runs argv[0] (found in $PATH), returns its standard output; false on failure or timeout.
bool Capture(const std::vector<std::string> &argv, std::string &out, int timeoutSeconds);
