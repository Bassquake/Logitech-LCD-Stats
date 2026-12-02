// GPU sources:
//   NVIDIA (proprietary driver)  nvidia-smi: load, temperature, memory, encoder/decoder
//   AMD (amdgpu)                 sysfs: load, memory, temperature
//   Intel, AMD, Raspberry Pi and other DRM drivers
//                                per-process engine times in /proc/<pid>/fdinfo (kernel 5.19+). Only the
//                                processes this user may inspect are counted.
#include "stats.h"
#include "common.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sys/statvfs.h>
#include <thread>
#include <time.h>
#include <unistd.h>

void Push(Series &s, double v)
{
    s.push_back(v);
    while (s.size() > HISTORY) s.pop_front();
}

static double Now()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static bool StartsWith(const std::string &s, const char *prefix) { return s.compare(0, strlen(prefix), prefix) == 0; }

static void ReplaceAll(std::string &s, const std::string &from, const std::string &to)
{
    for (size_t p = s.find(from); p != std::string::npos; p = s.find(from, p + to.size()))
        s.replace(p, from.size(), to);
}

// Trim and collapse runs of spaces.
static std::string Squeeze(const std::string &s)
{
    std::string out;
    for (char c : Trim(s))
        if (c != ' ' || out.back() != ' ') out += c;
    return out;
}

static std::string LinkName(const std::string &path)
{
    char buf[512];
    ssize_t n = readlink(path.c_str(), buf, sizeof(buf) - 1);
    return n > 0 ? BaseName(std::string(buf, size_t(n))) : "";
}

static std::string CpuName()
{
    std::string info = ReadFile(Sys("/proc/cpuinfo")), name;
    for (const std::string &line : Split(info, '\n'))
        if (StartsWith(line, "model name")) {
            size_t p = line.find(':');
            if (p != std::string::npos) name = line.substr(p + 1);
            break;
        }
    if (name.empty()) name = ReadFile(Sys("/proc/device-tree/model"));   // arm64 boards
    ReplaceAll(name, "(R)", "");
    ReplaceAll(name, "(TM)", "");
    ReplaceAll(name, "CPU", "");
    name = Squeeze(std::string(name.c_str()));
    if (name.empty()) {
        long n = sysconf(_SC_NPROCESSORS_ONLN);
        name = "CPU (" + std::to_string(n) + " cores)";
    }
    return name;
}

void Stats::FindCpuTemp()
{
    const std::string hw = Sys("/sys/class/hwmon");
    for (const char *want : {"coretemp", "k10temp", "zenpower", "cpu_thermal", "soc_thermal"})
        for (const std::string &d : ListDir(hw))
            if (Trim(ReadFile(hw + "/" + d + "/name")) == want) {
                cpuTempPath = hw + "/" + d + "/temp1_input";
                return;
            }
    const std::string th = Sys("/sys/class/thermal");
    for (const std::string &d : ListDir(th)) {
        std::string type = Trim(ReadFile(th + "/" + d + "/type"));
        if (type.find("cpu") != std::string::npos || type == "x86_pkg_temp" || type.find("soc") != std::string::npos) {
            cpuTempPath = th + "/" + d + "/temp";
            return;
        }
    }
}

// ---- NVIDIA through nvidia-smi. It can take seconds to answer (it may wake a sleeping laptop GPU), so it
// runs on its own thread.
struct NvidiaCard {
    std::string pci, name;
    double util = -1, memUsed = 0, memTotal = 0, enc = -1, dec = -1;
    int temp = -1;
};

struct NvidiaReading {
    std::mutex m;
    std::vector<NvidiaCard> cards;
};

static double Field(const std::string &s)
{
    char *end = nullptr;
    double v = strtod(s.c_str(), &end);
    return end == s.c_str() ? -1 : v;      // "[N/A]", "-"
}

