#!/usr/bin/env python3
"""NHOM7 BLE Advertisement Scanner & Decoder (Minimal Monochrome UI)."""

import asyncio
import queue
import struct
import threading
import time
import tkinter as tk
from tkinter import ttk
from bleak import BleakScanner

COMPANY_ID = 0x1221
TARGET_NAME = "NHOM07"
FILTER_NAMES = {0: "RAW", 1: "SMA", 2: "EMA"}


def _bcd_byte(b: int) -> int:
    return ((b >> 4) & 0x0F) * 10 + (b & 0x0F)


def decode_nhom7_payload(payload: bytes):
    """Decode 9-byte BCD NHOM07 manufacturer payload (or legacy 10-byte <hHIBB)."""
    if len(payload) == 9:
        temp_cdeg = _bcd_byte(payload[0]) * 100 + _bcd_byte(payload[1])
        hum_cpct = _bcd_byte(payload[2]) * 100 + _bcd_byte(payload[3])
        press_pa = (_bcd_byte(payload[4]) * 10000
                    + _bcd_byte(payload[5]) * 100
                    + _bcd_byte(payload[6]))
        temp_bmp_cdeg = _bcd_byte(payload[7]) * 100 + _bcd_byte(payload[8])
        return {
            "temp_c": temp_cdeg / 100.0,
            "hum_pct": hum_cpct / 100.0,
            "press_hpa": press_pa / 100.0,
            "temp_bmp_c": temp_bmp_cdeg / 100.0,
            "seq": "-",
            "filter": "-",
            "aht_real": True,
            "bmp_real": True,
            "raw_dec": (
                f"T1={temp_cdeg / 100.0:.2f} H={hum_cpct / 100.0:.2f} "
                f"P={press_pa / 100.0:.2f} T2={temp_bmp_cdeg / 100.0:.2f}"
            ),
        }
    elif len(payload) >= 10:
        temp_cdeg, hum_cpct, press_pa, seq, flags = struct.unpack("<hHIBB", payload[:10])
        return {
            "temp_c": temp_cdeg / 100.0,
            "hum_pct": hum_cpct / 100.0,
            "press_hpa": press_pa / 100.0,
            "seq": seq,
            "filter": FILTER_NAMES.get(flags & 0x03, "?"),
            "aht_real": bool(flags & 0x04),
            "bmp_real": bool(flags & 0x08),
            "raw_dec": f"T={temp_cdeg / 100.0:.2f} H={hum_cpct / 100.0:.2f} P={press_pa / 100.0:.2f}",
        }
    return None


