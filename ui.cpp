#include "ui.h"
#include "version.h"
#include "lglcd.h"
#include <objidl.h>
namespace Gdiplus { using std::max; using std::min; }   // gdiplus.h expects min/max
#include <gdiplus.h>
#include <cmath>

using namespace Gdiplus;

namespace {

constexpr unsigned RGB_(int r, int g, int b) { return 0xFF000000u | (r << 16) | (g << 8) | b; }
const unsigned FG = RGB_(245, 245, 245), DIM = RGB_(150, 165, 190), TRACK = RGB_(40, 52, 80);
const unsigned C_CPU = RGB_(80, 170, 255), C_MEM = RGB_(255, 190, 60), C_GPU = RGB_(120, 220, 130);
const unsigned C_DOWN = RGB_(80, 220, 160), C_UP = RGB_(255, 120, 120), C_TEMP = RGB_(255, 120, 90);
const wchar_t *PAGE_NAMES[PAGE_COUNT] = {L"Stats", L"CPU", L"GPU", L"Network", L"Disks"};
const wchar_t *DEG_C = L"°C";
const int W = SCREEN_W;

unsigned LevelColour(double pct, unsigned normal)
{
    return pct >= 90 ? RGB_(255, 90, 90) : pct >= 70 ? RGB_(255, 190, 60) : normal;
}

std::wstring Num(double v)
{
    wchar_t buf[32];
    swprintf_s(buf, L"%.0f", v);
    return buf;
}

std::wstring Pct(double v) { return Num(v) + L"%"; }

double Average(const Series &h)
{
    double sum = 0;
    for (double v : h) sum += v;
    return h.empty() ? 0 : sum / h.size();
}

std::wstring MemText(const Gpu &g) { return FmtBytes(g.memUsed) + L" / " + FmtBytes(g.memTotal, 0); }

}  // namespace

struct Ui::Impl {
    ULONG_PTR token = 0;
    std::vector<BYTE> pixels = std::vector<BYTE>(SCREEN_W * SCREEN_H * 4);
    Bitmap *bitmap = nullptr;
    Graphics *g = nullptr;
    Font *mid = nullptr, *midBold = nullptr, *fine = nullptr, *big = nullptr;
    StringFormat *format = nullptr;