static std::vector<NvidiaCard> QueryNvidia()
{
    std::vector<NvidiaCard> cards;
    std::string out;
    if (!Capture({"nvidia-smi", "--query-gpu=pci.bus_id,name,utilization.gpu,temperature.gpu,memory.used,memory.total",
                  "--format=csv,noheader,nounits"}, out, 30))
        return cards;
    for (const std::string &line : Split(out, '\n')) {
        std::vector<std::string> f = Split(line, ',');
        if (f.size() < 6) continue;
        NvidiaCard c;
        c.pci = Trim(f[0]);                // "00000000:01:00.0" -> sysfs "0000:01:00.0"
        for (char &ch : c.pci) ch = char(tolower(ch));
        if (c.pci.size() > 12) c.pci = c.pci.substr(c.pci.size() - 12);
        c.name = Trim(f[1]);
        c.util = Field(f[2]);
        c.temp = int(Field(f[3]));
        c.memUsed = std::max(0.0, Field(f[4])) * 1048576;
        c.memTotal = std::max(0.0, Field(f[5])) * 1048576;
        cards.push_back(c);
    }
    if (!cards.empty() && Capture({"nvidia-smi", "dmon", "-c", "1", "-s", "u"}, out, 30)) {
        int enc = -1, dec = -1;
        for (const std::string &line : Split(out, '\n')) {
            std::vector<std::string> w;
            for (const std::string &part : Split(line, ' '))
                if (!part.empty() && part != "#") w.push_back(part);
            if (w.empty()) continue;
            if (w[0] == "gpu") {
                for (size_t i = 0; i < w.size(); i++) {
                    if (w[i] == "enc") enc = int(i);
                    if (w[i] == "dec") dec = int(i);
                }
            } else if (isdigit(static_cast<unsigned char>(w[0][0]))) {
                size_t i = size_t(atoi(w[0].c_str()));
                if (i >= cards.size()) continue;
                if (enc >= 0 && size_t(enc) < w.size()) cards[i].enc = Field(w[enc]);
                if (dec >= 0 && size_t(dec) < w.size()) cards[i].dec = Field(w[dec]);
            }
        }
    }
    return cards;
}

static void NvidiaThread(std::shared_ptr<NvidiaReading> reading)
{
    bool failed = false;
    for (;;) {
        std::vector<NvidiaCard> cards = QueryNvidia();
        if (cards.empty() && !failed) Log("WARNING", "nvidia-smi gave no reading");
        failed = cards.empty();
        {
            std::lock_guard<std::mutex> lock(reading->m);
            reading->cards = cards;
        }
        sleep(3);
    }
}

// ---- GPU discovery
static std::string PciName(unsigned vendor, unsigned device)
{
    char v[8], d[8];
    snprintf(v, sizeof(v), "%04x", vendor);
    snprintf(d, sizeof(d), "%04x", device);
    for (const char *path : {"/usr/share/hwdata/pci.ids", "/usr/share/misc/pci.ids", "/usr/share/pci.ids"}) {
        FILE *f = fopen(Sys(path).c_str(), "re");
        if (!f) continue;
        char line[512];
        bool inVendor = false;
        std::string found;
        while (found.empty() && fgets(line, sizeof(line), f)) {
            if (line[0] == '#' || line[0] == '\n') continue;
            if (line[0] != '\t') inVendor = strncmp(line, v, 4) == 0;
            else if (inVendor && line[1] != '\t' && strncmp(line + 1, d, 4) == 0) found = Trim(line + 5);
        }
        fclose(f);
        if (!found.empty()) {   // "WhiskeyLake-S GT2 [UHD Graphics 630]" -> "UHD Graphics 630"
            size_t a = found.rfind('['), b = found.rfind(']');
            if (a != std::string::npos && b != std::string::npos && b > a) found = found.substr(a + 1, b - a - 1);
            return found;
        }
    }
    return "";
}

static std::string TidyGpuName(std::string n)
{
    for (const char *junk : {"NVIDIA ", "GeForce ", "(R)", "(TM)"}) ReplaceAll(n, junk, "");
    ReplaceAll(n, " with Max-Q Design", " Max-Q");
    return Squeeze(n);
}