class BleScannerApp:
    def __init__(self, root: tk.Tk):
        self.root = root
        self.root.title("NHOM7 - BLE Monitor")
        self.root.geometry("780x460")
        self.root.configure(bg="#ffffff")

        self.q: queue.Queue = queue.Queue()
        self.scanning = False
        self.stop_event = threading.Event()
        self.worker_thread = None

        self._build_ui()
        self.root.after(100, self._poll_queue)
        self.start_scan()

    def _build_ui(self):
        mono = ("Monospace", 9)
        mono_bold = ("Monospace", 9, "bold")
        style = ttk.Style()
        style.theme_use("clam")
        style.configure("Treeview", background="#ffffff", foreground="#111111",
                        fieldbackground="#ffffff", rowheight=26, font=mono)
        style.configure("Treeview.Heading", background="#ececec", foreground="#111111",
                        font=mono_bold, relief="flat")

        # Header
        hdr = tk.Frame(self.root, bg="#ffffff", padx=10, pady=8)
        hdr.pack(fill=tk.X)

        left = tk.Frame(hdr, bg="#ffffff")
        left.pack(side=tk.LEFT, fill=tk.X, expand=True)
        tk.Label(
            left, text="NHOM 7 - BLE ADVERTISEMENT MONITOR",
            fg="#111111", bg="#ffffff", font=("Monospace", 11, "bold"), anchor="w"
        ).pack(fill=tk.X)
        tk.Label(
            left,
            text="Phan Phi Pham (23207092) | Nguyen Tri Thuc (23207115) | Mac Quang Khai (23207130) | Pham Quoc Trung (23207132)",
            fg="#444444", bg="#ffffff", font=("Monospace", 8), anchor="w"
        ).pack(fill=tk.X, pady=(1, 0))

        btns = tk.Frame(hdr, bg="#ffffff")
        btns.pack(side=tk.RIGHT)
        btn_clear = tk.Button(
            btns, text="Clear", command=self.clear_log,
            bg="#f3f3f3", fg="#111111", relief=tk.SOLID, bd=1,
            highlightthickness=0, padx=8, pady=2, font=mono
        )
        btn_clear.pack(side=tk.LEFT, padx=(0, 4))

        self.btn_toggle = tk.Button(
            btns, text="Stop", command=self.toggle_scan,
            bg="#111111", fg="#ffffff", relief=tk.SOLID, bd=1,
            highlightthickness=0, padx=10, pady=2, font=mono_bold
        )
        self.btn_toggle.pack(side=tk.LEFT)

        tk.Frame(self.root, bg="#222222", height=1).pack(fill=tk.X, padx=10)

        # Lab grid readout strip
        cards = tk.Frame(self.root, bg="#222222", bd=1, relief=tk.SOLID)
        cards.pack(fill=tk.X, padx=10, pady=(8, 4))
        for i in range(4):
            cards.columnconfigure(i, weight=1)

        self.var_temp = tk.StringVar(value="-- C")
        self.var_hum = tk.StringVar(value="-- %")
        self.var_press = tk.StringVar(value="-- hPa")
        self.var_rssi = tk.StringVar(value="-- dBm")

        self._make_card(cards, 0, "TEMP (BLE)", self.var_temp)
        self._make_card(cards, 1, "HUMIDITY (BLE)", self.var_hum)
        self._make_card(cards, 2, "PRESSURE (BLE)", self.var_press)
        self._make_card(cards, 3, "RSSI", self.var_rssi)

        # Status bar
        self.var_meta = tk.StringVar(value="Scanning for 'NHOM7'...")
        lbl_meta = tk.Label(
            self.root, textvariable=self.var_meta, fg="#333333", bg="#ffffff",
            font=("Monospace", 8), anchor="w", padx=10, pady=2
        )
        lbl_meta.pack(fill=tk.X)

        # Table + Scrollbar
        tbl_wrap = tk.Frame(self.root, bg="#ffffff", padx=10)
        tbl_wrap.pack(fill=tk.BOTH, expand=True, pady=(2, 10))

        cols = ("time", "addr", "rssi", "seq", "temp", "hum", "press", "filter", "src", "dec")
        self.tree = ttk.Treeview(tbl_wrap, columns=cols, show="headings", height=10)
        headers = [
            ("time", "Time", 70),
            ("addr", "MAC", 125),
            ("rssi", "RSSI", 60),
            ("seq", "Seq", 45),
            ("temp", "Temp(°C)", 70),
            ("hum", "Hum(%)", 65),
            ("press", "Pres(hPa)", 80),
            ("filter", "Filter", 50),
            ("src", "Source", 60),
            ("dec", "Payload (Dec)", 260),
        ]
        for key, title, width in headers:
            self.tree.heading(key, text=title)
            self.tree.column(key, width=width, anchor=tk.CENTER)

        sb = ttk.Scrollbar(tbl_wrap, orient=tk.VERTICAL, command=self.tree.yview)
        self.tree.configure(yscrollcommand=sb.set)
        self.tree.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
        sb.pack(side=tk.RIGHT, fill=tk.Y)

    def _make_card(self, parent, col, title, var):
        f = tk.Frame(parent, bg="#ffffff", padx=8, pady=6)
        f.grid(row=0, column=col, sticky="ew", padx=(0 if col == 0 else 1, 0))
        tk.Label(f, text=title, fg="#555555", bg="#ffffff", font=("Monospace", 8), anchor="w").pack(fill=tk.X)
        tk.Label(f, textvariable=var, fg="#111111", bg="#ffffff", font=("Monospace", 14, "bold"), anchor="w").pack(fill=tk.X, pady=(2, 0))

    def clear_log(self):
        for item in self.tree.get_children():
            self.tree.delete(item)

    def toggle_scan(self):
        if self.scanning:
            self.stop_scan()
        else:
            self.start_scan()

    def start_scan(self):
        if self.scanning:
            return
        self.scanning = True
        self.stop_event.clear()
        self.btn_toggle.configure(text="Stop Scan", bg="#111111", fg="#ffffff")
        self.var_meta.set("Scanning for BLE device 'NHOM07'...")
        self.worker_thread = threading.Thread(target=self._run_ble_loop, daemon=True)
        self.worker_thread.start()

    def stop_scan(self):
        self.scanning = False
        self.stop_event.set()
        self.btn_toggle.configure(text="Start Scan", bg="#ffffff", fg="#111111", relief=tk.SOLID, bd=1)
        self.var_meta.set("Scan stopped.")

    def _run_ble_loop(self):
        asyncio.run(self._ble_scan_async())

    async def _ble_scan_async(self):
        def callback(device, adv_data):
            name = device.name or adv_data.local_name or ""
            mfg = adv_data.manufacturer_data or {}
            if COMPANY_ID in mfg or name == TARGET_NAME:
                payload = mfg.get(COMPANY_ID)
                if payload:
                    decoded = decode_nhom7_payload(payload)
                    if decoded:
                        decoded["addr"] = device.address
                        decoded["name"] = name or TARGET_NAME
                        decoded["rssi"] = adv_data.rssi
                        decoded["time"] = time.strftime("%H:%M:%S")
                        self.q.put(("pkt", decoded))

        try:
            async with BleakScanner(detection_callback=callback):
                while not self.stop_event.is_set():
                    await asyncio.sleep(0.2)
        except Exception as exc:
            self.q.put(("err", str(exc)))

    def _poll_queue(self):
        while not self.q.empty():
            kind, data = self.q.get_nowait()
            if kind == "err":
                self.var_meta.set(f"BLE Error: {data}")
                self.stop_scan()
            elif kind == "pkt":
                src = "REAL" if (data["aht_real"] or data["bmp_real"]) else "MOCK"
                self.var_temp.set(f"{data['temp_c']:.2f} °C")
                self.var_hum.set(f"{data['hum_pct']:.2f} %")
                self.var_press.set(f"{data['press_hpa']:.2f} hPa")
                self.var_rssi.set(f"{data['rssi']} dBm")
                self.var_meta.set(
                    f"Device: {data['name']} ({data['addr']})  ·  Seq #{data['seq']}  ·  "
                    f"Filter: {data['filter']}  ·  AHT20: {'REAL' if data['aht_real'] else 'MOCK'}  ·  "
                    f"BMP280: {'REAL' if data['bmp_real'] else 'MOCK'}  ·  {data['time']}"
                )
                self.tree.insert(
                    "", 0,
                    values=(
                        data["time"], data["addr"], f"{data['rssi']} dBm", data["seq"],
                        f"{data['temp_c']:.2f}", f"{data['hum_pct']:.2f}", f"{data['press_hpa']:.2f}",
                        data["filter"], src, data["raw_dec"],
                    ),
                )
                children = self.tree.get_children()
                if len(children) > 50:
                    self.tree.delete(children[-1])
        self.root.after(100, self._poll_queue)


if __name__ == "__main__":
    root = tk.Tk()
    app = BleScannerApp(root)
    root.protocol("WM_DELETE_WINDOW", lambda: (app.stop_scan(), root.destroy()))
    root.mainloop()
