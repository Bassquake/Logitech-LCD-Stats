// Stats - PC stats applet for the SpacePilot Pro's 320x240 LCD on Linux, shown through the LCD Manager of
// 3DxLinux (3dxlinux-lcdmgr).
//
//   lcdstats                     run the applet
//   lcdstats --configure         the Configure dialog (needs kdialog or zenity)
//   lcdstats --set-chart KEY     3d copy video encode decode mem temp
//   lcdstats --debug             also log button presses
//   lcdstats --preview out.png [0-4|settings|picker] [chart]    draw a screen without an LCD
//   lcdstats --version
//
// Log: ~/.local/state/lcdstats/stats.log
#include "3dxlinuxlcd.h"
#include "common.h"
#include "settings.h"
#include "stats.h"
#include "ui.h"
#include "../cpp/version.h"
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <thread>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t g_quit;
static void OnSignal(int) { g_quit = 1; }

static double Now()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static void SleepMs(int ms)
{
    timespec t = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&t, nullptr);
}

// ---- LCD Manager connection (the lglcd API; callbacks arrive on the library's thread)
namespace lcd {

int connection = LGLCD_INVALID_CONNECTION;
int device = LGLCD_INVALID_DEVICE;
std::atomic<uint32_t> buttons{0}, presses{0};
std::atomic<int> closed{0}, terminate{0}, configure{0};

DWORD OnButtons(int, DWORD value, const PVOID)
{
    uint32_t before = buttons.exchange(value);
    presses.fetch_or(value & ~before);        // short presses are not lost between polls
    return 0;
}

DWORD OnNotify(int, const PVOID, DWORD code, DWORD, DWORD, DWORD, DWORD)
{
    if (code == LGLCD_NOTIFICATION_CLOSE_CONNECTION) closed = 1;
    if (code == LGLCD_NOTIFICATION_TERMINATE_APPLET) terminate = 1;
    return 0;
}

DWORD OnConfigure(int, const PVOID)
{
    configure = 1;
    return 0;
}

void Close()
{
    lgLcdDeInit();      // closes the device and the connection
    device = LGLCD_INVALID_DEVICE;
    connection = LGLCD_INVALID_CONNECTION;
}

// A small bar-graph icon for the LCD's program list.
void SendIcon()
{
    static BYTE icon[32 * 32 * 4];
    const struct { int height; BYTE r, g, b; } bars[] = {
        {11, 80, 200, 120}, {19, 80, 170, 255}, {14, 255, 190, 60}, {24, 255, 100, 100}};
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
            BYTE *p = &icon[(y * 32 + x) * 4];
            p[0] = 20, p[1] = 28, p[2] = 48, p[3] = 255;
            int i = (x - 4) / 6;
            if (x >= 4 && i < 4 && (x - 4) % 6 < 5 && y < 28 && y >= 28 - bars[i].height)
                p[0] = bars[i].r, p[1] = bars[i].g, p[2] = bars[i].b;
        }
    tdxLcdSetIcon(connection, 32, 32, icon);
}

// Register with the LCD Manager, waiting for it if it isn't running (yet).
bool Connect()
{
    for (bool logged = false; !g_quit;) {
        lgLcdInit();
        lgLcdConnectContextEx ctx = {};
        ctx.appFriendlyName = "Stats";
        ctx.isPersistent = 1;           // stay listed in the LCD Manager when not running
        ctx.isAutostartable = 1;
        ctx.connection = LGLCD_INVALID_CONNECTION;
        ctx.dwAppletCapabilitiesSupported = LGLCD_APPLET_CAP_QVGA;
        ctx.onNotify.notificationCallback = OnNotify;
        ctx.onConfigure.configCallback = OnConfigure;   // enables Configure...
        closed = 0;
        DWORD rc = lgLcdConnectEx(&ctx);
        if (rc == 0) {
            connection = ctx.connection;
            SendIcon();
            return true;
        }
        if (!logged) Log("INFO", "cannot connect (%u), is 3dxlinux-lcdmgr running? retrying", unsigned(rc));
        logged = true;
        Close();
        for (int i = 0; i < 30 && !g_quit; i++) SleepMs(100);
    }
    return false;
}

bool Open()
{
    if (device != LGLCD_INVALID_DEVICE) return true;
    lgLcdOpenByTypeContext ctx = {};
    ctx.connection = connection;
    ctx.deviceType = LGLCD_DEVICE_QVGA;
    ctx.onSoftbuttonsChanged.softbuttonsChangedCallback = OnButtons;
    ctx.device = LGLCD_INVALID_DEVICE;
    if (lgLcdOpenByType(&ctx) != 0) return false;
    device = ctx.device;
    return true;
}

