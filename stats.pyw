r"""Stats - PC stats applet for the 320x240 LCD (SpacePilot Pro / G19) via Logitech GamePanel LCD Manager.

Pages (Left/Right or Up/Down to switch): Stats, CPU history, Network history, Disks.

Log: %LOCALAPPDATA%\Stats\stats.log  (--debug logs button codes)
Preview without an LCD: python stats.pyw --preview out.png [page 0-3]
"""
import ctypes
import logging
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, 'lib'))  # Pillow installed beside the script (see install.cmd)
sys.path.insert(0, HERE)

from PIL import Image, ImageDraw, ImageFont  # noqa: E402

import lcd as L  # noqa: E402
import sysinfo  # noqa: E402

APP = 'Stats'
LOG_DIR = os.path.join(os.environ.get('LOCALAPPDATA', '.'), APP)
log = logging.getLogger('stats')

W, H = L.WIDTH, L.HEIGHT
BG_TOP, BG_BOT = (22, 30, 52), (6, 10, 20)
FG, DIM, TRACK = (245, 245, 245), (150, 165, 190), (40, 52, 80)
C_CPU, C_MEM, C_GPU = (80, 170, 255), (255, 190, 60), (120, 220, 130)
C_DOWN, C_UP = (80, 220, 160), (255, 120, 120)
PAGES = ['Stats', 'CPU', 'Network', 'Disks']


def _font(name, size):
    try:
        return ImageFont.truetype(os.path.join(os.environ['WINDIR'], 'Fonts', name), size)
    except OSError:
        return ImageFont.load_default()


F_MID, F_MIDB, F_SMALL, F_BIG = (_font('segoeui.ttf', 16), _font('segoeuib.ttf', 16),
                                 _font('segoeui.ttf', 12), _font('segoeuib.ttf', 44))


def to_bgra(img):
    r, g, b = img.convert('RGB').split()
    return Image.merge('RGBA', (b, g, r, Image.new('L', img.size, 255))).tobytes()


def level_color(pct):
    return (255, 90, 90) if pct >= 90 else (255, 190, 60) if pct >= 70 else None


