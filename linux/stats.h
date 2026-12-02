// PC statistics from /proc and /sys: CPU, memory, disks, network, uptime, temperatures, GPUs.
#pragma once
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

constexpr size_t HISTORY = 60;
using Series = std::deque<double>;

void Push(Series &s, double v);

// GPU page chart series
enum { S_3D, S_COPY, S_ENCODE, S_DECODE, S_MEM, S_TEMP, S_COUNT };

struct Gpu {
    std::string name;
    std::string driver;       // kernel driver
    std::string pci;          // PCI slot ("0000:00:02.0") or platform device name
    std::string device;       // sysfs device directory
    unsigned vendor = 0;      // PCI vendor id, 0 for system-on-chip GPUs
    double util = -1;         // busiest engine, %; -1 = not available
    double memUsed = 0;       // bytes
    double memTotal = 0;      // bytes; 0 = not available
    int temp = -1;            // deg C, -1 = not available
    bool sawEngines = false;  // the driver has reported per-process engine times
    bool sawMemory = false;
    Series series[S_COUNT];
};

struct Disk {
    std::string mount;
    double used, total;
};

struct NvidiaReading;         // filled by the nvidia-smi thread

class Stats {
public:
    Stats();
    void Sample();            // call about once a second

    double cpu = 0, memPct = 0, memUsed = 0, memTotal = 0, down = 0, up = 0;
    int cpuTemp = -1;
    unsigned long long uptime = 0;
    Series cpuHist, downHist, upHist;
    std::vector<Disk> disks;
    std::vector<Gpu> gpus;    // integrated GPU first
    std::string cpuName;

private:
    void SampleCpu();
    void SampleMemory();
    void SampleNetwork();
    void SampleDisks();
    void SampleGpus();
    void FindGpus();
    void FindCpuTemp();

    unsigned long long prevIdle = 0, prevTotal = 0;
    bool haveCpu = false, haveNet = false;
    double netAt = 0, diskAt = -1000, fdAt = 0;
    unsigned long long netIn = 0, netOut = 0;
    std::string cpuTempPath;
    // last engine time of every (GPU, DRM client, engine)
    std::map<std::string, std::pair<unsigned long long, unsigned long long>> engineLast;
    std::shared_ptr<NvidiaReading> nvidia;
};

std::string FmtBytes(double n, int digits = 1);
std::string FmtRate(double n);
std::string FmtUptime(unsigned long long seconds);
