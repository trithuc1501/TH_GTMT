#!/usr/bin/env python3
"""NHOM7 BLE Advertisement Scanner & 3-Node Monitor (Cau 1 + Cau 2)."""

import asyncio
from collections import deque
import queue
import struct
import threading
import time
import tkinter as tk
from tkinter import ttk
from bleak import BleakScanner

COMPANY_ID = 0x1221
TARGET_PREFIX = "NHOM7"
FILTER_NAMES = {0: "RAW", 1: "SMA", 2: "EMA"}
PATH_LOSS_N = 2.2


def decode_nhom7_payload(payload: bytes):
    """Decode 10-byte (Cau 1) or 12-byte (Cau 2) NHOM7 manufacturer payload."""
    if len(payload) < 10:
        return None
    temp_cdeg, hum_cpct, press_pa, seq, flags = struct.unpack("<hHIBB", payload[:10])
    if len(payload) >= 12:
        node_id, tx_power_1m = struct.unpack("<Bb", payload[10:12])
        raw_slice = payload[:12]
    else:
        node_id, tx_power_1m = 1, -59
        raw_slice = payload[:10]
    return {
        "temp_c": temp_cdeg / 100.0,
        "hum_pct": hum_cpct / 100.0,
        "press_hpa": press_pa / 100.0,
        "seq": seq,
        "filter": FILTER_NAMES.get(flags & 0x03, "?"),
        "aht_real": bool(flags & 0x04),
        "bmp_real": bool(flags & 0x08),
        "node_id": node_id,
        "tx_power_1m": tx_power_1m,
        "raw_hex": raw_slice.hex(" ").upper(),
    }


def rssi_to_distance(rssi: float, tx_power_1m: int, n: float = PATH_LOSS_N) -> float:
    return 10.0 ** ((tx_power_1m - rssi) / (10.0 * n))


