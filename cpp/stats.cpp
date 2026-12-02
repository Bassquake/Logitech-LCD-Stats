#include "stats.h"
#include <iphlpapi.h>
#include <pdhmsg.h>
#include <cwchar>
#include <cwctype>
#include <thread>

void Push(Series &s, double v)
{
    s.push_back(v);
    while (s.size() > HISTORY) s.pop_front();
}

static unsigned long long FileTime(const FILETIME &f)
{
    return (static_cast<unsigned long long>(f.dwHighDateTime) << 32) | f.dwLowDateTime;
}

static void ReplaceAll(std::wstring &s, const wchar_t *from, const wchar_t *to)
{
    size_t n = wcslen(from), m = wcslen(to);
    for (size_t p = s.find(from); p != std::wstring::npos; p = s.find(from, p + m))
        s.replace(p, n, to);
}

// Trim and collapse runs of spaces.
static std::wstring Squeeze(const std::wstring &s)
{
    std::wstring out;
    for (wchar_t c : s) {
        if (iswspace(c)) {
            if (!out.empty() && out.back() != L' ') out += L' ';
        } else {
            out += c;
        }
    }
    if (!out.empty() && out.back() == L' ') out.pop_back();
    return out;
}

static std::wstring RegString(HKEY key, const wchar_t *sub, const wchar_t *value)
{
    wchar_t buf[512];
    DWORD size = sizeof(buf);
    if (RegGetValueW(key, sub, value, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS) return L"";
    return buf;
}

// ---- NVIDIA temperature through NVML, the library behind nvidia-smi; it is installed with the driver.
// A query can take seconds (it may wake a sleeping laptop GPU), so it runs on its own thread.
static void NvmlThread(std::shared_ptr<std::atomic<int>> temp)
{
    HMODULE dll = LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) {
        wchar_t path[MAX_PATH];
        if (GetEnvironmentVariableW(L"ProgramW6432", path, MAX_PATH)) {
            std::wstring p = std::wstring(path) + L"\\NVIDIA Corporation\\NVSMI\\nvml.dll";
            dll = LoadLibraryExW(p.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        }
    }
    if (!dll) {
        Log("INFO", "nvml.dll not found, no NVIDIA temperature");
        return;
    }
    auto init = reinterpret_cast<int (*)()>(GetProcAddress(dll, "nvmlInit_v2"));
    auto handle = reinterpret_cast<int (*)(unsigned, void **)>(GetProcAddress(dll, "nvmlDeviceGetHandleByIndex_v2"));
    auto read = reinterpret_cast<int (*)(void *, int, unsigned *)>(GetProcAddress(dll, "nvmlDeviceGetTemperature"));
    if (!init || !handle || !read) {
        Log("WARNING", "nvml.dll is missing expected functions");
        return;
    }
    bool ready = false;
    int lastError = 0;
    for (;;) {
        int rc = ready ? 0 : init();
        ready = rc == 0;
        if (ready) {
            void *device = nullptr;
            unsigned t = 0;
            rc = handle(0, &device);
            if (rc == 0) rc = read(device, 0 /* NVML_TEMPERATURE_GPU */, &t);
            temp->store(rc == 0 ? static_cast<int>(t) : -1);
        }
        if (rc != 0 && rc != lastError) Log("WARNING", "NVML error %d", rc);
        lastError = rc;
        Sleep(3000);
    }
}

Stats::Stats() : nvTemp(std::make_shared<std::atomic<int>>(-1))
{
    std::wstring name = RegString(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                                  L"ProcessorNameString");
    ReplaceAll(name, L"(R)", L"");
    ReplaceAll(name, L"(TM)", L"");
    ReplaceAll(name, L"CPU", L"");
    cpuName = Squeeze(name);
    if (cpuName.empty()) cpuName = L"CPU";

    FindAdapters();
    if (PdhOpenQueryW(nullptr, 0, &query) == ERROR_SUCCESS) {
        PdhAddEnglishCounterW(query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &engineCounter);
        PdhAddEnglishCounterW(query, L"\\GPU Adapter Memory(*)\\Dedicated Usage", 0, &dedicatedCounter);
        PdhAddEnglishCounterW(query, L"\\GPU Adapter Memory(*)\\Shared Usage", 0, &sharedCounter);
        PdhCollectQueryData(query);
    }
    for (const Gpu &g : gpus)
        if (g.nvidia) {
            std::thread(NvmlThread, nvTemp).detach();
            break;
        }
}

// Adapters and their current LUIDs (which is what the GPU performance counters are named by) from DXGI.
// LUIDs change at every boot and driver restart, so this is repeated when DXGI says the list is stale.
void Stats::FindAdapters()
{
    if (factory) factory->Release();
    factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory)))) return;
    struct Found { std::wstring desc, luid; double vram; };
    std::vector<Found> found;
    IDXGIAdapter1 *adapter = nullptr;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) == S_OK; i++) {
        DXGI_ADAPTER_DESC1 d;
        if (SUCCEEDED(adapter->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
            !(d.VendorId == 0x1414 && d.DeviceId == 0x8c)) {      // skip Microsoft Basic Render Driver
            wchar_t luid[64];
            swprintf_s(luid, L"luid_0x%08x_0x%08x", static_cast<unsigned>(d.AdapterLuid.HighPart),
                       static_cast<unsigned>(d.AdapterLuid.LowPart));
            found.push_back({d.Description, luid, double(d.DedicatedVideoMemory)});
        }
        adapter->Release();
    }
    // integrated GPUs first
    std::stable_partition(found.begin(), found.end(),
                          [](const Found &f) { return f.desc.find(L"NVIDIA") == std::wstring::npos; });
    adapters.clear();
    for (const Found &f : found) {
        bool nvidia = f.desc.find(L"NVIDIA") != std::wstring::npos;
        std::wstring n = f.desc;
        ReplaceAll(n, L"NVIDIA ", L"");
        ReplaceAll(n, L"GeForce ", L"");
        ReplaceAll(n, L"(R)", L"");
        ReplaceAll(n, L" with Max-Q Design", L" Max-Q");
        n = Squeeze(n);
        size_t at = 0;
        while (at < gpus.size() && gpus[at].name != n) at++;
        if (at == gpus.size()) {     // new GPU (same-named adapters are merged; histories survive a re-scan)
            Gpu g;
            g.name = n;
            g.nvidia = nvidia;
            gpus.push_back(g);
            dedicatedTotal.push_back(f.vram);
        }
        adapters.push_back({f.luid, at});
    }
}

