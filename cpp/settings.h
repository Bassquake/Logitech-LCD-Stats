// Settings shared by the applet and its Configure dialog, stored in %APPDATA%\Stats\config.json.
#pragma once
#include "common.h"

enum { CHART_3D, CHART_COPY, CHART_VIDEO, CHART_ENCODE, CHART_DECODE, CHART_MEM, CHART_TEMP, CHART_COUNT };

struct ChartInfo {
    const char *key;
    const wchar_t *label;
};
extern const ChartInfo CHARTS[CHART_COUNT];

int ChartFromKey(const std::string &key);   // -1 if unknown
int LoadChart();
void SaveChart(int chart);
unsigned long long ConfigStamp();           // changes when the file is written
void ShowConfigureDialog(HINSTANCE inst);
