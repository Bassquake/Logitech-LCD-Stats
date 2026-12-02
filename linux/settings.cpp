#include "settings.h"
#include "common.h"
#include <cstdio>
#include <cstdlib>
#include <sys/stat.h>
#include <vector>

const ChartInfo CHARTS[CHART_COUNT] = {
    {"3d", "3D"},
    {"copy", "Copy"},
    {"video", "Video Encode + Decode (side by side)"},
    {"encode", "Video Encode"},
    {"decode", "Video Decode"},
    {"mem", "GPU Memory"},
    {"temp", "Temperature"},
};

static std::string ConfigPath() { return XdgDir("XDG_CONFIG_HOME", ".config") + "/config.json"; }

int ChartFromKey(const std::string &key)
{
    for (int i = 0; i < CHART_COUNT; i++)
        if (key == CHARTS[i].key) return i;
    return -1;
}

// The file only holds {"gpu_chart": "<key>"}, so a full JSON parser is not needed.
int LoadChart()
{
    std::string text = ReadFile(ConfigPath());
    size_t p = text.find("\"gpu_chart\"");
    if (p == std::string::npos) return CHART_3D;
    p = text.find(':', p + 11);
    if (p == std::string::npos) return CHART_3D;
    size_t a = text.find('"', p);
    size_t b = a == std::string::npos ? a : text.find('"', a + 1);
    if (b == std::string::npos) return CHART_3D;
    int c = ChartFromKey(text.substr(a + 1, b - a - 1));
    return c < 0 ? CHART_3D : c;
}

bool SaveChart(int chart)
{
    MakeDirs(XdgDir("XDG_CONFIG_HOME", ".config"));
    FILE *f = fopen(ConfigPath().c_str(), "we");
    if (!f) {
        Log("ERROR", "saving config failed");
        return false;
    }
    fprintf(f, "{\n  \"gpu_chart\": \"%s\"\n}\n", CHARTS[chart].key);
    return fclose(f) == 0;
}

unsigned long long ConfigStamp()
{
    struct stat s;
    if (stat(ConfigPath().c_str(), &s)) return 0;
    return static_cast<unsigned long long>(s.st_mtim.tv_sec) * 1000000000ULL + s.st_mtim.tv_nsec;
}

// The applet carries no GUI toolkit; it borrows the desktop's own dialog tool.
bool ShowConfigureDialog()
{
    const char *desktop = getenv("XDG_CURRENT_DESKTOP");
    bool kde = desktop && std::string(desktop).find("KDE") != std::string::npos;
    const bool kdialog = InPath("kdialog"), zenity = InPath("zenity");
    std::vector<std::string> args;
    const int current = LoadChart();
    if (kdialog && (kde || !zenity)) {
        args = {"kdialog", "--title", "Stats - Configure", "--radiolist", "GPU page chart"};
        for (int i = 0; i < CHART_COUNT; i++)
            args.insert(args.end(), {CHARTS[i].key, CHARTS[i].label, i == current ? "on" : "off"});
    } else if (zenity) {
        args = {"zenity", "--list", "--radiolist", "--title=Stats - Configure", "--text=GPU page chart",
                "--width=420", "--height=360", "--column=", "--column=Key", "--column=Chart", "--hide-column=2",
                "--print-column=2"};
        for (int i = 0; i < CHART_COUNT; i++)
            args.insert(args.end(), {i == current ? "TRUE" : "FALSE", CHARTS[i].key, CHARTS[i].label});
    } else {
        return false;
    }
    std::string out;
    if (Capture(args, out, 600)) {            // false when cancelled
        int c = ChartFromKey(Trim(out));
        if (c >= 0) SaveChart(c);
    }
    return true;
}
