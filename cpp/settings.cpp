#include "settings.h"
#include "resource.h"
#include <cstdio>

const ChartInfo CHARTS[CHART_COUNT] = {
    {"3d", L"3D"},
    {"copy", L"Copy"},
    {"video", L"Video Encode + Decode (side by side)"},
    {"encode", L"Video Encode"},
    {"decode", L"Video Decode"},
    {"mem", L"GPU Memory"},
    {"temp", L"Temperature (NVIDIA only)"},
};

static std::wstring ConfigPath()
{
    return EnvDir(L"APPDATA") + L"\\config.json";
}

int ChartFromKey(const std::string &key)
{
    for (int i = 0; i < CHART_COUNT; i++)
        if (key == CHARTS[i].key) return i;
    return -1;
}

// The file only holds {"gpu_chart": "<key>"}, so a full JSON parser is not needed.
int LoadChart()
{
    FILE *f = nullptr;
    if (_wfopen_s(&f, ConfigPath().c_str(), L"rb") || !f) return CHART_3D;
    char buf[4096];
    size_t n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    std::string text(buf, n);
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

void SaveChart(int chart)
{
    CreateDirectoryW(EnvDir(L"APPDATA").c_str(), nullptr);
    FILE *f = nullptr;
    if (_wfopen_s(&f, ConfigPath().c_str(), L"wb") || !f) {
        Log("ERROR", "saving config failed");
        return;
    }
    fprintf(f, "{\n  \"gpu_chart\": \"%s\"\n}\n", CHARTS[chart].key);
    fclose(f);
}

unsigned long long ConfigStamp()
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(ConfigPath().c_str(), GetFileExInfoStandard, &d)) return 0;
    return (static_cast<unsigned long long>(d.ftLastWriteTime.dwHighDateTime) << 32) | d.ftLastWriteTime.dwLowDateTime;
}

static INT_PTR CALLBACK ConfigureProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG: {
        HINSTANCE inst = GetModuleHandleW(nullptr);
        SendMessageW(dlg, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(LoadIconW(inst, MAKEINTRESOURCEW(IDI_APP))));
        for (int i = 0; i < CHART_COUNT; i++) SetDlgItemTextW(dlg, IDC_CHART_FIRST + i, CHARTS[i].label);
        CheckRadioButton(dlg, IDC_CHART_FIRST, IDC_CHART_FIRST + CHART_COUNT - 1, IDC_CHART_FIRST + LoadChart());
        SetForegroundWindow(dlg);
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) {
            for (int i = 0; i < CHART_COUNT; i++)
                if (IsDlgButtonChecked(dlg, IDC_CHART_FIRST + i) == BST_CHECKED) SaveChart(i);
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) {
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

void ShowConfigureDialog(HINSTANCE inst)
{
    SetProcessDPIAware();
    DialogBoxParamW(inst, MAKEINTRESOURCEW(IDD_CONFIGURE), nullptr, ConfigureProc, 0);
}