def bar(d, x, y, w, h, pct, color):
    d.rounded_rectangle((x, y, x + w, y + h), h // 2, fill=TRACK)
    fw = int(w * max(0, min(100, pct)) / 100)
    if fw >= h:
        d.rounded_rectangle((x, y, x + fw, y + h), h // 2, fill=level_color(pct) or color)


def graph(d, box, series, color, vmax, fill=True):
    x0, y0, x1, y1 = box
    d.rectangle(box, fill=(12, 18, 34), outline=TRACK)
    for i in (1, 2, 3):   # gridlines
        y = y0 + (y1 - y0) * i // 4
        d.line([(x0 + 1, y), (x1 - 1, y)], fill=(28, 38, 62))
    n = len(series)
    if n < 2:
        return
    w, h = x1 - x0 - 2, y1 - y0 - 2
    step = w / (sysinfo.Stats.HISTORY - 1)
    pts = [(x1 - 1 - (n - 1 - i) * step, y1 - 1 - h * min(v, vmax) / vmax) for i, v in enumerate(series)]
    if fill:
        d.polygon(pts + [(pts[-1][0], y1 - 1), (pts[0][0], y1 - 1)], fill=tuple(c // 4 for c in color))
    d.line(pts, fill=color, width=2)


class App:
    def __init__(self):
        self.stats = sysinfo.Stats()
        self.cpu_name = sysinfo.cpu_name()
        self.page = 0
        self.dirty = True
        self.stats.sample()

    def key(self, bit):
        if bit in (L.BTN_RIGHT, L.BTN_DOWN, L.BTN_OK):
            self.page = (self.page + 1) % len(PAGES)
        elif bit in (L.BTN_LEFT, L.BTN_UP, L.BTN_CANCEL):
            self.page = (self.page - 1) % len(PAGES)
        else:
            return
        self.dirty = True

    def tick(self):
        self.stats.sample()
        self.dirty = True

    # ---- drawing
    def render(self):
        img = Image.new('RGB', (W, H))
        d = ImageDraw.Draw(img)
        for y in range(H):   # vertical gradient
            t = y / (H - 1)
            d.line([(0, y), (W, y)], fill=tuple(int(a + (b - a) * t) for a, b in zip(BG_TOP, BG_BOT)))
        self.header(d)
        [self.overview, self.cpu_page, self.net_page, self.disk_page][self.page](d)
        # page dots
        for i in range(len(PAGES)):
            x = W // 2 - len(PAGES) * 7 + i * 14 + 3
            d.ellipse((x, 228, x + 7, 235), fill=FG if i == self.page else TRACK)
        return to_bgra(img)

    def header(self, d):
        clock = time.strftime('%H:%M')
        d.text((W - 14 - d.textlength(clock, font=F_MID), 8), clock, font=F_MID, fill=DIM)
        d.text((14, 8), PAGES[self.page], font=F_MIDB, fill=FG)
        up = 'up ' + sysinfo.fmt_uptime(self.stats.uptime)
        d.text((W - 14 - d.textlength(clock, font=F_MID) - 12 - d.textlength(up, font=F_SMALL), 11), up,
               font=F_SMALL, fill=DIM)

    def meter(self, d, y, label, pct, color, detail):
        d.text((14, y), label, font=F_MIDB, fill=FG)
        d.text((W - 14 - d.textlength(f'{pct:.0f}%', font=F_MIDB), y), f'{pct:.0f}%', font=F_MIDB, fill=FG)
        d.text((70, y + 3), detail, font=F_SMALL, fill=DIM)
        bar(d, 14, y + 24, W - 28, 10, pct, color)

    def overview(self, d):
        s = self.stats
        self.meter(d, 30, 'CPU', s.cpu, C_CPU, self.cpu_name[:34])
        self.meter(d, 70, 'RAM', s.mem_pct, C_MEM,
                   f'{sysinfo.fmt_bytes(s.mem_used)} / {sysinfo.fmt_bytes(s.mem_total, 0)}')
        gpus = s.gpus[:2]
        if not gpus:
            d.text((14, 110), 'GPU', font=F_MIDB, fill=DIM)
            d.text((70, 113), 'no GPU found', font=F_SMALL, fill=DIM)
        for i, g in enumerate(gpus):
            temp = f"  {g['temp']}°C" if g['temp'] is not None else ''
            self.meter(d, 110 + i * 40, f'GPU {i}' if len(gpus) > 1 else 'GPU', g['util'], C_GPU,
                       g['name'][:32] + temp)
        d.text((14, 196), '↓ ' + sysinfo.fmt_rate(s.down), font=F_MID, fill=C_DOWN)
        up = '↑ ' + sysinfo.fmt_rate(s.up)
        d.text((W - 14 - d.textlength(up, font=F_MID), 196), up, font=F_MID, fill=C_UP)

    def cpu_page(self, d):
        s = self.stats
        d.text((14, 30), f'{s.cpu:.0f}%', font=F_BIG, fill=level_color(s.cpu) or C_CPU)
        d.text((W - 14 - d.textlength(self.cpu_name[:30], font=F_SMALL), 34), self.cpu_name[:30],
               font=F_SMALL, fill=DIM)
        avg = sum(s.cpu_hist) / len(s.cpu_hist)
        d.text((W - 14 - d.textlength(f'avg {avg:.0f}%  last {len(s.cpu_hist)}s', font=F_SMALL), 52),
               f'avg {avg:.0f}%  last {len(s.cpu_hist)}s', font=F_SMALL, fill=DIM)
        graph(d, (14, 90, W - 14, 190), s.cpu_hist, C_CPU, 100)
        d.text((14, 196), f"RAM {sysinfo.fmt_bytes(s.mem_used)} / {sysinfo.fmt_bytes(s.mem_total, 0)}",
               font=F_SMALL, fill=DIM)
        d.text((14, 212), "GPU " + "  ".join(f"{g['util']:.0f}%" for g in s.gpus), font=F_SMALL, fill=DIM)

    def net_page(self, d):
        s = self.stats
        d.text((14, 30), '↓ ' + sysinfo.fmt_rate(s.down), font=F_MID, fill=C_DOWN)
        up = '↑ ' + sysinfo.fmt_rate(s.up)
        d.text((W - 14 - d.textlength(up, font=F_MID), 30), up, font=F_MID, fill=C_UP)
        vmax = max(1024.0, max(s.net_down_hist + s.net_up_hist))
        d.text((14, 56), f'scale {sysinfo.fmt_rate(vmax)}', font=F_SMALL, fill=DIM)
        graph(d, (14, 74, W - 14, 190), s.net_down_hist, C_DOWN, vmax)
        x0, y0, x1, y1 = 14, 74, W - 14, 190   # upload series is drawn over the same box
        n = len(s.net_up_hist)
        if n > 1:
            step, h = (x1 - x0 - 2) / (sysinfo.Stats.HISTORY - 1), y1 - y0 - 2
            pts = [(x1 - 1 - (n - 1 - i) * step, y1 - 1 - h * min(v, vmax) / vmax)
                   for i, v in enumerate(s.net_up_hist)]
            d.line(pts, fill=C_UP, width=2)
        d.text((14, 200), 'Last 60 seconds', font=F_SMALL, fill=DIM)

    def disk_page(self, d):
        disks = self.stats.disks[:6]
        if not disks:
            d.text((14, 100), 'No disks found', font=F_MID, fill=FG)
            return
        for i, (letter, used, total) in enumerate(disks):
            y = 34 + i * 32
            pct = 100 * used / total
            d.text((14, y), f'{letter}:', font=F_MIDB, fill=FG)
            txt = f'{sysinfo.fmt_bytes(total - used, 0)} free /  {sysinfo.fmt_bytes(total, 0)}'
            d.text((W - 14 - d.textlength(txt, font=F_SMALL) , y + 3), txt, font=F_SMALL, fill=DIM)
            d.text((44, y + 3), f'{pct:.0f}%', font=F_SMALL, fill=FG)
            bar(d, 74, y + 7, 90, 10, pct, C_CPU)


def single_instance():
    ctypes.windll.kernel32.CreateMutexW(None, False, 'Stats_SingleInstance')
    return ctypes.windll.kernel32.GetLastError() != 183  # ERROR_ALREADY_EXISTS


def preview(path, page):
    app = App()
    for _ in range(4):
        time.sleep(0.5)
        app.stats.sample()
    app.page = page
    raw = app.render()
    b, g, r, _ = Image.frombytes('RGBA', (W, H), raw).split()
    Image.merge('RGB', (r, g, b)).save(path)


def main():
    os.makedirs(LOG_DIR, exist_ok=True)
    logging.basicConfig(filename=os.path.join(LOG_DIR, 'stats.log'), level=logging.INFO,
                        format='%(asctime)s %(levelname)s %(name)s: %(message)s')
    if '--debug' in sys.argv:
        logging.getLogger().setLevel(logging.DEBUG)
        logging.getLogger().addHandler(logging.StreamHandler())
    if '--preview' in sys.argv:
        i = sys.argv.index('--preview')
        preview(sys.argv[i + 1], int(sys.argv[i + 2]) if len(sys.argv) > i + 2 else 0)
        return
    if not single_instance():
        return
    lcd = L.Lcd(APP)
    app = App()
    log.info('started')
    held, next_tick = 0, time.monotonic() + 1
    try:
        while True:
            note = lcd.notification()
            if note == L.NOTIFY_TERMINATE:
                log.info('LCD Manager asked us to quit')
                break
            if note == L.NOTIFY_CLOSE_CONNECTION:
                log.info('connection closed, reconnecting')
                lcd.reconnect()
                app.dirty = True
                continue
            b = lcd.buttons()
            pressed, held = b & ~held, b
            for bit, name in L.BTN_NAMES.items():
                if pressed & bit:
                    log.debug('button %s', name)
                    app.key(bit)
            if time.monotonic() >= next_tick:
                next_tick += 1
                if next_tick < time.monotonic():
                    next_tick = time.monotonic() + 1
                app.tick()
            if app.dirty or not lcd.opened:
                if lcd.show(app.render()):
                    app.dirty = False
            time.sleep(0.05)
    except KeyboardInterrupt:
        pass
    except Exception:
        log.exception('crashed')
        raise
    finally:
        lcd.close()


if __name__ == '__main__':
    main()