void Stats::FindGpus()
{
    const std::string drm = Sys("/sys/class/drm");
    for (const std::string &card : ListDir(drm)) {
        if (!StartsWith(card, "card") || card.find('-') != std::string::npos) continue;   // connectors
        Gpu g;
        g.device = drm + "/" + card + "/device";
        g.driver = LinkName(g.device + "/driver");
        g.pci = LinkName(g.device);
        std::string vendor = ReadFile(g.device + "/vendor");
        if (!vendor.empty()) g.vendor = unsigned(strtoul(vendor.c_str(), nullptr, 16));
        const bool pcGpu = g.vendor == 0x8086 || g.vendor == 0x10de || g.vendor == 0x1002;
        bool socGpu = false;
        for (const char *d : {"v3d", "panfrost", "panthor", "lima", "msm", "etnaviv", "tegra", "asahi"})
            socGpu |= g.driver == d;
        if (!pcGpu && !socGpu) continue;       // display-only, virtual and BMC devices
        std::string name = Trim(ReadFile(g.device + "/product_name"));
        if (name.empty() && pcGpu)
            name = PciName(g.vendor, unsigned(strtoul(ReadFile(g.device + "/device").c_str(), nullptr, 16)));
        const char *maker = g.vendor == 0x8086 ? "Intel" : g.vendor == 0x10de ? "NVIDIA" : "AMD";
        if (name.empty()) name = pcGpu ? std::string(maker) + " graphics" : g.driver + " GPU";
        else if (pcGpu && g.vendor != 0x10de && name.find(maker) == std::string::npos) name = std::string(maker) + " " + name;
        g.name = TidyGpuName(name);
        gpus.push_back(g);
    }
    bool hasNvidia = false;
    for (const Gpu &g : gpus) hasNvidia |= g.vendor == 0x10de;
    if (InPath("nvidia-smi") && (hasNvidia || gpus.empty())) {
        nvidia = std::make_shared<NvidiaReading>();
        std::vector<NvidiaCard> first = QueryNvidia();
        nvidia->cards = first;
        if (!hasNvidia)   // e.g. a container or WSL: no DRM node, but the driver tools work
            for (const NvidiaCard &c : first) {
                Gpu g;
                g.vendor = 0x10de;
                g.driver = "nvidia";
                g.pci = c.pci;
                g.name = TidyGpuName(c.name);
                gpus.push_back(g);
            }
        std::thread(NvidiaThread, nvidia).detach();
    }
    // integrated GPUs first
    std::stable_partition(gpus.begin(), gpus.end(), [](const Gpu &g) { return g.vendor != 0x10de; });
}

Stats::Stats()
{
    cpuName = CpuName();
    FindCpuTemp();
    FindGpus();
}

void Stats::Sample()
{
    SampleCpu();
    SampleMemory();
    SampleNetwork();
    double v;
    if (ReadNumber(Sys("/proc/uptime"), v)) uptime = static_cast<unsigned long long>(v);
    cpuTemp = !cpuTempPath.empty() && ReadNumber(cpuTempPath, v) ? int(std::lround(v / 1000)) : -1;
    if (Now() - diskAt > 30) {
        diskAt = Now();
        SampleDisks();
    }
    SampleGpus();
    Push(cpuHist, cpu);
    Push(downHist, down);
    Push(upHist, up);
}

void Stats::SampleCpu()
{
    std::string s = ReadFile(Sys("/proc/stat"));
    unsigned long long v[8] = {};
    if (sscanf(s.c_str(), "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5],
               &v[6], &v[7]) < 4)
        return;
    unsigned long long idle = v[3] + v[4], total = 0;   // idle + iowait
    for (unsigned long long x : v) total += x;
    if (haveCpu && total > prevTotal)
        cpu = std::max(0.0, std::min(100.0, 100.0 * (1.0 - double(idle - prevIdle) / double(total - prevTotal))));
    prevIdle = idle;
    prevTotal = total;
    haveCpu = true;
}

