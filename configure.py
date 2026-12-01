r"""Configure dialog for Stats, opened from LCD Manager's Configure button
(LCDStats.exe runs this as `LCDStats.exe --configure`).

Chooses which chart the GPU page shows and saves it to %APPDATA%\Stats\config.json.
The running applet notices the change and reloads.
"""
import tkinter as tk
from tkinter import ttk

from settings import GPU_CHARTS, load_cfg, save_cfg


def main():
    cfg = load_cfg()
    root = tk.Tk()
    root.title('Stats - Configure')
    root.resizable(False, False)
    frm = ttk.Frame(root, padding=14)
    frm.grid()
    ttk.Label(frm, text='GPU page chart', font=('Segoe UI', 10, 'bold')).grid(row=0, column=0, sticky='w')
    var = tk.StringVar(value=cfg['gpu_chart'])
    for i, (key, label) in enumerate(GPU_CHARTS, start=1):
        ttk.Radiobutton(frm, text=label, value=key, variable=var).grid(row=i, column=0, sticky='w', padx=(12, 0))
    ttk.Label(frm, text='Applies to every GPU shown on the GPU page.\n'
                        'Temperature needs an NVIDIA GPU (nvidia-smi).', foreground='#666').grid(
        row=len(GPU_CHARTS) + 1, column=0, sticky='w', pady=(8, 0))

    def save():
        cfg['gpu_chart'] = var.get()
        save_cfg(cfg)
        root.destroy()

    btns = ttk.Frame(frm)
    btns.grid(row=len(GPU_CHARTS) + 2, column=0, sticky='e', pady=(12, 0))
    ttk.Button(btns, text='Save', command=save).pack(side='left', padx=4)
    ttk.Button(btns, text='Cancel', command=root.destroy).pack(side='left')
    root.mainloop()


if __name__ == '__main__':
    main()
