#include "ui.h"
#include "3dxlinuxlcd.h"
#include "../cpp/version.h"
#include <algorithm>
#include <cstdio>
#include <ctime>

namespace {

const Colour FG = Rgb(245, 245, 245), DIM = Rgb(150, 165, 190), TRACK = Rgb(40, 52, 80);
const Colour C_CPU = Rgb(80, 170, 255), C_MEM = Rgb(255, 190, 60), C_GPU = Rgb(120, 220, 130);
const Colour C_DOWN = Rgb(80, 220, 160), C_UP = Rgb(255, 120, 120), C_TEMP = Rgb(255, 120, 90);
const char *PAGE_NAMES[PAGE_COUNT] = {"Stats", "CPU", "GPU", "Network", "Disks"};
const char *DEG_C = "°C";
const int W = SCREEN_W;

Colour LevelColour(double pct, Colour normal)
{
    return pct >= 90 ? Rgb(255, 90, 90) : pct >= 70 ? Rgb(255, 190, 60) : normal;
}

std::string Num(double v)
{
    char buf[32];
    snprintf(buf, sizeof(buf), "%.0f", v);
    return buf;
}

std::string Pct(double v) { return v < 0 ? "n/a" : Num(v) + "%"; }

double Average(const Series &h)
{
    double sum = 0;
    for (double v : h) sum += v;
    return h.empty() ? 0 : sum / h.size();
}

std::string MemText(const Gpu &g) { return g.memTotal > 0 ? FmtBytes(g.memUsed) + " / " + FmtBytes(g.memTotal, 0) : "n/a"; }

// shorten to fit a width
std::string Fit(std::string t, Face face, float width)
{
    while (!t.empty() && Canvas::Width(t, face) > width) PopUtf8(t);
    return t;
}

std::vector<Point> Points(int x0, int y0, int x1, int y1, const Series &h, double vmax)
{
    std::vector<Point> pts;
    float w = float(x1 - x0 - 2), height = float(y1 - y0 - 2), step = w / (HISTORY - 1);
    size_t n = h.size();
    for (size_t i = 0; i < n; i++)
        pts.push_back({x1 - 1 - (n - 1 - i) * step, float(y1 - 1 - height * std::min(h[i], vmax) / vmax)});
    return pts;
}

}  // namespace

void Ui::TextRight(float right, float y, const std::string &t, Face face, Colour colour)
{
    c.Text(right - Canvas::Width(t, face), y, t, face, colour);
}

void Ui::Bar(int x, int y, int w, int h, double pct, Colour colour)
{
    c.Rounded(x, y, x + w, y + h, h / 2, TRACK);
    int fill = int(w * std::max(0.0, std::min(100.0, pct)) / 100);
    if (fill >= h) c.Rounded(x, y, x + fill, y + h, h / 2, LevelColour(pct, colour));
}

void Ui::Graph(int x0, int y0, int x1, int y1, const Series &h, Colour colour, double vmax)
{
    c.Fill(x0, y0, x1 - x0 + 1, y1 - y0 + 1, TRACK);
    c.Fill(x0 + 1, y0 + 1, x1 - x0 - 1, y1 - y0 - 1, Rgb(12, 18, 34));
    for (int i = 1; i < 4; i++) c.Fill(x0 + 1, y0 + (y1 - y0) * i / 4, x1 - x0 - 1, 1, Rgb(28, 38, 62));
    if (h.size() < 2) return;
    std::vector<Point> pts = Points(x0, y0, x1, y1, h, vmax);
    c.Under(pts, float(y1), (colour >> 2) & 0x3F3F3F);
    c.Line(pts, 2, colour);
}

// ---- input
void Ui::Key(uint32_t button)
{
    if (button == LGLCDBUTTON_MENU) {
        screen = screen == MAIN ? SETTINGS : MAIN;
        sel = 0;
    } else if (screen != MAIN) {
        KeyList(button);
    } else if (button == LGLCDBUTTON_RIGHT || button == LGLCDBUTTON_DOWN || button == LGLCDBUTTON_OK) {
        page = (page + 1) % PAGE_COUNT;
    } else if (button == LGLCDBUTTON_LEFT || button == LGLCDBUTTON_UP || button == LGLCDBUTTON_CANCEL) {
        page = (page + PAGE_COUNT - 1) % PAGE_COUNT;
    } else {
        return;
    }
    dirty = true;
}

