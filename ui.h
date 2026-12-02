// Screens and drawing (GDI+), into a 320x240 32-bit frame that goes straight to the LCD.
#pragma once
#include "settings.h"
#include "stats.h"

constexpr int SCREEN_W = 320, SCREEN_H = 240;
constexpr int PAGE_COUNT = 5;

class Ui {
public:
    explicit Ui(Stats &stats);
    ~Ui();
    void Key(DWORD button);                  // one LGLCDBUTTON_* bit
    const BYTE *Render();                    // BGRA, SCREEN_W * SCREEN_H * 4 bytes
    bool SavePng(const wchar_t *path);       // renders and saves (for previews)
    void ShowMain(int page);
    void ShowList(bool picker);

    int chart = CHART_3D;
    bool dirty = true;

private:
    enum Screen { MAIN, SETTINGS, PICKER };
    struct Impl;
    Impl *p;
    Stats &s;
    Screen screen = MAIN;
    int page = 0, sel = 0;

    void KeyList(DWORD button);
    void Header();
    void Meter(int y, const std::wstring &label, double pct, unsigned colour, const std::wstring &detail,
               const std::wstring &detail2 = L"");
    void Overview();
    void CpuPage();
    void GpuPage();
    void GpuPanel(const Gpu &g, int y, int h, bool single, const std::wstring &prefix);
    void NetPage();
    void DiskPage();
    void List();
};
