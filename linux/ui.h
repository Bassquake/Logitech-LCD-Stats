// Screens and buttons; the layout follows the Windows version (cpp/ui.cpp).
#pragma once
#include "canvas.h"
#include "settings.h"
#include "stats.h"
#include <cstdint>

constexpr int PAGE_COUNT = 5;

class Ui {
public:
    explicit Ui(Stats &stats) : s(stats) {}
    void Key(uint32_t button);               // one LGLCDBUTTON_* bit
    const uint8_t *Render();                 // BGRA, SCREEN_W * SCREEN_H * 4 bytes
    bool SavePng(const char *path);          // renders and saves (for previews)
    void ShowMain(int page);
    void ShowList(bool picker);

    int chart = CHART_3D;
    bool dirty = true;

private:
    enum Screen { MAIN, SETTINGS, PICKER };
    Canvas c;
    Stats &s;
    Screen screen = MAIN;
    int page = 0, sel = 0;

    void KeyList(uint32_t button);
    void TextRight(float right, float y, const std::string &t, Face face, Colour colour);
    void Bar(int x, int y, int w, int h, double pct, Colour colour);
    void Graph(int x0, int y0, int x1, int y1, const Series &h, Colour colour, double vmax);
    void Header();
    void Meter(int y, const std::string &label, double pct, Colour colour, const std::string &detail,
               const std::string &detail2 = "");
    void Overview();
    void CpuPage();
    void GpuPage();
    void GpuPanel(const Gpu &g, int y, int h, bool single, const std::string &prefix);
    void NetPage();
    void DiskPage();
    void List();
};