void Stats::SampleMemory()
{
    double total = 0, available = 0;
    for (const std::string &line : Split(ReadFile(Sys("/proc/meminfo")), '\n')) {
        unsigned long long kb;
        if (sscanf(line.c_str(), "MemTotal: %llu", &kb) == 1) total = kb * 1024.0;
        if (sscanf(line.c_str(), "MemAvailable: %llu", &kb) == 1) available = kb * 1024.0;
    }
    memTotal = total;
    memUsed = total - available;
    memPct = total > 0 ? 100 * memUsed / total : 0;
}

void Stats::SampleDisks()
{
    disks.clear();
    std::set<std::string> seen;
    for (const std::string &line : Split(ReadFile(Sys("/proc/mounts")), '\n')) {
        std::vector<std::string> f = Split(line, ' ');
        if (f.size() < 3) continue;
        const std::string &dev = f[0], &type = f[2];
        std::string mount = f[1];
        ReplaceAll(mount, "\\040", " ");
        bool real = (StartsWith(dev, "/dev/") && !StartsWith(dev, "/dev/loop")) || type == "zfs";
        if (!real || type == "squashfs" || type == "iso9660" || StartsWith(mount, "/boot") || StartsWith(mount, "/snap"))
            continue;
        if (!seen.insert(dev).second) continue;     // bind mounts and btrfs subvolumes
        struct statvfs s;
        if (statvfs(mount.c_str(), &s) || !s.f_blocks) continue;
        double free = double(s.f_bavail) * s.f_frsize, used = double(s.f_blocks - s.f_bfree) * s.f_frsize;
        disks.push_back({mount, used, used + free});   // like df: space reserved for root is left out
    }
    std::sort(disks.begin(), disks.end(), [](const Disk &a, const Disk &b) { return a.mount < b.mount; });
}

void Stats::SampleNetwork()
{
    const std::string net = Sys("/sys/class/net");
    unsigned long long physIn = 0, physOut = 0, allIn = 0, allOut = 0;
    bool physical = false;
    for (const std::string &line : Split(ReadFile(Sys("/proc/net/dev")), '\n')) {
        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string name = Trim(line.substr(0, colon));
        unsigned long long v[9] = {};
        if (name == "lo" || sscanf(line.c_str() + colon + 1, "%llu %llu %llu %llu %llu %llu %llu %llu %llu", &v[0],
                                   &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8]) < 9)
            continue;
        allIn += v[0];
        allOut += v[8];
        if (access((net + "/" + name + "/device").c_str(), F_OK) == 0) {   // not a bridge, VPN, container...
            physical = true;
            physIn += v[0];
            physOut += v[8];
        }
    }
    unsigned long long in = physical ? physIn : allIn, out = physical ? physOut : allOut;
    double now = Now();
    if (haveNet && now > netAt) {
        down = in > netIn ? (in - netIn) / (now - netAt) : 0;
        up = out > netOut ? (out - netOut) / (now - netAt) : 0;
    }
    netAt = now;
    netIn = in;
    netOut = out;
    haveNet = true;
}

