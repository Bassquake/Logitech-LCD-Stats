"""PC statistics via ctypes only (no psutil): CPU, memory, disks, network, uptime, optional NVIDIA GPU."""
import ctypes
import logging
import os
import string
import subprocess
import threading
import time
from ctypes import wintypes

log = logging.getLogger('stats.sysinfo')
k32 = ctypes.WinDLL('kernel32', use_last_error=True)
k32.GetTickCount64.restype = ctypes.c_uint64
iph = ctypes.WinDLL('iphlpapi')


class MEMSTATUS(ctypes.Structure):
    _fields_ = [('dwLength', wintypes.DWORD), ('dwMemoryLoad', wintypes.DWORD),
                ('ullTotalPhys', ctypes.c_uint64), ('ullAvailPhys', ctypes.c_uint64),
                ('ullTotalPageFile', ctypes.c_uint64), ('ullAvailPageFile', ctypes.c_uint64),
                ('ullTotalVirtual', ctypes.c_uint64), ('ullAvailVirtual', ctypes.c_uint64),
                ('ullAvailExtendedVirtual', ctypes.c_uint64)]


class MIB_IFROW(ctypes.Structure):
    _fields_ = [('wszName', ctypes.c_wchar * 256), ('dwIndex', wintypes.DWORD), ('dwType', wintypes.DWORD),
                ('dwMtu', wintypes.DWORD), ('dwSpeed', wintypes.DWORD), ('dwPhysAddrLen', wintypes.DWORD),
                ('bPhysAddr', ctypes.c_ubyte * 8), ('dwAdminStatus', wintypes.DWORD),
                ('dwOperStatus', wintypes.DWORD), ('dwLastChange', wintypes.DWORD),
                ('dwInOctets', wintypes.DWORD), ('dwInUcastPkts', wintypes.DWORD),
                ('dwInNUcastPkts', wintypes.DWORD), ('dwInDiscards', wintypes.DWORD),
                ('dwInErrors', wintypes.DWORD), ('dwInUnknownProtos', wintypes.DWORD),
                ('dwOutOctets', wintypes.DWORD), ('dwOutUcastPkts', wintypes.DWORD),
                ('dwOutNUcastPkts', wintypes.DWORD), ('dwOutDiscards', wintypes.DWORD),
                ('dwOutErrors', wintypes.DWORD), ('dwOutQLen', wintypes.DWORD),
                ('dwDescrLen', wintypes.DWORD), ('bDescr', ctypes.c_ubyte * 256)]


class PDH_ITEM(ctypes.Structure):
    _fields_ = [('name', ctypes.c_wchar_p), ('status', wintypes.DWORD), ('value', ctypes.c_double)]


def gpu_adapters():
    """{luid string as used by the GPU counters: (adapter name, dedicated video memory bytes)} from the DirectX registry key."""
    import winreg
    found = {}
    try:
        root = winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r'SOFTWARE\Microsoft\DirectX')
    except OSError:
        return found
    with root:
        for i in range(winreg.QueryInfoKey(root)[0]):
            try:
                with winreg.OpenKey(root, winreg.EnumKey(root, i)) as k:
                    desc = winreg.QueryValueEx(k, 'Description')[0]
                    luid = winreg.QueryValueEx(k, 'AdapterLuid')[0]
                    try:
                        mem = winreg.QueryValueEx(k, 'DedicatedVideoMemory')[0]
                    except OSError:
                        mem = 0
            except OSError:
                continue
            if 'Basic Render' in desc:
                continue
            found[f'luid_0x{luid >> 32:08x}_0x{luid & 0xFFFFFFFF:08x}'] = (desc, mem)
    return found


