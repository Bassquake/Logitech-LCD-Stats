"""PC statistics via ctypes only (no psutil): CPU, memory, disks, network, uptime, optional NVIDIA GPU."""
import ctypes
import string
import subprocess
import time
from ctypes import wintypes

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
        self.gpu = None            # dict(name, util, temp, mem_used, mem_total) or None
        self._cpu_prev = None
        self._net_prev = None      # (time, total in, total out)
        self._if = {}              # per-interface 32-bit counters, unwrapped
        self._disk_at = self._gpu_at = 0.0
        self._gpu_ok = True

    def sample(self):
        self._sample_cpu()
        self._sample_mem()
        self._sample_net()
        self.uptime = k32.GetTickCount64() // 1000
        now = time.monotonic()
        if now - self._disk_at > 30:
            self._disk_at = now
            self._sample_disks()
        if self._gpu_ok and now - self._gpu_at > 2:
            self._gpu_at = now
            self._sample_gpu()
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

    def _sample_gpu(self):
        try:
            out = subprocess.run(
                ['nvidia-smi', '--query-gpu=name,utilization.gpu,temperature.gpu,memory.used,memory.total',
                 '--format=csv,noheader,nounits'], capture_output=True, text=True, timeout=5,
                creationflags=0x08000000).stdout.strip().splitlines()[0]   # CREATE_NO_WINDOW
            name, util, temp, mu, mt = [x.strip() for x in out.split(',')]
            self.gpu = {'name': name.replace('NVIDIA ', '').replace('GeForce ', ''), 'util': int(util),
                        'temp': int(temp), 'mem_used': int(mu) * 2**20, 'mem_total': int(mt) * 2**20}
        except (OSError, ValueError, IndexError, subprocess.SubprocessError):
            self.gpu, self._gpu_ok = None, False   # no NVIDIA GPU / nvidia-smi: stop trying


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
