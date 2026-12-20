"""Live 10-band PEQ controller for the Pico DAC feature firmware."""
from __future__ import annotations

import cmath
import json
import math
import tkinter as tk
from tkinter import messagebox, ttk

import serial
from serial.tools import list_ports

DEFAULTS = [31.25, 62.5, 125, 250, 500, 1000, 2000, 4000, 8000, 16000]
BG, PANEL, FG, MUTED, RED = "#111111", "#191919", "#eeeeee", "#929292", "#d20a32"


class App(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("Pico DAC | Equalizer")
        self.geometry("1480x980")
        self.minsize(1100, 820)
        self.configure(bg=BG)
        self.device = None
        self.loading = False
        self.pending = {}
        self.sample_rate = 48000
        self.bands = [dict(frequency_hz=f, gain_db=0.0, q=1.0, enabled=True) for f in DEFAULTS]
        self.vars = []
        self.eq = tk.BooleanVar(value=True)
        self.port = tk.StringVar()
        self.status = tk.StringVar(value="Not connected")
        self.log_text = None
        self.build_ui()
        self.refresh_ports()
        self.protocol("WM_DELETE_WINDOW", self.close)

    def build_ui(self):
        style = ttk.Style(self)
        style.theme_use("clam")
        style.configure("TFrame", background=BG)
        style.configure("Panel.TFrame", background=PANEL)
        style.configure("TLabel", background=BG, foreground=FG)
        style.configure("Panel.TLabel", background=PANEL, foreground=FG)
        style.configure("Muted.TLabel", background=BG, foreground=MUTED)
        style.configure("TButton", background="#272727", foreground=FG, padding=(9, 5))
        style.configure("TCheckbutton", background=PANEL, foreground=FG)

        header = ttk.Frame(self, padding=(18, 12)); header.pack(fill="x")
        tk.Label(header, text="PICO DAC", bg=RED, fg="white", font=("Segoe UI", 15, "bold"), padx=12, pady=5).pack(side="left")
        ttk.Label(header, text="  /  PARAMETRIC EQUALIZER", font=("Segoe UI", 12, "bold")).pack(side="left")
        ttk.Label(header, textvariable=self.status, style="Muted.TLabel").pack(side="right", padx=12)

        bar = ttk.Frame(self, padding=(18, 0, 18, 10)); bar.pack(fill="x")
        ttk.Label(bar, text="CDC port").pack(side="left", padx=(0, 8))
        self.port_box = ttk.Combobox(bar, textvariable=self.port, width=28, state="readonly"); self.port_box.pack(side="left")
        ttk.Button(bar, text="Refresh", command=self.refresh_ports).pack(side="left", padx=6)
        self.connect_button = ttk.Button(bar, text="Connect", command=self.toggle_connection); self.connect_button.pack(side="left", padx=(0, 12))
        ttk.Checkbutton(bar, text="EQ enabled", variable=self.eq, command=self.toggle_eq).pack(side="left")
        ttk.Button(bar, text="Flat", command=self.set_flat).pack(side="right")

        panel = ttk.Frame(self, style="Panel.TFrame", padding=10); panel.pack(fill="both", expand=True, padx=18, pady=(0, 10))
        self.graph = tk.Canvas(panel, height=290, bg=PANEL, highlightthickness=0); self.graph.pack(fill="both", expand=True)
        self.graph.bind("<Configure>", lambda _e: self.draw_graph())

        row = ttk.Frame(self, padding=(15, 4, 15, 10)); row.pack(fill="x")
        for i, default_freq in enumerate(DEFAULTS):
            card = ttk.Frame(row, style="Panel.TFrame", padding=(6, 7)); card.grid(row=0, column=i, sticky="nsew", padx=3)
            row.columnconfigure(i, weight=1, uniform="band")
            ttk.Label(card, text=f"BAND {i + 1:02d}", style="Panel.TLabel", font=("Segoe UI", 9, "bold")).pack()
            enabled, gain = tk.BooleanVar(value=True), tk.DoubleVar(value=0.0)
            freq, q = tk.StringVar(value=f"{default_freq:g}"), tk.StringVar(value="1.00")
            self.vars.append(dict(enabled=enabled, gain=gain, frequency=freq, q=q))
            ttk.Checkbutton(card, text="On", variable=enabled, command=lambda n=i: self.changed(n)).pack(pady=(2, 0))
            gain_label = ttk.Label(card, text="+0.0 dB", style="Panel.TLabel"); gain_label.pack()
            tk.Scale(card, variable=gain, from_=12, to=-12, resolution=0.5, orient="vertical", length=135,
                     showvalue=False, bg=PANEL, fg=FG, troughcolor="#3b3b3b", activebackground=RED,
                     highlightthickness=0, command=lambda value, n=i, label=gain_label: self.gain_changed(n, label, value)).pack()
            ttk.Label(card, text="Freq (Hz)", style="Panel.TLabel", font=("Segoe UI", 8)).pack(pady=(3, 0))
            ttk.Spinbox(card, textvariable=freq, from_=20, to=21000, increment=10, width=8,
                        command=lambda n=i: self.changed(n)).pack()
            ttk.Label(card, text="Q", style="Panel.TLabel", font=("Segoe UI", 8)).pack(pady=(3, 0))
            ttk.Spinbox(card, textvariable=q, from_=0.3, to=10, increment=0.1, format="%.2f", width=8,
                        command=lambda n=i: self.changed(n)).pack()
            freq.trace_add("write", lambda *_a, n=i: self.changed(n))
            q.trace_add("write", lambda *_a, n=i: self.changed(n))
        terminal = ttk.Frame(self, style="Panel.TFrame", padding=6)
        terminal.pack(fill="x", padx=18, pady=(0, 8))
        ttk.Label(terminal, text="USB CDC TERMINAL", style="Panel.TLabel", font=("Segoe UI", 9, "bold")).pack(anchor="w")
        self.log_text = tk.Text(terminal, height=7, bg="#090909", fg="#8de28d", insertbackground=FG,
                                font=("Consolas", 9), wrap="none", relief="flat", state="disabled")
        self.log_text.pack(fill="both", expand=True, pady=(4, 0))
        ttk.Label(self, text="Changes are sent live over USB CDC. Settings are not saved after power off.",
                  style="Muted.TLabel").pack(anchor="w", padx=20, pady=(0, 10))
        self.draw_graph()

    def refresh_ports(self):
        ports = list(list_ports.comports())
        labels = [f"{p.device} — {p.description}" for p in ports]
        self.port_box["values"] = labels
        if not ports:
            self.log("PORT", "No serial ports found")
        for p in ports:
            self.log("PORT", f"{p.device} vid={p.vid!s} pid={p.pid!s} {p.description}")
        if labels and not self.port.get():
            self.port.set(next((s for s, p in zip(labels, ports) if (p.vid, p.pid) == (0xCAFE, 0xDACC)), labels[0]))
        elif not labels:
            self.port.set("")

    def toggle_connection(self):
        if self.device:
            self.log("INFO", f"Closing {self.device.port}")
            self.device.close(); self.device = None
            self.connect_button.configure(text="Connect"); self.status.set("Not connected"); return
        if not self.port.get():
            self.log("ERROR", "Connect requested but no COM port is selected")
            messagebox.showinfo("No CDC port", "Connect the Pico DAC and click Refresh."); return
        name = self.port.get().split(" — ", 1)[0]
        try:
            self.log("INFO", f"Opening {name} at 115200 8N1")
            self.device = serial.Serial(name, 115200, timeout=0.8, write_timeout=0.8)
            self.device.reset_input_buffer()
            self.log("INFO", f"Opened {name}; input buffer cleared; requesting state")
            self.connect_button.configure(text="Disconnect"); self.status.set(f"Connected: {name}")
            self.load_state()
        except (serial.SerialException, OSError, ValueError) as exc:
            self.log("ERROR", f"Open failed: {type(exc).__name__}: {exc}")
            self.device = None; messagebox.showerror("Connection failed", str(exc))

    def log(self, direction, message):
        if self.log_text is None:
            return
        from datetime import datetime
        stamp = datetime.now().strftime("%H:%M:%S.%f")[:-3]
        self.log_text.configure(state="normal")
        self.log_text.insert("end", f"{stamp} {direction:>5} {message}\n")
        lines = int(self.log_text.index("end-1c").split(".")[0])
        if lines > 500:
            self.log_text.delete("1.0", f"{lines - 400}.0")
        self.log_text.see("end")
        self.log_text.configure(state="disabled")

    def request(self, command):
        if not self.device: return []
        try:
            wire = (json.dumps(command, separators=(",", ":")) + "\n").encode("ascii")
            self.log("TX", wire.decode("ascii").rstrip())
            written = self.device.write(wire); self.device.flush()
            self.log("INFO", f"write returned {written}/{len(wire)} bytes")
            result = []
            while True:
                raw = self.device.readline()
                if not raw: raise TimeoutError("Read timed out waiting for a newline-terminated reply")
                line = raw.decode("ascii", errors="replace").rstrip("\r\n")
                self.log("RX", line if line else "<empty line>")
                item = json.loads(line); result.append(item)
                if item.get("type") == "done" or "ok" in item: return result
        except (serial.SerialException, OSError, ValueError, TimeoutError, json.JSONDecodeError) as exc:
            self.log("ERROR", f"{type(exc).__name__}: {exc}")
            self.status.set(f"USB error: {exc}"); return []

    def load_state(self):
        result = self.request({"cmd": "get_state"})
        if not result or result[-1].get("type") != "done": return
        self.loading = True
        try:
            for item in result:
                if item.get("type") == "state":
                    self.eq.set(bool(item["eq_enabled"]))
                    self.sample_rate = int(item.get("sample_rate_hz", 48000))
                if item.get("type") == "band":
                    i = item["index"]
                    self.vars[i]["enabled"].set(item["enabled"])
                    self.vars[i]["gain"].set(item["gain_db"])
                    self.vars[i]["frequency"].set(f"{item['frequency_hz']:g}")
                    self.vars[i]["q"].set(f"{item['q']:.2f}")
                    self.bands[i].update(item)
        finally: self.loading = False
        self.draw_graph()

    def toggle_eq(self):
        if not self.loading: self.request({"cmd": "set_enabled", "enabled": self.eq.get()})
        self.draw_graph()

    def gain_changed(self, index, label, value):
        label.configure(text=f"{float(value):+.1f} dB"); self.changed(index)

    def changed(self, index):
        if not self.loading: self.after_idle(self.update_band, index)

    def update_band(self, index):
        v = self.vars[index]
        try:
            band = dict(frequency_hz=min(self.sample_rate * 0.489, max(20, float(v["frequency"].get()))),
                        gain_db=min(12, max(-12, float(v["gain"].get()))),
                        q=min(10, max(0.3, float(v["q"].get()))), enabled=bool(v["enabled"].get()))
        except ValueError: return
        self.bands[index] = band; self.draw_graph()
        if self.device:
            if index in self.pending: self.after_cancel(self.pending[index])
            self.pending[index] = self.after(220, lambda n=index: self.send_band(n))

    def send_band(self, index):
        self.pending.pop(index, None)
        reply = self.request({"cmd": "set_band", "index": index, **self.bands[index]})
        if reply and reply[-1].get("ok") is True: self.status.set(f"Connected | Band {index + 1} updated")
        elif reply and reply[-1].get("ok") is False: self.status.set(f"Rejected: {reply[-1].get('error', 'invalid value')}")

    def set_flat(self):
        self.loading = True
        for v, band in zip(self.vars, self.bands): v["gain"].set(0.0); band["gain_db"] = 0.0
        self.loading = False; self.eq.set(True); self.draw_graph()
        if self.device:
            self.request({"cmd": "set_enabled", "enabled": True})
            for i in range(10): self.send_band(i)

    def draw_graph(self):
        c = self.graph; w, h = c.winfo_width(), c.winfo_height()
        if w < 60 or h < 60: return
        c.delete("all"); left, right, top, bottom = 58, w - 20, 18, h - 34
        span = math.log10(1000)
        def xof(f): return left + math.log10(max(20, min(20000, f)) / 20) / span * (right - left)
        def yof(db): return top + (12 - max(-12, min(12, db))) / 24 * (bottom - top)
        for db in (-12, -6, 0, 6, 12):
            y = yof(db); c.create_line(left, y, right, y, fill="#484848")
            c.create_text(left - 7, y, text=f"{db:+d} dB", fill=MUTED, anchor="e", font=("Segoe UI", 8))
        ticks = (20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000)
        for f in ticks:
            x = xof(f); c.create_line(x, top, x, bottom, fill="#303030")
            c.create_text(x, bottom + 15, text=f"{f:g}", fill=MUTED, font=("Segoe UI", 8))
        points = []
        for step in range(180):
            freq = 20 * 1000 ** (step / 179); transfer = 1 + 0j
            if self.eq.get():
                for b in self.bands:
                    if not b["enabled"] or abs(b["gain_db"]) < 0.001: continue
                    f0, gain, q = b["frequency_hz"], b["gain_db"], b["q"]
                    sr = float(self.sample_rate); omega = 2 * math.pi * f0 / sr
                    alpha, a = math.sin(omega) / (2 * q), 10 ** (gain / 40)
                    a0 = 1 + alpha / a
                    b0, b1, b2 = (1 + alpha * a) / a0, -2 * math.cos(omega) / a0, (1 - alpha * a) / a0
                    a1, a2 = -2 * math.cos(omega) / a0, (1 - alpha / a) / a0
                    z = cmath.exp(-2j * math.pi * freq / sr)
                    transfer *= (b0 + b1 * z + b2 * z * z) / (1 + a1 * z + a2 * z * z)
            db = 20 * math.log10(max(1e-9, abs(transfer))); points.extend((xof(freq), yof(db)))
        c.create_line(*points, fill=RED, width=3, smooth=True)
        for i, b in enumerate(self.bands):
            x, y = xof(b["frequency_hz"]), yof(b["gain_db"])
            c.create_oval(x - 6, y - 6, x + 6, y + 6, fill=RED if b["enabled"] else "#666", outline="white")
            c.create_text(x, y - 13, text=str(i + 1), fill="white", font=("Segoe UI", 8, "bold"))

    def close(self):
        for after_id in self.pending.values(): self.after_cancel(after_id)
        if self.device: self.device.close()
        self.destroy()


if __name__ == "__main__":
    App().mainloop()
