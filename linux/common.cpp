#include "common.h"
#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

bool g_debug = false;

std::string XdgDir(const char *var, const char *homeFallback)
{
    const char *v = getenv(var);
    if (v && *v) return std::string(v) + "/lcdstats";
    const char *home = getenv("HOME");
    return std::string(home && *home ? home : "/tmp") + "/" + homeFallback + "/lcdstats";
}

void MakeDirs(const std::string &path)
{
    for (size_t p = path.find('/', 1);; p = path.find('/', p + 1)) {
        mkdir(path.substr(0, p).c_str(), 0755);
        if (p == std::string::npos) break;
    }
}

void Log(const char *level, const char *fmt, ...)
{
    std::string dir = XdgDir("XDG_STATE_HOME", ".local/state");
    MakeDirs(dir);
    FILE *f = fopen((dir + "/stats.log").c_str(), "ae");
    if (!f) return;
    timeval tv;
    gettimeofday(&tv, nullptr);
    tm t;
    localtime_r(&tv.tv_sec, &t);
    char when[32];
    strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", &t);
    fprintf(f, "%s,%03d %s stats: ", when, int(tv.tv_usec / 1000), level);
    va_list args;
    va_start(args, fmt);
    vfprintf(f, fmt, args);
    va_end(args);
    fputc('\n', f);
    fclose(f);
}

std::string Sys(const std::string &path)
{
    static const char *root = getenv("LCDSTATS_SYSROOT");
    return root ? root + path : path;
}

std::string ReadFile(const std::string &path)
{
    std::string out;
    FILE *f = fopen(path.c_str(), "re");
    if (!f) return out;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && out.size() < (1u << 20)) out.append(buf, n);
    fclose(f);
    return out;
}

bool ReadNumber(const std::string &path, double &out)
{
    std::string s = ReadFile(path);
    char *end = nullptr;
    double v = strtod(s.c_str(), &end);
    if (end == s.c_str()) return false;
    out = v;
    return true;
}

std::vector<std::string> ListDir(const std::string &path)
{
    std::vector<std::string> names;
    if (DIR *d = opendir(path.c_str())) {
        while (dirent *e = readdir(d))
            if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) names.push_back(e->d_name);
        closedir(d);
    }
    std::sort(names.begin(), names.end());
    return names;
}

std::string Trim(const std::string &s)
{
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(std::string(" \t\r\n\0", 5));
    return a == std::string::npos || b == std::string::npos || b < a ? "" : s.substr(a, b - a + 1);
}

std::vector<std::string> Split(const std::string &s, char sep)
{
    std::vector<std::string> parts;
    size_t a = 0;
    for (size_t b; (b = s.find(sep, a)) != std::string::npos; a = b + 1) parts.push_back(s.substr(a, b - a));
    parts.push_back(s.substr(a));
    return parts;
}

std::string BaseName(const std::string &path)
{
    size_t p = path.find_last_of('/');
    return p == std::string::npos ? path : path.substr(p + 1);
}

bool InPath(const char *program)
{
    const char *path = getenv("PATH");
    for (const std::string &dir : Split(path ? path : "/usr/bin:/bin", ':'))
        if (!dir.empty() && access((dir + "/" + program).c_str(), X_OK) == 0) return true;
    return false;
}

bool Capture(const std::vector<std::string> &argv, std::string &out, int timeoutSeconds)
{
    out.clear();
    std::vector<char *> args;
    for (const std::string &a : argv) args.push_back(const_cast<char *>(a.c_str()));
    args.push_back(nullptr);
    int fd[2];
    if (pipe2(fd, O_CLOEXEC)) return false;
    pid_t pid = fork();
    if (pid == 0) {
        dup2(fd[1], 1);
        int null = open("/dev/null", O_WRONLY);
        if (null >= 0) dup2(null, 2);
        execvp(args[0], args.data());
        _exit(127);
    }
    close(fd[1]);
    if (pid < 0) {
        close(fd[0]);
        return false;
    }
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeoutSeconds);
    bool timedOut = false;
    for (;;) {
        auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        pollfd p = {fd[0], POLLIN, 0};
        if (left.count() <= 0 || poll(&p, 1, int(left.count())) == 0) {
            timedOut = true;
            kill(pid, SIGKILL);
            break;
        }
        char buf[4096];
        ssize_t n = read(fd[0], buf, sizeof(buf));
        if (n <= 0) break;
        out.append(buf, size_t(n));
    }
    close(fd[0]);
    int status = 0;
    if (waitpid(pid, &status, 0) != pid) return false;
    return !timedOut && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}