    // ---- primitives (coordinates as in a pixel grid: rectangles include both corners)
    float Width(const std::wstring &t, const Font *f)
    {
        RectF box;
        g->MeasureString(t.c_str(), -1, f, PointF(0, 0), format, &box);
        return box.Width;
    }
    void Text(float x, float y, const std::wstring &t, const Font *f, unsigned colour)
    {
        SolidBrush b{Color(colour)};
        g->DrawString(t.c_str(), -1, f, PointF(x, y), format, &b);
    }
    void TextRight(float right, float y, const std::wstring &t, const Font *f, unsigned colour)
    {
        Text(right - Width(t, f), y, t, f, colour);
    }
    void Rounded(int x0, int y0, int x1, int y1, int radius, unsigned colour)
    {
        float x = float(x0), y = float(y0), w = float(x1 - x0 + 1), h = float(y1 - y0 + 1);
        float d = std::min(float(radius * 2), std::min(w, h));
        GraphicsPath path;
        path.AddArc(x, y, d, d, 180, 90);
        path.AddArc(x + w - d, y, d, d, 270, 90);
        path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
        path.AddArc(x, y + h - d, d, d, 90, 90);
        path.CloseFigure();
        SolidBrush b{Color(colour)};
        g->FillPath(&b, &path);
    }
    void Box(int x0, int y0, int x1, int y1, unsigned fill, unsigned outline)
    {
        g->SetSmoothingMode(SmoothingModeNone);
        SolidBrush o{Color(outline)}, f{Color(fill)};
        g->FillRectangle(&o, x0, y0, x1 - x0 + 1, y1 - y0 + 1);
        g->FillRectangle(&f, x0 + 1, y0 + 1, x1 - x0 - 1, y1 - y0 - 1);
        g->SetSmoothingMode(SmoothingModeAntiAlias);
    }
    void Bar(int x, int y, int w, int h, double pct, unsigned colour)
    {
        Rounded(x, y, x + w, y + h, h / 2, TRACK);
        int fill = int(w * std::max(0.0, std::min(100.0, pct)) / 100);
        if (fill >= h) Rounded(x, y, x + fill, y + h, h / 2, LevelColour(pct, colour));
    }
    std::vector<PointF> Points(int x0, int y0, int x1, int y1, const Series &h, double vmax)
    {
        std::vector<PointF> pts;
        float w = float(x1 - x0 - 2), height = float(y1 - y0 - 2), step = w / (HISTORY - 1);
        size_t n = h.size();
        for (size_t i = 0; i < n; i++)
            pts.push_back(PointF(x1 - 1 - (n - 1 - i) * step, float(y1 - 1 - height * std::min(h[i], vmax) / vmax)));
        return pts;
    }
    void Line(int x0, int y0, int x1, int y1, const Series &h, unsigned colour, double vmax)
    {
        if (h.size() < 2) return;
        std::vector<PointF> pts = Points(x0, y0, x1, y1, h, vmax);
        Pen pen(Color(colour), 2);
        pen.SetLineJoin(LineJoinRound);
        g->DrawLines(&pen, pts.data(), int(pts.size()));
    }
    void Graph(int x0, int y0, int x1, int y1, const Series &h, unsigned colour, double vmax)
    {
        Box(x0, y0, x1, y1, RGB_(12, 18, 34), TRACK);
        SolidBrush grid{Color(RGB_(28, 38, 62))};
        for (int i = 1; i < 4; i++) g->FillRectangle(&grid, x0 + 1, y0 + (y1 - y0) * i / 4, x1 - x0 - 1, 1);
        if (h.size() < 2) return;
        std::vector<PointF> pts = Points(x0, y0, x1, y1, h, vmax);
        pts.push_back(PointF(pts.back().X, float(y1 - 1)));
        pts.push_back(PointF(pts.front().X, float(y1 - 1)));
        Color c(colour);
        SolidBrush under(Color(255, c.GetR() / 4, c.GetG() / 4, c.GetB() / 4));
        g->FillPolygon(&under, pts.data(), int(pts.size()));
        Line(x0, y0, x1, y1, h, colour, vmax);
    }
};

Ui::Ui(Stats &stats) : p(new Impl), s(stats)
{
    GdiplusStartupInput input;
    GdiplusStartup(&p->token, &input, nullptr);
    p->bitmap = new Bitmap(SCREEN_W, SCREEN_H, SCREEN_W * 4, PixelFormat32bppARGB, p->pixels.data());
    p->g = new Graphics(p->bitmap);
    p->g->SetSmoothingMode(SmoothingModeAntiAlias);
    p->g->SetPixelOffsetMode(PixelOffsetModeHalf);
    p->g->SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    FontFamily family(L"Segoe UI");
    p->mid = new Font(&family, 16, FontStyleRegular, UnitPixel);
    p->midBold = new Font(&family, 16, FontStyleBold, UnitPixel);
    p->fine = new Font(&family, 12, FontStyleRegular, UnitPixel);
    p->big = new Font(&family, 44, FontStyleBold, UnitPixel);
    p->format = StringFormat::GenericTypographic()->Clone();
    p->format->SetFormatFlags(p->format->GetFormatFlags() | StringFormatFlagsMeasureTrailingSpaces |
                              StringFormatFlagsNoClip | StringFormatFlagsNoWrap);
}

Ui::~Ui()
{
    delete p->format;
    delete p->mid;
    delete p->midBold;
    delete p->fine;
    delete p->big;
    delete p->g;
    delete p->bitmap;
    GdiplusShutdown(p->token);
    delete p;
}

