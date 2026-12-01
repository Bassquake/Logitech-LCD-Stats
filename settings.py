r"""Settings shared by the applet (stats.pyw) and its Configure dialog (configure.py).

Stored in %APPDATA%\Stats\config.json.
"""
import json
import logging
import os

APP = 'Stats'
VERSION = '1.0'   # keep in step with VER_STR in bridge/launcher.rc
CFG_DIR = os.path.join(os.environ.get('APPDATA', '.'), APP)
CFG_PATH = os.path.join(CFG_DIR, 'config.json')
log = logging.getLogger('stats.settings')

# Charts the GPU page can show: (key, label)
GPU_CHARTS = [
    ('3d', '3D'),
    ('copy', 'Copy'),
    ('video', 'Video Encode + Decode (side by side)'),
    ('encode', 'Video Encode'),
    ('decode', 'Video Decode'),
    ('mem', 'GPU Memory'),
    ('temp', 'Temperature (NVIDIA only)'),
]
DEFAULT_CONFIG = {
    'gpu_chart': '3d',
}


def load_cfg():
    cfg = dict(DEFAULT_CONFIG)
    try:
        with open(CFG_PATH, encoding='utf-8') as f:
            cfg.update(json.load(f))
    except (OSError, ValueError):
        pass
    if cfg.get('gpu_chart') not in [k for k, _ in GPU_CHARTS]:
        cfg['gpu_chart'] = DEFAULT_CONFIG['gpu_chart']
    return cfg


def save_cfg(cfg):
    try:
        os.makedirs(CFG_DIR, exist_ok=True)
        with open(CFG_PATH, 'w', encoding='utf-8') as f:
            json.dump(cfg, f, indent=2)
    except OSError:
        log.exception('saving config')
