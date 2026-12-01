/*
 * Stats.exe - hosts Python in-process and runs stats.pyw from the same
 * folder. LCD Manager records the connecting process's exe as the applet, so
 * this gives it something it can list and autostart (pythonw.exe can't be).
 *
 * Settings come from Stats.ini next to the exe, or failing that
 * %APPDATA%\Stats\Stats.ini (so the exe can be copied anywhere,
 * e.g. into LCD Manager's Applets folder):
 *     [python]
 *     home=C:\path\to\python
 *     script=C:\path\to\Stats\stats.pyw   (default: next to the exe)
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include "defaults.h"   /* DEFAULT_HOME / DEFAULT_SCRIPT, written by build.cmd */

typedef int (*Py_MainFn)(int, wchar_t **);

static void fail(const wchar_t *msg)
{
    MessageBoxW(NULL, msg, L"Stats", MB_ICONERROR);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, PWSTR cmdLine, int show)
{
    wchar_t dir[MAX_PATH], ini[MAX_PATH], script[MAX_PATH], home[MAX_PATH];
    wchar_t dll[MAX_PATH], path[32768], msg[1024], *slash;
    wchar_t **argv, **pyargv;
    int argc, i, rc;
    HMODULE py = NULL;
    Py_MainFn Py_Main;
    WIN32_FIND_DATAW fd;
    HANDLE h;
    (void)hInst; (void)hPrev; (void)cmdLine; (void)show;

    GetModuleFileNameW(NULL, dir, MAX_PATH);
    slash = wcsrchr(dir, L'\\');
    if (slash) slash[1] = 0;
    swprintf(ini, MAX_PATH, L"%sStats.ini", dir);
    if (GetFileAttributesW(ini) == INVALID_FILE_ATTRIBUTES) {
        wchar_t appdata[MAX_PATH];
        if (GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH))
            swprintf(ini, MAX_PATH, L"%s\\Stats\\Stats.ini", appdata);
    }
    swprintf(script, MAX_PATH, L"%sstats.pyw", dir);
    if (GetFileAttributesW(script) == INVALID_FILE_ATTRIBUTES)
        wcsncpy(script, DEFAULT_SCRIPT, MAX_PATH - 1);   /* build-time location of stats.pyw */
    GetPrivateProfileStringW(L"python", L"script", script, script, MAX_PATH, ini);

    home[0] = 0;
    GetPrivateProfileStringW(L"python", L"home", L"", home, MAX_PATH, ini);

    /* Portable bundle: <exe dir>\LCDStats\ (or the exe's own folder) holding stats.pyw and a
       python\ runtime. If present it wins over the ini, so the exe needs nothing else installed. */
    {
        wchar_t root[MAX_PATH], probe[MAX_PATH];
        const wchar_t *roots[2] = { L"%sLCDStats\\", L"%s" };
        int r;
        for (r = 0; r < 2; r++) {
            swprintf(root, MAX_PATH, roots[r], dir);
            swprintf(probe, MAX_PATH, L"%spython\\python3.dll", root);
            if (GetFileAttributesW(probe) == INVALID_FILE_ATTRIBUTES) continue;
            swprintf(probe, MAX_PATH, L"%sstats.pyw", root);
            if (GetFileAttributesW(probe) == INVALID_FILE_ATTRIBUTES) continue;
            swprintf(script, MAX_PATH, L"%sstats.pyw", root);
            swprintf(home, MAX_PATH, L"%spython", root);
            break;
        }
    }
    if (!home[0]) {
        DWORD err = GetLastError();
        if (GetFileAttributesW(DEFAULT_HOME L"\\python.exe") != INVALID_FILE_ATTRIBUTES) {
            wcsncpy(home, DEFAULT_HOME, MAX_PATH - 1);   /* ini unreadable: use build-time Python */
        } else {
            swprintf(msg, 1024, L"Missing [python] home= in\n%s\n(ini attributes 0x%08lX, error %lu)\n\nRun install.cmd.",
                     ini, GetFileAttributesW(ini), err);
            fail(msg);
            return 1;
        }
    }
    if (GetFileAttributesW(script) == INVALID_FILE_ATTRIBUTES) {
        swprintf(msg, 1024, L"Cannot find\n%s\n\nSet [python] script= in\n%s", script, ini);
        fail(msg);
        return 1;
    }

    /* Find python3XX.dll in the home folder. */
    swprintf(dll, MAX_PATH, L"%s\\python3*.dll", home);
    h = FindFirstFileW(dll, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (_wcsicmp(fd.cFileName, L"python3.dll") != 0) {
                swprintf(dll, MAX_PATH, L"%s\\%s", home, fd.cFileName);
                break;
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }

    /* Let Python find its stdlib and the DLLs a conda/regular install needs. */
    SetEnvironmentVariableW(L"PYTHONHOME", home);
    rc = GetEnvironmentVariableW(L"PATH", path, 32768);
    swprintf(msg, 1024, L"%s;%s\\Library\\bin;%s\\DLLs;%s\\Scripts;", home, home, home, home);
    {
        static wchar_t newpath[32768 + 1024];
        swprintf(newpath, 32768 + 1024, L"%s%s", msg, rc ? path : L"");
        SetEnvironmentVariableW(L"PATH", newpath);
    }

    py = LoadLibraryExW(dll, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    Py_Main = py ? (Py_MainFn)GetProcAddress(py, "Py_Main") : NULL;
    if (!Py_Main) {
        swprintf(msg, 1024, L"Cannot load Python from\n%s", home);
        fail(msg);
        return 1;
    }

    /* argv: Stats.exe stats.pyw [extra args...] */
    argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    pyargv = (wchar_t **)LocalAlloc(LPTR, sizeof(wchar_t *) * (argc + 2));
    pyargv[0] = argv[0];
    pyargv[1] = script;
    for (i = 1; i < argc; i++)
        pyargv[i + 1] = argv[i];
    return Py_Main(argc + 1, pyargv);
}