class BleScannerApp:
    def __init__(self, root: tk.Tk):
        self.root = root
        self.root.title("NHOM7 - BLE 3-Node Monitor (Cau 1 & Cau 2)")
        self.root.geometry("960x560")
        self.root.configure(bg="#ffffff")

        self.q: queue.Queue = queue.Queue()
        self.scanning = False
        self.stop_event = threading.Event()
        self.worker_thread = None
        self.node_rssi_hist = {1: deque(maxlen=20), 2: deque(maxlen=20), 3: deque(maxlen=20)}
        self.node_last_seen = {1: 0.0, 2: 0.0, 3: 0.0}

        self._build_ui()
        self.root.after(100, self._poll_queue)
        self.start_scan()

    def _build_ui(self):
        mono = ("Monospace", 9)
        mono_bold = ("Monospace", 9, "bold")
        style = ttk.Style()
        style.theme_use("clam")
        style.configure("Treeview", background="#ffffff", foreground="#111111",
                        fieldbackground="#ffffff", rowheight=25, font=mono)
        style.configure("Treeview.Heading", background="#ececec", foreground="#111111",
                        font=mono_bold, relief="flat")

        # Header
        hdr = tk.Frame(self.root, bg="#ffffff", padx=10, pady=8)
        hdr.pack(fill=tk.X)

        left = tk.Frame(hdr, bg="#ffffff")
        left.pack(side=tk.LEFT, fill=tk.X, expand=True)
        tk.Label(
            left, text="NHOM 7 - BLE 3-NODE ADVERTISEMENT MONITOR (0x1221)",
            fg="#111111", bg="#ffffff", font=("Monospace", 11, "bold"), anchor="w"
        ).pack(fill=tk.X)
        tk.Label(
            left,
            text="Phan Phi Pham (23207092) | Nguyen Tri Thuc (23207115) | Mac Quang Khai (23207130) | Pham Quoc Trung (23207132)",
            fg="#444444", bg="#ffffff", font=("Monospace", 8), anchor="w"
        ).pack(fill=tk.X, pady=(1, 0))

        btns = tk.Frame(hdr, bg="#ffffff")
        btns.pack(side=tk.RIGHT)
        tk.Button(
            btns, text="Clear", command=self.clear_log,
            bg="#f3f3f3", fg="#111111", relief=tk.SOLID, bd=1,
            highlightthickness=0, padx=8, pady=2, font=mono
        ).pack(side=tk.LEFT, padx=(0, 4))

        self.btn_toggle = tk.Button(
            btns, text="Stop Scan", command=self.toggle_scan,
            bg="#111111", fg="#ffffff", relief=tk.SOLID, bd=1,
            highlightthickness=0, padx=10, pady=2, font=mono_bold
        )
        self.btn_toggle.pack(side=tk.LEFT)

        tk.Frame(self.root, bg="#222222", height=1).pack(fill=tk.X, padx=10)

        # 3-Node Live Summary Strip (for Cau 2 calibration & multi-node verification)
        nodes_wrap = tk.Frame(self.root, bg="#222222", bd=1, relief=tk.SOLID)
        nodes_wrap.pack(fill=tk.X, padx=10, pady=(8, 4))
        self.node_vars = {}
        for idx, nid in enumerate((1, 2, 3)):
            nodes_wrap.columnconfigure(idx, weight=1)
            card = tk.Frame(nodes_wrap, bg="#ffffff", padx=10, pady=7)
            card.grid(row=0, column=idx, sticky="nsew", padx=(0 if idx == 0 else 1, 0))

            v_hdr = tk.StringVar(value=f"NODE {nid} (NHOM7_{nid})  [OFFLINE]")
            v_val = tk.StringVar(value="T: -- °C   H: -- %")
            v_rssi = tk.StringVar(value="RSSI: -- dBm  (Avg20: --)  d: -- m")
            v_meta = tk.StringVar(value="Seq: --  |  Tx1m: -- dBm  |  Src: --")

            tk.Label(card, textvariable=v_hdr, fg="#111111", bg="#ffffff",
                     font=("Monospace", 9, "bold"), anchor="w").pack(fill=tk.X)
            tk.Label(card, textvariable=v_val, fg="#111111", bg="#ffffff",
                     font=("Monospace", 12, "bold"), anchor="w").pack(fill=tk.X, pady=(3, 2))
            tk.Label(card, textvariable=v_rssi, fg="#333333", bg="#ffffff",
                     font=("Monospace", 8), anchor="w").pack(fill=tk.X)
            tk.Label(card, textvariable=v_meta, fg="#555555", bg="#ffffff",
                     font=("Monospace", 8), anchor="w").pack(fill=tk.X)

            self.node_vars[nid] = (v_hdr, v_val, v_rssi, v_meta)

        # Status bar
        self.var_meta = tk.StringVar(value="Scanning for 'NHOM7*' (Company ID 0x1221)...")
        tk.Label(
            self.root, textvariable=self.var_meta, fg="#333333", bg="#ffffff",
            font=("Monospace", 8), anchor="w", padx=10, pady=2
        ).pack(fill=tk.X)

        # Packet Log Table + Scrollbar
        tbl_wrap = tk.Frame(self.root, bg="#ffffff", padx=10)
        tbl_wrap.pack(fill=tk.BOTH, expand=True, pady=(2, 10))

        cols = ("time", "node", "addr", "rssi", "dist", "seq", "temp", "hum", "press", "filter", "src", "tx1m", "hex")
        self.tree = ttk.Treeview(tbl_wrap, columns=cols, show="headings", height=11)
        headers = [
            ("time", "Time", 66),
            ("node", "Node", 44),
            ("addr", "MAC", 122),
            ("rssi", "RSSI", 56),
            ("dist", "d(m)", 48),
            ("seq", "Seq", 40),
            ("temp", "Temp(°C)", 66),
            ("hum", "Hum(%)", 60),
            ("press", "Pres(hPa)", 74),
            ("filter", "Filt", 42),
            ("src", "Src", 48),
            ("tx1m", "Tx1m", 44),
            ("hex", "Payload Hex", 180),
        ]
        for key, title, width in headers:
            self.tree.heading(key, text=title)
            self.tree.column(key, width=width, anchor=tk.CENTER)

        sb = ttk.Scrollbar(tbl_wrap, orient=tk.VERTICAL, command=self.tree.yview)
        self.tree.configure(yscrollcommand=sb.set)
        self.tree.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
        sb.pack(side=tk.RIGHT, fill=tk.Y)

    def clear_log(self):
        for item in self.tree.get_children():
            self.tree.delete(item)
        for nid in (1, 2, 3):
            self.node_rssi_hist[nid].clear()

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
        self.var_meta.set("Scanning for BLE devices 'NHOM7*' (Company ID 0x1221)...")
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
            if COMPANY_ID in mfg or name.startswith(TARGET_PREFIX):
                payload = mfg.get(COMPANY_ID)
                if payload:
                    decoded = decode_nhom7_payload(payload)
                    if decoded:
                        decoded["addr"] = device.address
                        decoded["name"] = name or f"{TARGET_PREFIX}_{decoded['node_id']}"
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
        now = time.time()
        while not self.q.empty():
            kind, data = self.q.get_nowait()
            if kind == "err":
                self.var_meta.set(f"BLE Error: {data}")
                self.stop_scan()
            elif kind == "pkt":
                src = "REAL" if (data["aht_real"] or data["bmp_real"]) else "MOCK"
                nid = data["node_id"]
                tx1m = data["tx_power_1m"]
                rssi = data["rssi"]

                if nid in self.node_rssi_hist:
                    self.node_rssi_hist[nid].append(rssi)
                    self.node_last_seen[nid] = now
                    avg_rssi = sum(self.node_rssi_hist[nid]) / len(self.node_rssi_hist[nid])
                    est_d = rssi_to_distance(avg_rssi, tx1m)

                    v_hdr, v_val, v_rssi, v_meta = self.node_vars[nid]
                    v_hdr.set(f"NODE {nid} ({data['name']})  [ONLINE]")
                    if data["bmp_real"]:
                        v_val.set(f"T:{data['temp_c']:.2f}°C H:{data['hum_pct']:.1f}% P:{data['press_hpa']:.1f}")
                    else:
                        v_val.set(f"T: {data['temp_c']:.2f} °C   H: {data['hum_pct']:.2f} %")
                    v_rssi.set(f"RSSI: {rssi} dBm  (Avg20: {avg_rssi:.1f})  d≈{est_d:.2f}m")
                    v_meta.set(f"Seq #{data['seq']} | Tx1m: {tx1m} dBm | {data['filter']} | {src}")
                else:
                    est_d = rssi_to_distance(rssi, tx1m)

                pres_str = f"{data['press_hpa']:.2f}" if (data["bmp_real"] or data["press_hpa"] > 0) else "--"
                self.var_meta.set(
                    f"Last: {data['name']} ({data['addr']})  ·  Node {nid}  ·  Seq #{data['seq']}  ·  "
                    f"RSSI {rssi} dBm  ·  Tx1m {tx1m} dBm  ·  {src}  ·  {data['time']}"
                )
                self.tree.insert(
                    "", 0,
                    values=(
                        data["time"], f"N{nid}", data["addr"], f"{rssi}", f"{est_d:.2f}",
                        data["seq"], f"{data['temp_c']:.2f}", f"{data['hum_pct']:.2f}",
                        pres_str, data["filter"], src, f"{tx1m}", data["raw_hex"],
                    ),
                )
                children = self.tree.get_children()
                if len(children) > 60:
                    self.tree.delete(children[-1])

        # Mark stale nodes (>5s without packet)
        for nid in (1, 2, 3):
            if self.node_last_seen[nid] > 0 and (now - self.node_last_seen[nid]) > 5.0:
                v_hdr = self.node_vars[nid][0]
                if "[ONLINE]" in v_hdr.get():
                    v_hdr.set(v_hdr.get().replace("[ONLINE]", "[STALE]"))

        self.root.after(100, self._poll_queue)


if __name__ == "__main__":
    root = tk.Tk()
    app = BleScannerApp(root)
    root.protocol("WM_DELETE_WINDOW", lambda: (app.stop_scan(), root.destroy()))
    root.mainloop()