bool Show(const uint8_t *bgra)
{
    static lgLcdBitmap bmp;
    if (!Open()) return false;
    bmp.hdr.Format = LGLCD_BMP_FORMAT_QVGAx32;
    memcpy(bmp.bmp_qvga32.pixels, bgra, sizeof(bmp.bmp_qvga32.pixels));
    DWORD rc = lgLcdUpdateBitmap(device, &bmp.hdr, LGLCD_ASYNC_UPDATE(LGLCD_PRIORITY_NORMAL));
    if (rc == 1167 /* ERROR_DEVICE_NOT_CONNECTED */) {
        lgLcdClose(device);
        device = LGLCD_INVALID_DEVICE;
    }
    return rc == 0;
}

}  // namespace lcd

static bool SingleInstance()
{
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    std::string path = runtime && *runtime ? std::string(runtime) + "/lcdstats.lock"
                                           : "/tmp/lcdstats-" + std::to_string(getuid()) + ".lock";
    int fd = open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    return fd < 0 || flock(fd, LOCK_EX | LOCK_NB) == 0;   // held until the process exits
}

static std::atomic<bool> g_dialogOpen{false};

static void OpenConfigure()   // on its own thread, so the LCD keeps updating
{
    if (g_dialogOpen.exchange(true)) return;
    std::thread([] {
        if (!ShowConfigureDialog())
            Log("WARNING", "Configure needs kdialog or zenity; use Menu on the LCD or lcdstats --set-chart");
        g_dialogOpen = false;
    }).detach();
}

static int Preview(int argc, char **argv)   // out.png [page] [chart]
{
    Stats stats;
    Ui ui(stats);
    ui.chart = LoadChart();
    if (argc > 2 && ChartFromKey(argv[2]) >= 0) ui.chart = ChartFromKey(argv[2]);
    for (int i = 0; i < 7; i++) {
        stats.Sample();
        SleepMs(500);
    }
    std::string page = argc > 1 ? argv[1] : "0";
    if (page == "settings" || page == "picker") ui.ShowList(page == "picker");
    else ui.ShowMain(atoi(page.c_str()));
    if (ui.SavePng(argv[0])) return 0;
    fprintf(stderr, "lcdstats: cannot write %s\n", argv[0]);
    return 1;
}

static void Run()
{
    Stats stats;
    Ui ui(stats);
    ui.chart = LoadChart();
    stats.Sample();
    if (!lcd::Connect()) return;
    Log("INFO", "started");

    unsigned long long seenConfig = ConfigStamp();
    double nextTick = Now() + 1;
    bool shown = false;
    while (!g_quit && !lcd::terminate) {
        if (lcd::closed) {
            Log("INFO", "connection closed, reconnecting");
            lcd::Close();
            SleepMs(2000);       // give a restarting LCD Manager time to come up
            if (!lcd::Connect()) break;
            shown = false;
            continue;
        }
        if (lcd::configure.exchange(0)) OpenConfigure();
        if (ConfigStamp() != seenConfig) {   // saved by the Configure dialog
            seenConfig = ConfigStamp();
            if (LoadChart() != ui.chart) {
                ui.chart = LoadChart();
                ui.ShowMain(0);
                ui.dirty = true;
                Log("INFO", "config reloaded");
            }
        }
        uint32_t pressed = lcd::presses.exchange(0);
        for (uint32_t bit = LGLCDBUTTON_LEFT; bit <= LGLCDBUTTON_MENU; bit <<= 1)
            if (pressed & bit) {
                if (g_debug) Log("DEBUG", "button 0x%04x", bit);
                ui.Key(bit);
            }
        if (Now() >= nextTick) {
            nextTick += 1;
            if (nextTick < Now()) nextTick = Now() + 1;
            stats.Sample();
            ui.dirty = true;
        }
        if (ui.dirty || !shown) {
            shown = lcd::Show(ui.Render());
            if (shown) ui.dirty = false;
        }
        SleepMs(50);
    }
    Log("INFO", "stopping");
    lcd::Close();
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--debug") {
            g_debug = true;
        } else if (a == "--version") {
            puts("lcdstats " VER_STR);
            return 0;
        } else if (a == "--configure") {
            if (ShowConfigureDialog()) return 0;
            fputs("lcdstats: install kdialog or zenity, or use: lcdstats --set-chart KEY\n", stderr);
            return 1;
        } else if (a == "--set-chart" && i + 1 < argc && ChartFromKey(argv[i + 1]) >= 0) {
            return SaveChart(ChartFromKey(argv[i + 1])) ? 0 : 1;
        } else if (a == "--preview" && i + 1 < argc) {
            return Preview(argc - i - 1, argv + i + 1);
        } else {
            fputs("usage: lcdstats [--debug] [--configure] [--set-chart 3d|copy|video|encode|decode|mem|temp]\n"
                  "                [--preview out.png [0-4|settings|picker] [chart]] [--version]\n", stderr);
            return a == "--help" || a == "-h" ? 0 : 2;
        }
    }
    signal(SIGINT, OnSignal);
    signal(SIGTERM, OnSignal);
    signal(SIGPIPE, SIG_IGN);
    signal(SIGHUP, SIG_IGN);
    signal(SIGCHLD, SIG_DFL);   // the LCD Manager ignores it, and that is inherited by autostarted applets
    if (!SingleInstance()) return 0;
    Run();
    return 0;
}