class GpuLoad:
    """Per-adapter GPU numbers from the 'GPU Engine' / 'GPU Adapter Memory' performance counters
    (what Task Manager shows)."""

    def __init__(self):
        self.pdh = ctypes.WinDLL('pdh')
        self.query = ctypes.c_void_p()
        self.ok = self.pdh.PdhOpenQueryW(None, 0, ctypes.byref(self.query)) == 0
        self.counters = {}
        if self.ok:
            for key, path in (('engine', r'\GPU Engine(*)\Utilization Percentage'),
                              ('dedicated', r'\GPU Adapter Memory(*)\Dedicated Usage'),
                              ('shared', r'\GPU Adapter Memory(*)\Shared Usage')):
                c = ctypes.c_void_p()
                if self.pdh.PdhAddEnglishCounterW(self.query, path, 0, ctypes.byref(c)) == 0:
                    self.counters[key] = c
            self.pdh.PdhCollectQueryData(self.query)

    def _array(self, key):
        counter = self.counters.get(key)
        if counter is None:
            return []
        size, count = wintypes.DWORD(0), wintypes.DWORD(0)
        self.pdh.PdhGetFormattedCounterArrayW(counter, 0x200, ctypes.byref(size), ctypes.byref(count), None)
        if not size.value:
            return []
        buf = ctypes.create_string_buffer(size.value)
        if self.pdh.PdhGetFormattedCounterArrayW(counter, 0x200, ctypes.byref(size), ctypes.byref(count),
                                                 buf) != 0:
            return []
        return [((it.name or '').lower(), it.value) for it in (PDH_ITEM * count.value).from_buffer(buf)]

    @staticmethod
    def _luid(name):
        try:
            return 'luid' + name.split('luid', 1)[1].split('_phys')[0]
        except IndexError:
            return None

    def read(self):
        """{luid: {'engines': {engine type: %}, 'dedicated': bytes, 'shared': bytes}}.
        Engine load is summed over processes (instances look like pid_1_luid_0x.._0x.._phys_0_eng_0_engtype_3d)."""
        if not self.ok or self.pdh.PdhCollectQueryData(self.query) != 0:
            return {}
        out = {}
        for name, v in self._array('engine'):
            luid = self._luid(name)
            if luid and 'engtype_' in name:
                eng = out.setdefault(luid, {}).setdefault('engines', {})
                et = name.rsplit('engtype_', 1)[1]
                eng[et] = min(100.0, eng.get(et, 0.0) + v)
        for key in ('dedicated', 'shared'):
            for name, v in self._array(key):
                luid = self._luid(name)
                if luid:
                    out.setdefault(luid, {})[key] = v
        return out


def _ft(ft):
    return (ft.dwHighDateTime << 32) | ft.dwLowDateTime