void Stats::Sample()
{
    SampleCpu();
    SampleMemory();
    SampleNetwork();
    uptime = GetTickCount64() / 1000;
    if (!diskAt || GetTickCount64() - diskAt > 30000) {
        diskAt = GetTickCount64();
        SampleDisks();
    }
    SampleGpus();
    Push(cpuHist, cpu);
    Push(downHist, down);
    Push(upHist, up);
}

void Stats::SampleCpu()
{
    FILETIME idle, kernel, user;
    if (!GetSystemTimes(&idle, &kernel, &user)) return;
    unsigned long long i = FileTime(idle), t = FileTime(kernel) + FileTime(user);   // kernel includes idle
    if (haveCpu && t > prevBusy)
        cpu = std::max(0.0, std::min(100.0, 100.0 * (1.0 - double(i - prevIdle) / double(t - prevBusy))));
    prevIdle = i;
    prevBusy = t;
    haveCpu = true;
}

void Stats::SampleMemory()
{
    MEMORYSTATUSEX m = {sizeof(m)};
    if (!GlobalMemoryStatusEx(&m)) return;
    memTotal = double(m.ullTotalPhys);
    memUsed = double(m.ullTotalPhys - m.ullAvailPhys);
    memPct = m.dwMemoryLoad;
}

void Stats::SampleDisks()
{
    disks.clear();
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; i++) {
        if (!(mask & (1u << i))) continue;
        wchar_t root[] = {wchar_t(L'A' + i), L':', L'\\', 0};
        if (GetDriveTypeW(root) != DRIVE_FIXED) continue;
        ULARGE_INTEGER total, free;
        if (GetDiskFreeSpaceExW(root, nullptr, &total, &free) && total.QuadPart)
            disks.push_back({root[0], double(total.QuadPart - free.QuadPart), double(total.QuadPart)});
    }
}

void Stats::SampleNetwork()
{
    ULONG size = 0;
    GetIfTable(nullptr, &size, FALSE);
    if (!size) return;
    std::vector<unsigned char> buf(size);
    MIB_IFTABLE *table = reinterpret_cast<MIB_IFTABLE *>(buf.data());
    if (GetIfTable(table, &size, FALSE) != NO_ERROR) return;
    unsigned long long totalIn = 0, totalOut = 0;
    for (DWORD i = 0; i < table->dwNumEntries; i++) {
        const MIB_IFROW &r = table->table[i];
        // skip loopback, tunnels and interfaces that are not operational
        if (r.dwType == 24 || r.dwType == 131 || (r.dwOperStatus != 4 && r.dwOperStatus != 5)) continue;
        auto it = ifs.find(r.dwIndex);
        if (it == ifs.end()) it = ifs.insert({r.dwIndex, {r.dwInOctets, r.dwOutOctets, 0, 0}}).first;
        IfState &s = it->second;
        s.totalIn += DWORD(r.dwInOctets - s.in);       // 32-bit counters wrap every 4GB
        s.totalOut += DWORD(r.dwOutOctets - s.out);
        s.in = r.dwInOctets;
        s.out = r.dwOutOctets;
        totalIn += s.totalIn;
        totalOut += s.totalOut;
    }
    unsigned long long now = GetTickCount64();
    if (haveNet && now > netAt) {
        double dt = (now - netAt) / 1000.0;
        down = totalIn > netIn ? (totalIn - netIn) / dt : 0;
        up = totalOut > netOut ? (totalOut - netOut) / dt : 0;
    }
    netAt = now;
    netIn = totalIn;
    netOut = totalOut;
    haveNet = true;
}