// ---- input
void Ui::Key(DWORD button)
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
void Ui::KeyList(DWORD button)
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
const BYTE *Ui::Render()
{
    LinearGradientBrush back(Point(0, -1), Point(0, SCREEN_H), Color(RGB_(22, 30, 52)), Color(RGB_(6, 10, 20)));
    p->g->SetSmoothingMode(SmoothingModeNone);
    p->g->FillRectangle(&back, 0, 0, SCREEN_W, SCREEN_H);
    p->g->SetSmoothingMode(SmoothingModeAntiAlias);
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
        for (int i = 0; i < PAGE_COUNT; i++) {   // page dots
            SolidBrush b{Color(i == page ? FG : TRACK)};
            p->g->FillEllipse(&b, W / 2 - PAGE_COUNT * 7 + i * 14 + 3, 228, 8, 8);
        }
    }
    p->g->Flush(FlushIntentionSync);
    return p->pixels.data();
}

bool Ui::SavePng(const wchar_t *path)
{
    Render();
    const CLSID png = {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    return p->bitmap->Save(path, &png, nullptr) == Ok;
}

void Ui::Header()
{
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t clock[16];
    swprintf_s(clock, L"%02d:%02d", t.wHour, t.wMinute);
    float cw = p->Width(clock, p->mid);
    p->Text(W - 14 - cw, 8, clock, p->mid, DIM);
    p->Text(14, 8, PAGE_NAMES[page], p->midBold, FG);
    p->TextRight(W - 14 - cw - 12, 11, L"up " + FmtUptime(s.uptime), p->fine, DIM);
}

void Ui::Meter(int y, const std::wstring &label, double pct, unsigned colour, const std::wstring &detail,
               const std::wstring &detail2)
{
    p->Text(14, float(y), label, p->midBold, FG);
    p->TextRight(W - 14, float(y), Pct(pct), p->midBold, FG);
    if (detail2.empty()) {
        p->Text(70, y + 3.f, detail, p->fine, DIM);
    } else {   // two small lines when it will not fit on one
        p->Text(70, y - 2.f, detail, p->fine, DIM);
        p->Text(70, y + 10.f, detail2, p->fine, DIM);
    }
    p->Bar(14, y + 24, W - 28, 10, pct, colour);
}

void Ui::Overview()
{
    Meter(30, L"CPU", s.cpu, C_CPU, s.cpuName.substr(0, 34));
    Meter(70, L"RAM", s.memPct, C_MEM, FmtBytes(s.memUsed) + L" / " + FmtBytes(s.memTotal, 0));
    size_t n = std::min<size_t>(2, s.gpus.size());
    if (!n) {
        p->Text(14, 110, L"GPU", p->midBold, DIM);
        p->Text(70, 113, L"no GPU found", p->fine, DIM);
    }
    for (size_t i = 0; i < n; i++) {
        const Gpu &g = s.gpus[i];
        std::wstring temp = g.temp >= 0 ? L"  " + Num(g.temp) + DEG_C : L"";
        std::wstring label = n > 1 ? L"GPU " + Num(double(i)) : L"GPU";
        int y = 110 + int(i) * 40;
        if (chart == CHART_MEM) {   // like the RAM bar: video memory used / total
            std::wstring mem = MemText(g), one = g.name + L"  " + mem;
            double pct = g.memTotal ? 100.0 * g.memUsed / g.memTotal : 0;
            float avail = W - 14 - 70 - p->Width(Pct(pct), p->midBold) - 8;
            if (p->Width(one, p->fine) <= avail) Meter(y, label, pct, C_MEM, one);
            else Meter(y, label, pct, C_MEM, g.name + temp, mem);
        } else {
            Meter(y, label, g.util, C_GPU, g.name.substr(0, 32) + temp);
        }
    }
    p->Text(14, 196, L"↓ " + FmtRate(s.down), p->mid, C_DOWN);
    p->TextRight(W - 14, 196, L"↑ " + FmtRate(s.up), p->mid, C_UP);
}

void Ui::CpuPage()
{
    p->Text(14, 30, Pct(s.cpu), p->big, LevelColour(s.cpu, C_CPU));
    p->TextRight(W - 14, 34, s.cpuName.substr(0, 30), p->fine, DIM);
    p->TextRight(W - 14, 52, L"avg " + Pct(Average(s.cpuHist)) + L"  last " + Num(double(s.cpuHist.size())) + L"s",
                 p->fine, DIM);
    p->Graph(14, 90, W - 14, 190, s.cpuHist, C_CPU, 100);
    p->Text(14, 196, L"RAM " + FmtBytes(s.memUsed) + L" / " + FmtBytes(s.memTotal, 0), p->fine, DIM);
    std::wstring line = L"GPU";
    for (size_t i = 0; i < s.gpus.size(); i++) line += (i ? L"  " : L" ") + Pct(s.gpus[i].util);
    p->Text(14, 212, line, p->fine, DIM);
}

void Ui::GpuPage()
{
    int n = int(std::min<size_t>(2, s.gpus.size()));
    if (!n) {
        p->Text(14, 100, L"No GPU found", p->mid, FG);
        return;
    }
    int h = 190 / n;   // one GPU gets the full page, two share it
    for (int i = 0; i < n; i++)
        GpuPanel(s.gpus[i], 30 + i * h, h, n == 1, n > 1 ? L"GPU " + Num(i) + L": " : L"");
}

void Ui::GpuPanel(const Gpu &g, int y, int h, bool single, const std::wstring &prefix)
{
    struct Head { const wchar_t *title; const Series *hist; unsigned colour; };
    std::vector<Head> heads;
    switch (chart) {
    case CHART_VIDEO:
        heads = {{L"Encode", &g.series[S_ENCODE], C_GPU}, {L"Decode", &g.series[S_DECODE], C_MEM}};
        break;
    case CHART_COPY: heads = {{L"Copy", &g.series[S_COPY], C_GPU}}; break;
    case CHART_ENCODE: heads = {{L"Video Encode", &g.series[S_ENCODE], C_GPU}}; break;
    case CHART_DECODE: heads = {{L"Video Decode", &g.series[S_DECODE], C_GPU}}; break;
    case CHART_MEM: heads = {{L"Memory", &g.series[S_MEM], C_GPU}}; break;
    case CHART_TEMP: heads = {{L"Temp", &g.series[S_TEMP], C_TEMP}}; break;
    default: heads = {{L"3D", &g.series[S_3D], C_GPU}}; break;
    }
    const int x0 = 14, x1 = W - 14;
    const bool isTemp = chart == CHART_TEMP, multi = heads.size() > 1;
    std::wstring name = prefix + g.name.substr(0, 34);
    if (g.temp >= 0 && !isTemp) name += L"  " + Num(g.temp) + DEG_C;
    std::wstring mem = L"Mem " + MemText(g);
    int valueY, top;
    if (multi || !single) {   // name on the left, memory on the right, values and charts below
        while (name.size() > 8 && p->Width(name, p->fine) + p->Width(mem, p->fine) > x1 - x0 - 10) name.pop_back();
        p->Text(float(x0), float(y), name, p->fine, DIM);
        p->TextRight(float(x1), float(y), mem, p->fine, DIM);
        valueY = y + 14;
        top = y + 36;
    } else {
        p->TextRight(float(x1), y + 2.f, name, p->fine, DIM);
        valueY = y;
        top = y + 28;
    }
    const int bottom = y + h - 8, n = int(heads.size()), gap = 8, cw = (x1 - x0 - gap * (n - 1)) / n;
    for (int j = 0; j < n; j++) {
        const Head &head = heads[j];
        const Series &hist = *head.hist;
        int cx = x0 + j * (cw + gap);
        bool have = !hist.empty();
        std::wstring value = !have ? L"n/a" : Num(hist.back()) + (isTemp ? DEG_C : L"%");
        unsigned colour = have && !isTemp ? LevelColour(hist.back(), head.colour) : head.colour;
        bool large = single && n == 1;
        p->Text(float(cx), float(valueY), n == 1 ? value : std::wstring(head.title) + L" " + value,
                large ? p->big : p->midBold, colour);
        if (large) {          // extra detail line under the big number
            std::wstring detail = head.title;
            if (chart == CHART_MEM) {
                detail += L"   " + MemText(g);
            } else {
                if (have) detail += L"   avg " + Num(Average(hist)) + (isTemp ? DEG_C : L"%");
                detail += L"   last " + Num(double(hist.size())) + L"s";
                p->TextRight(float(x1), y + 56.f, mem, p->fine, DIM);
            }
            p->Text(float(cx), y + 56.f, detail, p->fine, DIM);
        }
        int graphTop = top + (large ? 46 : 0);
        if (!have) {
            p->Box(cx, graphTop, cx + cw, bottom, RGB_(12, 18, 34), TRACK);
            std::wstring msg = L"Not available for this GPU";
            p->Text(cx + (cw - p->Width(msg, p->fine)) / 2, (graphTop + bottom) / 2.f - 7, msg, p->fine, DIM);
        } else {
            p->Graph(cx, graphTop, cx + cw, bottom, hist, head.colour, 100);
        }
    }
}

void Ui::NetPage()
{
    p->Text(14, 30, L"↓ " + FmtRate(s.down), p->mid, C_DOWN);
    p->TextRight(W - 14, 30, L"↑ " + FmtRate(s.up), p->mid, C_UP);
    double vmax = 1024;
    for (double v : s.downHist) vmax = std::max(vmax, v);
    for (double v : s.upHist) vmax = std::max(vmax, v);
    p->Text(14, 56, L"scale " + FmtRate(vmax), p->fine, DIM);
    p->Graph(14, 74, W - 14, 190, s.downHist, C_DOWN, vmax);
    p->Line(14, 74, W - 14, 190, s.upHist, C_UP, vmax);   // upload is drawn over the same box
    p->Text(14, 200, L"Last 60 seconds", p->fine, DIM);
}

void Ui::DiskPage()
{
    if (s.disks.empty()) {
        p->Text(14, 100, L"No disks found", p->mid, FG);
        return;
    }
    for (size_t i = 0; i < s.disks.size() && i < 6; i++) {
        const Disk &d = s.disks[i];
        int y = 34 + int(i) * 32;
        double pct = 100 * d.used / d.total;
        p->Text(14, float(y), std::wstring(1, d.letter) + L":", p->midBold, FG);
        p->TextRight(W - 14, y + 3.f, FmtBytes(d.total - d.used, 0) + L" free /  " + FmtBytes(d.total, 0), p->fine, DIM);
        p->Text(44, y + 3.f, Pct(pct), p->fine, FG);
        p->Bar(74, y + 7, 90, 10, pct, C_CPU);
    }
}

void Ui::List()
{
    const bool picker = screen == PICKER;
    p->Text(14, 8, picker ? L"GPU chart" : L"Settings", p->midBold, FG);
    int n = picker ? CHART_COUNT : 2;
    for (int i = 0; i < n; i++) {
        int y = 40 + i * 26;
        if (i == sel) p->Rounded(8, y - 2, W - 8, y + 22, 6, RGB_(30, 130, 220));
        p->Text(16, float(y), picker ? CHARTS[i].label : (i == 0 ? L"GPU chart" : L"Back"), p->mid, FG);
        if (picker && i == chart) {   // drawn tick
            float x = W - 34.f;
            Pen pen(Color(RGB_(120, 255, 140)), 3);
            PointF pts[] = {PointF(x, y + 11.f), PointF(x + 5, y + 17.f), PointF(x + 15, y + 4.f)};
            p->g->DrawLines(&pen, pts, 3);
        }
        if (!picker && i == 0) p->TextRight(W - 16, y + 3.f, CHARTS[chart].label, p->fine, i == sel ? FG : DIM);
    }
    p->Text(14, 222, L"OK select   Cancel back   Menu exit", p->fine, DIM);
    std::wstring version = L"v";
    for (const char *c = VER_STR; *c; c++) version += wchar_t(*c);
    p->TextRight(W - 14, 222, version, p->fine, DIM);
}