// Settings screens (Menu opens them; the Configure dialog edits the same file).
void Ui::KeyList(uint32_t button)
{
    int n = screen == PICKER ? CHART_COUNT : 2;   // settings rows: GPU chart, Back
    if (button == LGLCDBUTTON_UP || button == LGLCDBUTTON_DOWN) {
        sel = (sel + (button == LGLCDBUTTON_DOWN ? 1 : n - 1)) % n;
    } else if (button == LGLCDBUTTON_OK || button == LGLCDBUTTON_RIGHT) {
        if (screen == PICKER) {
            chart = sel;
            SaveChart(chart);
            screen = SETTINGS;
            sel = 0;
        } else if (sel == 0) {
            screen = PICKER;
            sel = chart;
        } else {
            screen = MAIN;
            sel = 0;
        }
    } else if (button == LGLCDBUTTON_CANCEL || button == LGLCDBUTTON_LEFT) {
        screen = screen == PICKER ? SETTINGS : MAIN;
        sel = 0;
    }
}

void Ui::ShowMain(int which)
{
    screen = MAIN;
    page = std::max(0, std::min(PAGE_COUNT - 1, which));
}

void Ui::ShowList(bool picker)
{
    screen = picker ? PICKER : SETTINGS;
    sel = picker ? chart : 0;
}

// ---- drawing
const uint8_t *Ui::Render()
{
    c.Gradient(Rgb(22, 30, 52), Rgb(6, 10, 20));
    if (screen != MAIN) {
        List();
    } else {
        Header();
        switch (page) {
        case 0: Overview(); break;
        case 1: CpuPage(); break;
        case 2: GpuPage(); break;
        case 3: NetPage(); break;
        default: DiskPage(); break;
        }
        for (int i = 0; i < PAGE_COUNT; i++)   // page dots
            c.Circle(float(W / 2 - PAGE_COUNT * 7 + i * 14 + 7), 232, 4, i == page ? FG : TRACK);
    }
    return c.Pixels();
}

bool Ui::SavePng(const char *path)
{
    Render();
    return c.SavePng(path);
}

void Ui::Header()
{
    time_t now = time(nullptr);
    tm t;
    localtime_r(&now, &t);
    char clock[16];
    strftime(clock, sizeof(clock), "%H:%M", &t);
    float cw = Canvas::Width(clock, Face::Mid);
    c.Text(W - 14 - cw, 8, clock, Face::Mid, DIM);
    c.Text(14, 8, PAGE_NAMES[page], Face::MidBold, FG);
    TextRight(W - 14 - cw - 12, 11, "up " + FmtUptime(s.uptime), Face::Small, DIM);
}

void Ui::Meter(int y, const std::string &label, double pct, Colour colour, const std::string &detail,
               const std::string &detail2)
{
    c.Text(14, float(y), label, Face::MidBold, FG);
    TextRight(W - 14, float(y), Pct(pct), Face::MidBold, FG);
    if (detail2.empty()) {
        c.Text(70, y + 3.f, detail, Face::Small, DIM);
    } else {   // two small lines when it will not fit on one
        c.Text(70, y - 2.f, detail, Face::Small, DIM);
        c.Text(70, y + 10.f, detail2, Face::Small, DIM);
    }
    Bar(14, y + 24, W - 28, 10, pct, colour);
}

void Ui::Overview()
{
    auto room = [](double pct) { return W - 14 - 70 - Canvas::Width(Pct(pct), Face::MidBold) - 8; };
    std::string temp = s.cpuTemp >= 0 ? "  " + Num(s.cpuTemp) + DEG_C : "";
    Meter(30, "CPU", s.cpu, C_CPU, Fit(s.cpuName, Face::Small, room(s.cpu) - Canvas::Width(temp, Face::Small)) + temp);
    Meter(70, "RAM", s.memPct, C_MEM, FmtBytes(s.memUsed) + " / " + FmtBytes(s.memTotal, 0));
    size_t n = std::min<size_t>(2, s.gpus.size());
    if (!n) {
        c.Text(14, 110, "GPU", Face::MidBold, DIM);
        c.Text(70, 113, "no GPU found", Face::Small, DIM);
    }
    for (size_t i = 0; i < n; i++) {
        const Gpu &g = s.gpus[i];
        temp = g.temp >= 0 ? "  " + Num(g.temp) + DEG_C : "";
        std::string label = n > 1 ? "GPU " + Num(double(i)) : "GPU";
        int y = 110 + int(i) * 40;
        if (chart == CHART_MEM) {   // like the RAM bar: video memory used / total
            std::string mem = MemText(g), one = g.name + "  " + mem;
            double pct = g.memTotal > 0 ? 100.0 * g.memUsed / g.memTotal : -1;
            if (Canvas::Width(one, Face::Small) <= room(pct)) Meter(y, label, pct, C_MEM, one);
            else Meter(y, label, pct, C_MEM, Fit(g.name, Face::Small, room(pct) - Canvas::Width(temp, Face::Small)) + temp, mem);
        } else {
            Meter(y, label, g.util, C_GPU, Fit(g.name, Face::Small, room(g.util) - Canvas::Width(temp, Face::Small)) + temp);
        }
    }
    c.Text(14, 196, "↓ " + FmtRate(s.down), Face::Mid, C_DOWN);
    TextRight(W - 14, 196, "↑ " + FmtRate(s.up), Face::Mid, C_UP);
}