class Stats:
    """Call sample() about once a second; results are on the attributes."""

    HISTORY = 60

    def __init__(self):
        self.cpu = 0.0
        self.cpu_hist, self.net_down_hist, self.net_up_hist = [], [], []
        self.mem_pct, self.mem_used, self.mem_total = 0, 0, 0
        self.disks = []            # (letter, used_bytes, total_bytes)
        self.down = self.up = 0.0  # bytes/s
        self.uptime = 0
        self.gpu = None            # nvidia-smi: dict(name, util, temp, mem_used, mem_total) or None
        self.gpus = []             # [{name, util, temp or None}] for every adapter, integrated first
        self._gpu_load = GpuLoad()
        self._gpu_hist = {}
        self._adapters = gpu_adapters()
        self._cpu_prev = None
        self._net_prev = None      # (time, total in, total out)
        self._if = {}              # per-interface 32-bit counters, unwrapped
        self._disk_at = self._gpu_at = 0.0
        self.gpu_error = None
        self._gpu_busy = False

    def sample(self):
        self._sample_cpu()
        self._sample_mem()
        self._sample_net()
        self.uptime = k32.GetTickCount64() // 1000
        now = time.monotonic()
        if now - self._disk_at > 30:
            self._disk_at = now
            self._sample_disks()
        if now - self._gpu_at > 3:
            self._gpu_at = now
            self._sample_gpu()
        self._sample_gpus()
        for hist, v in ((self.cpu_hist, self.cpu), (self.net_down_hist, self.down), (self.net_up_hist, self.up)):
            hist.append(v)
            del hist[:-self.HISTORY]

    def _sample_cpu(self):
        idle, kern, user = wintypes.FILETIME(), wintypes.FILETIME(), wintypes.FILETIME()
        k32.GetSystemTimes(ctypes.byref(idle), ctypes.byref(kern), ctypes.byref(user))
        cur = (_ft(idle), _ft(kern) + _ft(user))   # kernel time includes idle
        if self._cpu_prev:
            di, dt = cur[0] - self._cpu_prev[0], cur[1] - self._cpu_prev[1]
            if dt > 0:
                self.cpu = max(0.0, min(100.0, 100.0 * (1 - di / dt)))
        self._cpu_prev = cur

    def _sample_mem(self):
        m = MEMSTATUS()
        m.dwLength = ctypes.sizeof(m)
        k32.GlobalMemoryStatusEx(ctypes.byref(m))
        self.mem_total, self.mem_used = m.ullTotalPhys, m.ullTotalPhys - m.ullAvailPhys
        self.mem_pct = m.dwMemoryLoad

    def _sample_disks(self):
        disks = []
        mask = k32.GetLogicalDrives()
        for i, letter in enumerate(string.ascii_uppercase):
            if not mask & (1 << i):
                continue
            root = letter + ':\\'
            if k32.GetDriveTypeW(root) != 3:   # fixed disks only
                continue
            free, total = ctypes.c_uint64(), ctypes.c_uint64()
            if k32.GetDiskFreeSpaceExW(root, None, ctypes.byref(total), ctypes.byref(free)) and total.value:
                disks.append((letter, total.value - free.value, total.value))
        self.disks = disks

    def _sample_net(self):
        size = wintypes.ULONG(0)
        iph.GetIfTable(None, ctypes.byref(size), False)
        buf = ctypes.create_string_buffer(size.value)
        if iph.GetIfTable(buf, ctypes.byref(size), False) != 0:
            return
        n = ctypes.c_uint32.from_buffer(buf).value
        rows = (MIB_IFROW * n).from_buffer(buf, 4)
        total_in = total_out = 0
        for r in rows:
            if r.dwType in (24, 131) or r.dwOperStatus not in (4, 5):   # loopback / tunnel / not operational
                continue
            # 32-bit counters wrap every 4GB: unwrap per interface
            last = self._if.get(r.dwIndex, (r.dwInOctets, r.dwOutOctets, 0, 0))
            ti = last[2] + (r.dwInOctets - last[0]) % 2**32
            to = last[3] + (r.dwOutOctets - last[1]) % 2**32
            self._if[r.dwIndex] = (r.dwInOctets, r.dwOutOctets, ti, to)
            total_in += ti
            total_out += to
        now = time.monotonic()
        if self._net_prev:
            dt = now - self._net_prev[0]
            if dt > 0:
                self.down = max(0.0, (total_in - self._net_prev[1]) / dt)
                self.up = max(0.0, (total_out - self._net_prev[2]) / dt)
        self._net_prev = (now, total_in, total_out)

    def _sample_gpus(self):
        """Every adapter: current load, plus 60 s histories (gpu['series'][key]) for the GPU page charts:
        3d, copy, encode, decode (%), mem (dedicated memory %), temp (deg C, NVIDIA only)."""
        load = self._gpu_load.read()
        gpus = {}
        for luid, (desc, vram) in self._adapters.items():   # the registry keeps stale entries: merge same-named
            nv = 'NVIDIA' in desc
            g = gpus.setdefault(desc, {'name': desc.replace('NVIDIA ', '').replace('GeForce ', '')
                                       .replace('(R)', '').replace(' with Max-Q Design', ' Max-Q').strip(), 'util': 0.0, 'nv': nv, 'engines': {},
                                       'mem_used': 0, 'mem_total': vram, 'shared': 0,
                                       'temp': self.gpu['temp'] if nv and self.gpu else None})
            cur = load.get(luid, {})
            for et, v in cur.get('engines', {}).items():
                g['engines'][et] = max(g['engines'].get(et, 0.0), v)
            g['mem_used'] = max(g['mem_used'], cur.get('dedicated', 0))
            g['shared'] = max(g['shared'], cur.get('shared', 0))
        for desc, g in gpus.items():
            e = g['engines']
            g['util'] = max(e.values(), default=0.0)
            if g['mem_total'] <= 512 * 2**20:   # integrated: uses system RAM (Windows shares up to half of it)
                g['mem_used'] += g['shared']
                g['mem_total'] = self.mem_total // 2
            mem_pct = 100.0 * g['mem_used'] / g['mem_total'] if g['mem_total'] else 0.0
            vals = {'3d': e.get('3d', 0.0), 'copy': e.get('copy', 0.0), 'encode': e.get('videoencode', 0.0),
                    'decode': e.get('videodecode', 0.0), 'mem': mem_pct, 'temp': g['temp']}
            series = self._gpu_hist.setdefault(desc, {})
            for key, v in vals.items():
                if v is not None:
                    h = series.setdefault(key, [])
                    h.append(v)
                    del h[:-self.HISTORY]
            g['series'] = series
        self.gpus = sorted(gpus.values(), key=lambda g: g['nv'])   # integrated GPU first, like Task Manager

    def _sample_gpu(self):
        """nvidia-smi can take seconds to answer (it wakes a sleeping laptop GPU), so query in a thread."""
        if self._gpu_busy:
            return
        self._gpu_busy = True
        threading.Thread(target=self._query_gpu, daemon=True).start()

    def _query_gpu(self):
        exe = os.path.join(os.environ.get('SystemRoot', r'C:\Windows'), 'System32', 'nvidia-smi.exe')
        if not os.path.exists(exe):
            exe = os.path.join(os.environ.get('ProgramFiles', ''), 'NVIDIA Corporation', 'NVSMI', 'nvidia-smi.exe')
        try:
            out = subprocess.run(
                [exe, '--query-gpu=name,utilization.gpu,temperature.gpu,memory.used,memory.total',
                 '--format=csv,noheader,nounits'], capture_output=True, text=True, timeout=30,
                creationflags=0x08000000).stdout.strip().splitlines()[0]   # CREATE_NO_WINDOW
            name, util, temp, mu, mt = [x.strip() for x in out.split(',')]
            self.gpu = {'name': name.replace('NVIDIA ', '').replace('GeForce ', ''), 'util': int(util),
                        'temp': int(temp), 'mem_used': int(mu) * 2**20, 'mem_total': int(mt) * 2**20}
            self.gpu_error = None
        except (OSError, ValueError, IndexError, subprocess.SubprocessError) as e:
            log.warning('nvidia-smi failed: %r', e)
            self.gpu, self.gpu_error = None, type(e).__name__
        finally:
            self._gpu_busy = False


def cpu_name():
    try:
        import winreg
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r'HARDWARE\DESCRIPTION\System\CentralProcessor\0') as k:
            name = winreg.QueryValueEx(k, 'ProcessorNameString')[0]
        return ' '.join(name.replace('(R)', '').replace('(TM)', '').replace('CPU', '').split())
    except OSError:
        return 'CPU'


def fmt_bytes(n, digits=1):
    for unit in ('B', 'KB', 'MB', 'GB', 'TB'):
        if n < 1024 or unit == 'TB':
            return f'{n:.0f} {unit}' if unit == 'B' else f'{n:.{digits}f} {unit}'
        n /= 1024


def fmt_rate(n):
    return fmt_bytes(n, 1 if n >= 1024 * 1024 else 0) + '/s'


def fmt_uptime(s):
    d, s = divmod(int(s), 86400)
    h, s = divmod(s, 3600)
    return f'{d}d {h}h {s // 60}m' if d else f'{h}h {s // 60}m'