namespace {

struct Client {                    // one DRM client from fdinfo
    std::string driver, pci, id;
    std::map<std::string, unsigned long long> ns, cycles, totalCycles;
    std::map<std::string, double> capacity;
    double memory = 0;
    bool hasMemory = false;
};

bool ParseFdinfo(const std::string &text, Client &c)
{
    if (text.find("drm-driver:") == std::string::npos) return false;
    double resident = 0, legacy = 0;
    bool hasResident = false;
    for (const std::string &line : Split(text, '\n')) {
        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string key = line.substr(0, colon), value = Trim(line.substr(colon + 1));
        unsigned long long n = strtoull(value.c_str(), nullptr, 10);
        double bytes = double(n) * (value.find("MiB") != std::string::npos   ? 1048576.0
                                    : value.find("KiB") != std::string::npos ? 1024.0
                                                                             : 1.0);
        if (key == "drm-driver") c.driver = value;
        else if (key == "drm-pdev") c.pci = value;
        else if (key == "drm-client-id") c.id = value;
        else if (StartsWith(key, "drm-engine-capacity-")) c.capacity[key.substr(20)] = double(n);
        else if (StartsWith(key, "drm-engine-")) c.ns[key.substr(11)] = n;
        else if (StartsWith(key, "drm-total-cycles-")) c.totalCycles[key.substr(17)] = n;
        else if (StartsWith(key, "drm-cycles-")) c.cycles[key.substr(11)] = n;
        else if (StartsWith(key, "drm-resident-")) resident += bytes, hasResident = true;
        else if (StartsWith(key, "drm-memory-")) legacy += bytes, c.hasMemory = true;
    }
    if (hasResident) c.memory = resident, c.hasMemory = true;
    else c.memory = legacy;
    return true;
}

// engine name used by a driver -> chart series (-1: counts towards the overall load only)
int SeriesOf(const std::string &e)
{
    if (e == "render" || e == "gfx" || e == "rcs" || e == "fragment" || e == "gpu") return S_3D;
    if (e == "copy" || e == "dma" || e == "bcs") return S_COPY;
    if (StartsWith(e, "enc")) return S_ENCODE;
    if (StartsWith(e, "dec") || e == "video" || e == "vcs") return S_DECODE;   // Intel's media engine does both
    return -1;
}

}  // namespace