void Ui::CpuPage()
{
    c.Text(14, 30, Pct(s.cpu), Face::Big, LevelColour(s.cpu, C_CPU));
    TextRight(W - 14, 34, Fit(s.cpuName, Face::Small, 190), Face::Small, DIM);
    TextRight(W - 14, 52, "avg " + Pct(Average(s.cpuHist)) + "  last " + Num(double(s.cpuHist.size())) + "s",
              Face::Small, DIM);
    if (s.cpuTemp >= 0) TextRight(W - 14, 70, "temperature " + Num(s.cpuTemp) + DEG_C, Face::Small, DIM);
    Graph(14, 90, W - 14, 190, s.cpuHist, C_CPU, 100);
    c.Text(14, 196, "RAM " + FmtBytes(s.memUsed) + " / " + FmtBytes(s.memTotal, 0), Face::Small, DIM);
    std::string line = "GPU";
    for (size_t i = 0; i < s.gpus.size(); i++) line += (i ? "  " : " ") + Pct(s.gpus[i].util);
    c.Text(14, 212, line, Face::Small, DIM);
}

void Ui::GpuPage()
{
    int n = int(std::min<size_t>(2, s.gpus.size()));
    if (!n) {
        c.Text(14, 100, "No GPU found", Face::Mid, FG);
        return;
    }
    int h = 190 / n;   // one GPU gets the full page, two share it
    for (int i = 0; i < n; i++)
        GpuPanel(s.gpus[i], 30 + i * h, h, n == 1, n > 1 ? "GPU " + Num(i) + ": " : "");
}

void Ui::GpuPanel(const Gpu &g, int y, int h, bool single, const std::string &prefix)
{
    struct Head { const char *title; const Series *hist; Colour colour; };
    std::vector<Head> heads;
    switch (chart) {
    case CHART_VIDEO:
        heads = {{"Encode", &g.series[S_ENCODE], C_GPU}, {"Decode", &g.series[S_DECODE], C_MEM}};
        break;
    case CHART_COPY: heads = {{"Copy", &g.series[S_COPY], C_GPU}}; break;
    case CHART_ENCODE: heads = {{"Video Encode", &g.series[S_ENCODE], C_GPU}}; break;
    case CHART_DECODE: heads = {{"Video Decode", &g.series[S_DECODE], C_GPU}}; break;
    case CHART_MEM: heads = {{"Memory", &g.series[S_MEM], C_GPU}}; break;
    case CHART_TEMP: heads = {{"Temp", &g.series[S_TEMP], C_TEMP}}; break;
    default: heads = {{"3D", &g.series[S_3D], C_GPU}}; break;
    }
    const int x0 = 14, x1 = W - 14;
    const bool isTemp = chart == CHART_TEMP, multi = heads.size() > 1;
    std::string temp = g.temp >= 0 && !isTemp ? "  " + Num(g.temp) + DEG_C : "";
    std::string mem = "Mem " + MemText(g);
    int valueY, top;
    if (multi || !single) {   // name on the left, memory on the right, values and charts below
        float room = x1 - x0 - 10 - Canvas::Width(mem, Face::Small) - Canvas::Width(temp, Face::Small);
        c.Text(float(x0), float(y), Fit(prefix + g.name, Face::Small, room) + temp, Face::Small, DIM);
        TextRight(float(x1), float(y), mem, Face::Small, DIM);
        valueY = y + 14;
        top = y + 36;
    } else {
        TextRight(float(x1), y + 2.f, Fit(g.name, Face::Small, 190) + temp, Face::Small, DIM);
        valueY = y;
        top = y + 28;
    }
    const int bottom = y + h - 8, n = int(heads.size()), gap = 8, cw = (x1 - x0 - gap * (n - 1)) / n;
    for (int j = 0; j < n; j++) {
        const Head &head = heads[j];
        const Series &hist = *head.hist;
        int cx = x0 + j * (cw + gap);
        bool have = !hist.empty();
        std::string value = !have ? "n/a" : Num(hist.back()) + (isTemp ? DEG_C : "%");
        Colour colour = have && !isTemp ? LevelColour(hist.back(), head.colour) : head.colour;
        bool large = single && n == 1;
        c.Text(float(cx), float(valueY), n == 1 ? value : std::string(head.title) + " " + value,
               large ? Face::Big : Face::MidBold, colour);
        if (large) {          // extra detail line under the big number
            std::string detail = head.title;
            if (chart == CHART_MEM) {
                detail += "   " + MemText(g);
            } else {
                if (have) detail += "   avg " + Num(Average(hist)) + (isTemp ? DEG_C : "%") + "   last " +
                                    Num(double(hist.size())) + "s";
                TextRight(float(x1), y + 56.f, mem, Face::Small, DIM);
            }
            c.Text(float(cx), y + 56.f, detail, Face::Small, DIM);
        }
        int graphTop = top + (large ? 46 : 0);
        if (!have) {
            Graph(cx, graphTop, cx + cw, bottom, hist, head.colour, 100);
            std::string msg = "Not available for this GPU";
            if (Canvas::Width(msg, Face::Small) > cw - 6) msg = "Not available";
            c.Fill(cx + 1, (graphTop + bottom) / 2 - 8, cw - 1, 18, Rgb(12, 18, 34));
            c.Text(cx + (cw - Canvas::Width(msg, Face::Small)) / 2, (graphTop + bottom) / 2.f - 7, msg, Face::Small, DIM);
        } else {
            Graph(cx, graphTop, cx + cw, bottom, hist, head.colour, 100);
        }
    }
}

