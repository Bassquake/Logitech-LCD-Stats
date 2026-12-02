// Stats - PC stats applet for the 320x240 LCD (SpacePilot Pro / G19) via Logitech GamePanel LCD Manager.
//
//   LCDStats.exe                      run the applet
//   LCDStats.exe --configure          the Configure dialog
//   LCDStats.exe --debug              also log button presses
//   LCDStats.exe --preview out.png [0-4|settings|picker] [chart]    draw a screen without an LCD
//
// Log: %LOCALAPPDATA%\Stats\stats.log
#include "common.h"
#include "settings.h"
#include "stats.h"
#include "ui.h"
#include "lglcd.h"
#include <shellapi.h>
#include <cstdarg>
#include <cstdio>

bool g_debug = false;

std::wstring EnvDir(const wchar_t *var)
{
    wchar_t buf[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(var, buf, MAX_PATH);
    return (n && n < MAX_PATH ? std::wstring(buf) : std::wstring(L".")) + L"\\Stats";
}

void Log(const char *level, const char *fmt, ...)
{
    std::wstring dir = EnvDir(L"LOCALAPPDATA");
    CreateDirectoryW(dir.c_str(), nullptr);
    FILE *f = _wfsopen((dir + L"\\stats.log").c_str(), L"a", _SH_DENYNO);
    if (!f) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d,%03d %s stats: ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
            t.wSecond, t.wMilliseconds, level);
    va_list args;
    va_start(args, fmt);
    vfprintf(f, fmt, args);
    va_end(args);
    fputc('\n', f);
    fclose(f);
}

// ---- Logitech LCD SDK (linked in statically)
namespace lcd {

int connection = LGLCD_INVALID_CONNECTION;
int device = LGLCD_INVALID_DEVICE;
volatile LONG buttons, notification, configure;

DWORD WINAPI OnButtons(int, DWORD value, const PVOID)
{
    InterlockedExchange(&buttons, LONG(value));
    return 0;
}

DWORD WINAPI OnNotify(int, const PVOID, DWORD code, DWORD, DWORD, DWORD, DWORD)
{
    InterlockedExchange(&notification, LONG(code));
    return 0;
}

DWORD WINAPI OnConfigure(int, const PVOID)
{
    InterlockedExchange(&configure, 1);
    return 0;
}

void Close()
{
    if (device != LGLCD_INVALID_DEVICE) lgLcdClose(device);
    if (connection != LGLCD_INVALID_CONNECTION) lgLcdDisconnect(connection);
    device = LGLCD_INVALID_DEVICE;
    connection = LGLCD_INVALID_CONNECTION;
    lgLcdDeInit();
}

// Register with LCD Manager, waiting for it if it isn't running (yet).
void Connect()
{
    for (bool logged = false;;) {
        DWORD rc = lgLcdInit();
        if (rc == ERROR_SUCCESS || rc == ERROR_ALREADY_INITIALIZED) {
            lgLcdConnectContextExW ctx = {};
            ctx.appFriendlyName = L"Stats";
            ctx.isPersistent = TRUE;       // stay listed in LCD Manager when not running
            ctx.isAutostartable = TRUE;
            ctx.connection = LGLCD_INVALID_CONNECTION;
            ctx.dwAppletCapabilitiesSupported = LGLCD_APPLET_CAP_QVGA;
            ctx.onNotify.notificationCallback = OnNotify;
            ctx.onConfigure.configCallback = OnConfigure;   // enables the Configure button
            rc = lgLcdConnectExW(&ctx);
            if (rc == ERROR_SUCCESS) {
                connection = ctx.connection;
                return;
            }
        }
        if (!logged) Log("INFO", "lgLcdConnectEx failed (%lu), LCD Manager not running? retrying", rc);
        logged = true;
        Close();
        Sleep(3000);
    }
}

bool Open()   // fails while no colour LCD is attached
{
    if (device != LGLCD_INVALID_DEVICE) return true;
    lgLcdOpenByTypeContext ctx = {};
    ctx.connection = connection;
    ctx.deviceType = LGLCD_DEVICE_QVGA;
    ctx.onSoftbuttonsChanged.softbuttonsChangedCallback = OnButtons;
    ctx.device = LGLCD_INVALID_DEVICE;
    if (lgLcdOpenByType(&ctx) != ERROR_SUCCESS) return false;
    device = ctx.device;
    return true;
}

bool Show(const BYTE *bgra)
{
    static lgLcdBitmap bmp;
    if (!Open()) return false;
    bmp.hdr.Format = LGLCD_BMP_FORMAT_QVGAx32;
    memcpy(bmp.bmp_qvga32.pixels, bgra, sizeof(bmp.bmp_qvga32.pixels));
    DWORD rc = lgLcdUpdateBitmap(device, &bmp.hdr, LGLCD_ASYNC_UPDATE(LGLCD_PRIORITY_NORMAL));
    if (rc == ERROR_DEVICE_NOT_CONNECTED) {
        lgLcdClose(device);
        device = LGLCD_INVALID_DEVICE;
    }
    return rc == ERROR_SUCCESS;
}

}  // namespace lcd

