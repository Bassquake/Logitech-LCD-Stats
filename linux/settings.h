// Settings shared by the applet and its Configure dialog, stored in ~/.config/lcdstats/config.json.
#pragma once
#include <string>

enum { CHART_3D, CHART_COPY, CHART_VIDEO, CHART_ENCODE, CHART_DECODE, CHART_MEM, CHART_TEMP, CHART_COUNT };

struct ChartInfo {
    const char *key;
    const char *label;
};
extern const ChartInfo CHARTS[CHART_COUNT];

int ChartFromKey(const std::string &key);   // -1 if unknown
int LoadChart();
bool SaveChart(int chart);
unsigned long long ConfigStamp();           // changes when the file is written
bool ShowConfigureDialog();                 // uses kdialog or zenity; false if neither can be run