void Stats::SampleGpus()
{
    // 1. every DRM client this user can see
    std::map<std::string, Client> clients;      // by GPU + client id: several fds can refer to one client
    bool wanted = false;
    for (const Gpu &g : gpus) wanted |= g.vendor != 0x10de;
    if (wanted)
        for (const std::string &pid : ListDir(Sys("/proc"))) {
            if (!isdigit(static_cast<unsigned char>(pid[0]))) continue;
            const std::string base = Sys("/proc/" + pid);
            for (const std::string &fd : ListDir(base + "/fd")) {
                char target[64];
                ssize_t n = readlink((base + "/fd/" + fd).c_str(), target, sizeof(target) - 1);
                if (n < 9 || strncmp(target, "/dev/dri/", 9)) continue;
                Client c;
                if (!ParseFdinfo(ReadFile(base + "/fdinfo/" + fd), c)) continue;
                clients[(c.pci.empty() ? c.driver : c.pci) + "/" + (c.id.empty() ? pid + "." + fd : c.id)] = c;
            }
        }
    double now = Now(), elapsed = fdAt > 0 ? now - fdAt : 0;
    fdAt = now;

    // 2. engine load per GPU since the last sample
    std::map<std::string, std::pair<unsigned long long, unsigned long long>> last;
    for (Gpu &g : gpus) {
        std::map<std::string, double> engines;  // engine -> %
        double memory = 0;
        for (const auto &entry : clients) {
            const Client &c = entry.second;
            if (!(c.pci.empty() ? c.driver == g.driver : c.pci == g.pci)) continue;
            auto capacity = [&](const std::string &e) {
                auto it = c.capacity.find(e);
                return it != c.capacity.end() && it->second > 0 ? it->second : 1.0;
            };
            for (const auto &e : c.ns) {
                g.sawEngines = true;
                const std::string key = entry.first + "/" + e.first;
                auto before = engineLast.find(key);
                if (before != engineLast.end() && elapsed > 0 && e.second >= before->second.first)
                    engines[e.first] += (e.second - before->second.first) / (elapsed * 1e9) * 100 / capacity(e.first);
                last[key] = {e.second, 0};
            }
            for (const auto &e : c.cycles) {    // the xe driver reports cycles instead of time
                auto total = c.totalCycles.find(e.first);
                if (total == c.totalCycles.end()) continue;
                g.sawEngines = true;
                const std::string key = entry.first + "/" + e.first;
                auto before = engineLast.find(key);
                if (before != engineLast.end() && total->second > before->second.second && e.second >= before->second.first)
                    engines[e.first] += double(e.second - before->second.first) /
                                        double(total->second - before->second.second) * 100 / capacity(e.first);
                last[key] = {e.second, total->second};
            }
            if (c.hasMemory) memory += c.memory, g.sawMemory = true;
        }
        for (auto &e : engines) e.second = std::min(100.0, e.second);

        double load[S_COUNT];
        std::fill(load, load + S_COUNT, -1.0);
        g.util = -1;
        g.memUsed = g.memTotal = 0;
        g.temp = -1;
        if (g.sawEngines) {
            g.util = 0;
            for (int s : {S_3D, S_COPY, S_ENCODE, S_DECODE}) load[s] = 0;
            for (const auto &e : engines) {
                g.util = std::max(g.util, e.second);
                int s = SeriesOf(e.first);
                if (s >= 0) load[s] = std::max(load[s], e.second);
            }
            if (g.driver == "i915" || g.driver == "xe") load[S_ENCODE] = -1;   // shown under video decode
        }

        if (g.vendor == 0x10de && nvidia) {
            std::lock_guard<std::mutex> lock(nvidia->m);
            for (const NvidiaCard &c : nvidia->cards) {
                if (c.pci != g.pci && nvidia->cards.size() > 1) continue;
                g.util = c.util;
                g.temp = c.temp;
                g.memUsed = c.memUsed;
                g.memTotal = c.memTotal;
                load[S_3D] = c.util;
                load[S_ENCODE] = c.enc;
                load[S_DECODE] = c.dec;
                break;
            }
        } else {
            double v, total, used;
            if (ReadNumber(g.device + "/gpu_busy_percent", v)) {      // amdgpu
                g.util = v;
                if (load[S_3D] < 0) load[S_3D] = v;
            }
            if (ReadNumber(g.device + "/mem_info_vram_total", total) &&
                ReadNumber(g.device + "/mem_info_vram_used", used)) {
                g.memTotal = total;
                g.memUsed = used;
                double gtt, gttUsed;
                if (total <= 1024.0 * 1048576 && ReadNumber(g.device + "/mem_info_gtt_total", gtt) &&
                    ReadNumber(g.device + "/mem_info_gtt_used", gttUsed)) {   // APU: mostly system memory
                    g.memTotal += gtt;
                    g.memUsed += gttUsed;
                }
            } else if (g.sawMemory) {       // integrated: memory held by this user's programs, of half the RAM
                g.memUsed = memory;
                g.memTotal = memTotal / 2;
            }
            for (const std::string &h : ListDir(g.device + "/hwmon"))
                if (ReadNumber(g.device + "/hwmon/" + h + "/temp1_input", v)) {
                    g.temp = int(std::lround(v / 1000));
                    break;
                }
        }
        if (g.memTotal > 0) load[S_MEM] = 100 * g.memUsed / g.memTotal;
        if (g.temp >= 0) load[S_TEMP] = g.temp;
        for (int s = 0; s < S_COUNT; s++) {
            if (load[s] >= 0) Push(g.series[s], load[s]);
            else g.series[s].clear();
        }
    }
    engineLast.swap(last);
}

std::string FmtBytes(double n, int digits)
{
    static const char *units[] = {"B", "KB", "MB", "GB", "TB"};
    int u = 0;
    while (n >= 1024 && u < 4) {
        n /= 1024;
        u++;
    }
    char buf[32];
    snprintf(buf, sizeof(buf), "%.*f %s", u ? digits : 0, n, units[u]);
    return buf;
}

std::string FmtRate(double n) { return FmtBytes(n, n >= 1024 * 1024 ? 1 : 0) + "/s"; }

std::string FmtUptime(unsigned long long s)
{
    char buf[64];
    unsigned long long d = s / 86400, h = s % 86400 / 3600, m = s % 3600 / 60;
    if (d) snprintf(buf, sizeof(buf), "%llud %lluh %llum", d, h, m);
    else snprintf(buf, sizeof(buf), "%lluh %llum", h, m);
    return buf;
}