void Ui::NetPage()
{
    c.Text(14, 30, "↓ " + FmtRate(s.down), Face::Mid, C_DOWN);
    TextRight(W - 14, 30, "↑ " + FmtRate(s.up), Face::Mid, C_UP);
    double vmax = 1024;
    for (double v : s.downHist) vmax = std::max(vmax, v);
    for (double v : s.upHist) vmax = std::max(vmax, v);
    c.Text(14, 56, "scale " + FmtRate(vmax), Face::Small, DIM);
    Graph(14, 74, W - 14, 190, s.downHist, C_DOWN, vmax);
    c.Line(Points(14, 74, W - 14, 190, s.upHist, vmax), 2, C_UP);   // upload is drawn over the same box
    c.Text(14, 200, "Last 60 seconds", Face::Small, DIM);
}

// Linux has mount points rather than drive letters, so each disk gets two lines.
void Ui::DiskPage()
{
    if (s.disks.empty()) {
        c.Text(14, 100, "No disks found", Face::Mid, FG);
        return;
    }
    for (size_t i = 0; i < s.disks.size() && i < 5; i++) {
        const Disk &d = s.disks[i];
        int y = 30 + int(i) * 39;
        double pct = 100 * d.used / d.total;
        std::string text = FmtBytes(d.total - d.used, 0) + " free / " + FmtBytes(d.total, 0);
        c.Text(14, float(y), Fit(d.mount, Face::MidBold, W - 28 - 8 - Canvas::Width(text, Face::Small)),
               Face::MidBold, FG);
        TextRight(W - 14, y + 2.f, text, Face::Small, DIM);
        TextRight(48, y + 19.f, Pct(pct), Face::Small, FG);
        Bar(56, y + 22, W - 70, 9, pct, C_CPU);
    }
}

void Ui::List()
{
    const bool picker = screen == PICKER;
    c.Text(14, 8, picker ? "GPU chart" : "Settings", Face::MidBold, FG);
    int n = picker ? CHART_COUNT : 2;
    for (int i = 0; i < n; i++) {
        int y = 40 + i * 26;
        if (i == sel) c.Rounded(8, y - 2, W - 8, y + 22, 6, Rgb(30, 130, 220));
        c.Text(16, float(y), picker ? CHARTS[i].label : (i == 0 ? "GPU chart" : "Back"), Face::Mid, FG);
        if (picker && i == chart) {   // drawn tick
            float x = W - 34.f;
            c.Line({{x, y + 11.f}, {x + 5, y + 17.f}, {x + 15, y + 4.f}}, 3, Rgb(120, 255, 140));
        }
        if (!picker && i == 0)
            TextRight(W - 16, y + 3.f, Fit(CHARTS[chart].label, Face::Small, 200), Face::Small, i == sel ? FG : DIM);
    }
    c.Text(14, 222, "OK select   Cancel back   Menu exit", Face::Small, DIM);
    TextRight(W - 14, 222, std::string("v") + VER_STR, Face::Small, DIM);
}