// Calls fn(lower-cased instance name, value) for every instance of a wildcard counter.
template <typename Fn> static void ForEachInstance(PDH_HCOUNTER counter, Fn fn)
{
    if (!counter) return;
    DWORD size = 0, count = 0;
    PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &size, &count, nullptr);
    if (!size) return;
    std::vector<unsigned char> buf(size);
    auto *items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W *>(buf.data());
    if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &size, &count, items) != ERROR_SUCCESS) return;
    for (DWORD i = 0; i < count; i++) {
        std::wstring name = items[i].szName ? items[i].szName : L"";
        for (wchar_t &c : name) c = towlower(c);
        DWORD status = items[i].FmtValue.CStatus;
        bool valid = status == PDH_CSTATUS_VALID_DATA || status == PDH_CSTATUS_NEW_DATA;
        fn(name, valid ? items[i].FmtValue.doubleValue : 0.0);
    }
}

// "...luid_0x00000000_0x0000f37a_phys_0..." -> "luid_0x00000000_0x0000f37a"
static std::wstring LuidOf(const std::wstring &name)
{
    size_t a = name.find(L"luid");
    if (a == std::wstring::npos) return L"";
    size_t b = name.find(L"_phys", a);
    return name.substr(a, b == std::wstring::npos ? b : b - a);
}

void Stats::SampleGpus()
{
    struct Load {
        std::map<std::wstring, double> engines;   // engine type -> % summed over processes
        double dedicated = 0, shared = 0;
    };
    std::map<std::wstring, Load> load;            // by LUID
    if (!factory || !factory->IsCurrent()) FindAdapters();
    if (query && PdhCollectQueryData(query) == ERROR_SUCCESS) {
        ForEachInstance(engineCounter, [&](const std::wstring &name, double v) {
            std::wstring luid = LuidOf(name);
            size_t t = name.rfind(L"engtype_");
            if (luid.empty() || t == std::wstring::npos) return;
            double &sum = load[luid].engines[name.substr(t + 8)];
            sum = std::min(100.0, sum + v);
        });
        ForEachInstance(dedicatedCounter, [&](const std::wstring &name, double v) { load[LuidOf(name)].dedicated = v; });
        ForEachInstance(sharedCounter, [&](const std::wstring &name, double v) { load[LuidOf(name)].shared = v; });
    }
    for (size_t i = 0; i < gpus.size(); i++) {
        std::map<std::wstring, double> engines;
        double used = 0, shared = 0;
        for (const Adapter &a : adapters) {
            if (a.gpu != i) continue;
            const Load &l = load[a.luid];
            for (const auto &e : l.engines) engines[e.first] = std::max(engines[e.first], e.second);
            used = std::max(used, l.dedicated);
            shared = std::max(shared, l.shared);
        }
        Gpu &g = gpus[i];
        g.util = 0;
        for (const auto &e : engines) g.util = std::max(g.util, e.second);
        g.memTotal = dedicatedTotal[i];
        if (g.memTotal <= 512.0 * 1048576) {      // integrated: uses system RAM (Windows shares up to half of it)
            used += shared;
            g.memTotal = memTotal / 2;
        }
        g.memUsed = used;
        g.temp = g.nvidia ? nvTemp->load() : -1;
        Push(g.series[S_3D], engines[L"3d"]);
        Push(g.series[S_COPY], engines[L"copy"]);
        Push(g.series[S_ENCODE], engines[L"videoencode"]);
        Push(g.series[S_DECODE], engines[L"videodecode"]);
        Push(g.series[S_MEM], g.memTotal ? 100.0 * g.memUsed / g.memTotal : 0);
        if (g.temp >= 0) Push(g.series[S_TEMP], g.temp);
    }
}

std::wstring FmtBytes(double n, int digits)
{
    static const wchar_t *units[] = {L"B", L"KB", L"MB", L"GB", L"TB"};
    int u = 0;
    while (n >= 1024 && u < 4) {
        n /= 1024;
        u++;
    }
    wchar_t buf[32];
    swprintf_s(buf, L"%.*f %s", u ? digits : 0, n, units[u]);
    return buf;
}

std::wstring FmtRate(double n)
{
    return FmtBytes(n, n >= 1024 * 1024 ? 1 : 0) + L"/s";
}

std::wstring FmtUptime(unsigned long long s)
{
    wchar_t buf[48];
    unsigned long long d = s / 86400, h = s % 86400 / 3600, m = s % 3600 / 60;
    if (d) swprintf_s(buf, L"%llud %lluh %llum", d, h, m);
    else swprintf_s(buf, L"%lluh %llum", h, m);
    return buf;
}