static void OpenConfigure()   // in its own process, so the LCD keeps updating
{
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(exe) + L"\" --configure";
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(exe, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        Log("ERROR", "could not open the configure dialog (%lu)", GetLastError());
        return;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

static int Preview(const std::vector<std::wstring> &args)   // args: out.png [page] [chart]
{
    Stats stats;
    Ui ui(stats);
    ui.chart = LoadChart();
    if (args.size() > 2) {
        std::string key;
        for (wchar_t c : args[2]) key += static_cast<char>(c);
        if (ChartFromKey(key) >= 0) ui.chart = ChartFromKey(key);
    }
    for (int i = 0; i < 7; i++) {
        stats.Sample();
        Sleep(500);
    }
    std::wstring page = args.size() > 1 ? args[1] : L"0";
    if (page == L"settings" || page == L"picker") ui.ShowList(page == L"picker");
    else ui.ShowMain(_wtoi(page.c_str()));
    return ui.SavePng(args[0].c_str()) ? 0 : 1;
}

static void Run()
{
    Stats stats;
    Ui ui(stats);
    ui.chart = LoadChart();
    stats.Sample();
    lcd::Connect();
    Log("INFO", "started");

    DWORD held = 0;
    unsigned long long seenConfig = ConfigStamp(), nextTick = GetTickCount64() + 1000;
    bool shown = false;
    for (;;) {
        LONG note = InterlockedExchange(&lcd::notification, 0);
        if (note == LGLCD_NOTIFICATION_TERMINATE_APPLET) {
            Log("INFO", "LCD Manager asked us to quit");
            break;
        }
        if (note == LGLCD_NOTIFICATION_CLOSE_CONNECTION) {
            Log("INFO", "connection closed, reconnecting");
            lcd::Close();
            Sleep(2000);   // give a restarting LCDMon time to come up
            lcd::Connect();
            shown = false;
            continue;
        }
        if (InterlockedExchange(&lcd::configure, 0)) OpenConfigure();
        if (ConfigStamp() != seenConfig) {   // saved by the Configure dialog
            seenConfig = ConfigStamp();
            ui.chart = LoadChart();
            ui.ShowMain(0);
            ui.dirty = true;
            Log("INFO", "config reloaded");
        }
        DWORD now = DWORD(lcd::buttons), pressed = now & ~held;
        held = now;
        for (DWORD bit = LGLCDBUTTON_LEFT; bit <= LGLCDBUTTON_MENU; bit <<= 1)
            if (pressed & bit) {
                if (g_debug) Log("DEBUG", "button 0x%04lx", bit);
                ui.Key(bit);
            }
        if (GetTickCount64() >= nextTick) {
            nextTick += 1000;
            if (nextTick < GetTickCount64()) nextTick = GetTickCount64() + 1000;
            stats.Sample();
            ui.dirty = true;
        }
        if (ui.dirty || !shown) {
            shown = lcd::Open() && lcd::Show(ui.Render());
            if (shown) ui.dirty = false;
        }
        Sleep(50);
    }
    lcd::Close();
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int)
{
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::wstring> args(argv + 1, argv + argc);
    LocalFree(argv);
    for (size_t i = 0; i < args.size(); i++) {
        if (args[i] == L"--debug") g_debug = true;
        if (args[i] == L"--configure") {
            ShowConfigureDialog(inst);
            return 0;
        }
        if (args[i] == L"--preview" && i + 1 < args.size())
            return Preview(std::vector<std::wstring>(args.begin() + i + 1, args.end()));
    }
    // only one copy of the applet at a time
    CreateMutexW(nullptr, FALSE, L"Stats_SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    Run();
    return 0;
}
