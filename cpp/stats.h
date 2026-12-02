// PC statistics from Windows itself: CPU, memory, disks, network, uptime, GPUs.
#pragma once
#include "common.h"
#include <atomic>
#include <deque>
#include <dxgi.h>
#include <map>
#include <memory>
#include <pdh.h>

constexpr size_t HISTORY = 60;
using Series = std::deque<double>;

void Push(Series &s, double v);

// GPU page chart series
enum { S_3D, S_COPY, S_ENCODE, S_DECODE, S_MEM, S_TEMP, S_COUNT };

struct Gpu {
    std::wstring name;
    bool nvidia = false;
    double util = 0;          // busiest engine type, %
    double memUsed = 0;       // bytes
    double memTotal = 0;      // bytes
    int temp = -1;            // deg C, -1 = not available
    Series series[S_COUNT];
};

struct Disk {
    wchar_t letter;
    double used, total;
};

class Stats {
public:
    Stats();
    void Sample();            // call about once a second

    double cpu = 0, memPct = 0, memUsed = 0, memTotal = 0, down = 0, up = 0;
    unsigned long long uptime = 0;
    Series cpuHist, downHist, upHist;
    std::vector<Disk> disks;
    std::vector<Gpu> gpus;    // integrated GPU first, like Task Manager
    std::wstring cpuName;

private:
    struct Adapter { std::wstring luid; size_t gpu; };   // same-named adapters share a GPU
    struct IfState { DWORD in, out; unsigned long long totalIn, totalOut; };

    void SampleCpu();
    void SampleMemory();
    void SampleNetwork();
    void SampleDisks();
    void SampleGpus();
    void FindAdapters();

    unsigned long long prevIdle = 0, prevBusy = 0;
    bool haveCpu = false, haveNet = false;
    unsigned long long netAt = 0, netIn = 0, netOut = 0, diskAt = 0;
    std::map<DWORD, IfState> ifs;
    IDXGIFactory1 *factory = nullptr;
    std::vector<Adapter> adapters;
    std::vector<double> dedicatedTotal;                  // per gpus[i]
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER engineCounter = nullptr, dedicatedCounter = nullptr, sharedCounter = nullptr;
    std::shared_ptr<std::atomic<int>> nvTemp;            // written by the NVML thread
};

std::wstring FmtBytes(double n, int digits = 1);
std::wstring FmtRate(double n);
std::wstring FmtUptime(unsigned long long seconds);
