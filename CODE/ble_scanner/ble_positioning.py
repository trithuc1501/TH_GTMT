#!/usr/bin/env python3
"""NHOM7 - Cau 2: BLE Indoor Positioning (Live 3-Node BLE + Interactive Simulation)."""

import asyncio
from collections import deque
import math
import queue
import random
import statistics
import struct
import threading
import time
import tkinter as tk

from bleak import BleakScanner

COMPANY_ID = 0x1221
TARGET_PREFIX = "NHOM7"
FILTER_NAMES = {0: "RAW", 1: "SMA", 2: "EMA"}

# Default 8x8 map matching Do_an_2026.pdf (Page 3):
# Node 1 at (0, 8), Node 2 at (8, 8), Node 3 at (8, 0)
GRID_MAX = 8.0
DEFAULT_NODES = {
    1: {"x": 0.0, "y": 8.0, "label": "Node 1 (0,8)"},
    2: {"x": 8.0, "y": 8.0, "label": "Node 2 (8,8)"},
    3: {"x": 8.0, "y": 0.0, "label": "Node 3 (8,0)"},
}


def decode_nhom7_payload(payload: bytes):
    """Decode 10-byte (Cau 1) or 12-byte (Cau 2) NHOM7 manufacturer payload."""
    if len(payload) < 10:
        return None
    temp_cdeg, hum_cpct, press_pa, seq, flags = struct.unpack("<hHIBB", payload[:10])
    if len(payload) >= 12:
        node_id, tx_power_1m = struct.unpack("<Bb", payload[10:12])
    else:
        node_id, tx_power_1m = 1, -59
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
    }


def rssi_to_distance(rssi: float, tx_power_1m: float, n: float) -> float:
    return 10.0 ** ((tx_power_1m - rssi) / (10.0 * max(n, 0.5)))


def distance_to_rssi(dist_m: float, tx_power_1m: float, n: float) -> float:
    d = max(dist_m, 0.15)
    return tx_power_1m - 10.0 * n * math.log10(d)


def trilaterate_grid_search(anchors, grid_max=GRID_MAX, step=0.2):
    """Weighted Grid Search Trilateration.
    anchors: list of (x_grid, y_grid, dist_grid)
    Returns (best_x, best_y) in [0, grid_max].
    """
    if not anchors:
        return None
    best_x, best_y = grid_max / 2.0, grid_max / 2.0
    best_err = float("inf")
    steps = int(round(grid_max / step))
    for ix in range(steps + 1):
        gx = ix * step
        for iy in range(steps + 1):
            gy = iy * step
            err = 0.0
            for ax, ay, d in anchors:
                w = 1.0 / (max(d, 0.4) ** 2)
                diff = math.hypot(gx - ax, gy - ay) - d
                err += w * diff * diff
            if err < best_err:
                best_err = err
                best_x, best_y = gx, gy
    return (best_x, best_y)


def coord_to_room(x: float, y: float) -> str:
    """Map (x, y) on 8x8 grid to Room 1..4 (matching Do_an_2026.pdf diagram)."""
    if x < 4.0 and y < 4.0:
        return "Phòng 1"
    if x >= 4.0 and y < 4.0:
        return "Phòng 2"
    if x >= 4.0 and y >= 4.0:
        return "Phòng 3"
    return "Phòng 4"


class NodeState:
    def __init__(self, nid: int, x: float, y: float):
        self.nid = nid
        self.x = x
        self.y = y
        self.raw_window = deque(maxlen=5)
        self.avg_window = deque(maxlen=20)
        self.ema_rssi = None
        self.last_rssi = None
        self.tx_power_1m = -59.0
        self.tx_override = None
        self.temp_c = None
        self.hum_pct = None
        self.press_hpa = None
        self.seq = 0
        self.is_real = False
        self.last_seen = 0.0

    def push_sample(self, rssi: float, temp_c: float, hum_pct: float, press_hpa: float,
                    seq: int, tx1m: int, is_real: bool, now: float):
        self.last_rssi = rssi
        self.raw_window.append(rssi)
        self.avg_window.append(rssi)
        med = statistics.median(self.raw_window)
        if self.ema_rssi is None:
            self.ema_rssi = med
        else:
            self.ema_rssi = 0.25 * med + 0.75 * self.ema_rssi
        self.tx_power_1m = float(tx1m)
        self.temp_c = temp_c
        self.hum_pct = hum_pct
        self.press_hpa = press_hpa
        self.seq = seq
        self.is_real = is_real
        self.last_seen = now

    def effective_tx1m(self) -> float:
        return self.tx_override if self.tx_override is not None else self.tx_power_1m

    def avg20_rssi(self):
        if not self.avg_window:
            return None
        return sum(self.avg_window) / len(self.avg_window)

    def is_online(self, now: float) -> bool:
        return self.last_seen > 0.0 and (now - self.last_seen) <= 5.0

    def reset_filters(self):
        self.raw_window.clear()
        self.avg_window.clear()
        self.ema_rssi = None
        self.last_rssi = None
        self.last_seen = 0.0


class IndoorPositioningApp:
    def __init__(self, root: tk.Tk):
        self.root = root
        self.root.title("NHOM7 - Cau 2: BLE Indoor Positioning (8x8 Map)")
        self.root.geometry("1040x680")
        self.root.configure(bg="#ffffff")

        self.nodes = {
            nid: NodeState(nid, cfg["x"], cfg["y"])
            for nid, cfg in DEFAULT_NODES.items()
        }
        self.q: queue.Queue = queue.Queue()
        self.mode = "LIVE"  # "LIVE" or "SIM"
        self.scanning = False
        self.stop_event = threading.Event()
        self.worker_thread = None

        self.sim_true_pos = (3.0, 6.0)
        self.sim_seq = 0
        self.est_pos = None
        self.trail = deque(maxlen=25)
        self.current_room = "--"
        self.pending_room = None
        self.pending_count = 0

        self._build_ui()
        self.start_scan()
        self.root.after(150, self._tick)

    def _build_ui(self):
        mono = ("Monospace", 9)
        mono_bold = ("Monospace", 9, "bold")

        # Top header bar
        hdr = tk.Frame(self.root, bg="#ffffff", padx=12, pady=8)
        hdr.pack(fill=tk.X)

        left = tk.Frame(hdr, bg="#ffffff")
        left.pack(side=tk.LEFT, fill=tk.X, expand=True)
        tk.Label(
            left, text="NHOM 7 — HE THONG DINH VI TRONG NHA BLE (CAU 2)",
            fg="#111111", bg="#ffffff", font=("Monospace", 12, "bold"), anchor="w"
        ).pack(fill=tk.X)
        tk.Label(
            left, text="3 Nodes BLE (NHOM7_1 / NHOM7_2 / NHOM7_3 · 0x1221)  |  Weighted Grid Search Trilateration",
            fg="#444444", bg="#ffffff", font=("Monospace", 8), anchor="w"
        ).pack(fill=tk.X, pady=(1, 0))

        btns = tk.Frame(hdr, bg="#ffffff")
        btns.pack(side=tk.RIGHT)
        self.btn_mode = tk.Button(
            btns, text="Mode: LIVE BLE", command=self.toggle_mode,
            bg="#111111", fg="#ffffff", relief=tk.SOLID, bd=1,
            highlightthickness=0, padx=10, pady=3, font=mono_bold
        )
        self.btn_mode.pack(side=tk.LEFT, padx=(0, 6))

        tk.Button(
            btns, text="Reset Trail", command=self.reset_trail,
            bg="#f3f3f3", fg="#111111", relief=tk.SOLID, bd=1,
            highlightthickness=0, padx=8, pady=3, font=mono
        ).pack(side=tk.LEFT)

        tk.Frame(self.root, bg="#222222", height=1).pack(fill=tk.X, padx=12)

        # Main split: Left = 8x8 Map Canvas, Right = Position Banner + 3 Node Cards + Calibration
        body = tk.Frame(self.root, bg="#ffffff", padx=12, pady=10)
        body.pack(fill=tk.BOTH, expand=True)

        # Left Map Container
        map_col = tk.Frame(body, bg="#ffffff")
        map_col.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)

        self.var_banner = tk.StringVar(value="VI TRI HIEN TAI: DANG CHO 3 NODE BLE...")
        tk.Label(
            map_col, textvariable=self.var_banner,
            fg="#ffffff", bg="#111111", font=("Monospace", 11, "bold"),
            padx=10, pady=6, anchor="w"
        ).pack(fill=tk.X, pady=(0, 8))

        self.canvas = tk.Canvas(
            map_col, width=540, height=540, bg="#ffffff",
            highlightthickness=1, highlightbackground="#222222"
        )
        self.canvas.pack(fill=tk.BOTH, expand=True)
        self.canvas.bind("<Button-1>", self._on_map_click)
        self.canvas.bind("<B1-Motion>", self._on_map_click)
        self.canvas.bind("<Configure>", lambda _e: self._draw_map())

        # Right Info & Control Column
        right_col = tk.Frame(body, bg="#ffffff", width=390)
        right_col.pack(side=tk.RIGHT, fill=tk.Y, padx=(12, 0))
        right_col.pack_propagate(False)

        # Calibration Box
        cal_box = tk.Frame(right_col, bg="#f7f7f7", bd=1, relief=tk.SOLID, padx=8, pady=8)
        cal_box.pack(fill=tk.X, pady=(0, 8))
        tk.Label(
            cal_box, text="CAU HINH MO HINH & HIEU CHUAN",
            fg="#111111", bg="#f7f7f7", font=mono_bold, anchor="w"
        ).pack(fill=tk.X, pady=(0, 6))

        row1 = tk.Frame(cal_box, bg="#f7f7f7")
        row1.pack(fill=tk.X, pady=2)
        tk.Label(row1, text="Path-loss n:", bg="#f7f7f7", fg="#222222", font=mono).pack(side=tk.LEFT)
        self.var_n = tk.DoubleVar(value=2.2)
        tk.Spinbox(
            row1, from_=1.5, to=4.5, increment=0.1, textvariable=self.var_n,
            width=6, font=mono
        ).pack(side=tk.LEFT, padx=(4, 12))

        tk.Label(row1, text="Ti le (m/o):", bg="#f7f7f7", fg="#222222", font=mono).pack(side=tk.LEFT)
        self.var_scale = tk.DoubleVar(value=1.0)
        tk.Spinbox(
            row1, from_=0.1, to=3.0, increment=0.1, textvariable=self.var_scale,
            width=6, font=mono
        ).pack(side=tk.LEFT, padx=(4, 0))

        self.var_hint = tk.StringVar(
            value="LIVE: Dat 3 board o (0,8), (8,8), (8,0).\n"
                  "Bam 'Mode: LIVE BLE' de chuyen sang Mo phong keo chuot."
        )
        tk.Label(
            cal_box, textvariable=self.var_hint, bg="#f7f7f7", fg="#444444",
            font=("Monospace", 8), justify=tk.LEFT, anchor="w", wraplength=360
        ).pack(fill=tk.X, pady=(6, 0))

        # 3 Node Cards
        self.node_ui = {}
        for nid in (1, 2, 3):
            card = tk.Frame(right_col, bg="#ffffff", bd=1, relief=tk.SOLID, padx=8, pady=7)
            card.pack(fill=tk.X, pady=(0, 8))

            top_r = tk.Frame(card, bg="#ffffff")
            top_r.pack(fill=tk.X)
            v_title = tk.StringVar(value=f"NODE {nid} — ({int(DEFAULT_NODES[nid]['x'])},{int(DEFAULT_NODES[nid]['y'])})  [OFFLINE]")
            tk.Label(top_r, textvariable=v_title, bg="#ffffff", fg="#111111", font=mono_bold, anchor="w").pack(side=tk.LEFT)
            tk.Button(
                top_r, text="Cal 1m", command=lambda i=nid: self.calibrate_node_1m(i),
                bg="#f3f3f3", fg="#111111", relief=tk.SOLID, bd=1,
                highlightthickness=0, padx=5, pady=1, font=("Monospace", 8)
            ).pack(side=tk.RIGHT)

            v_env = tk.StringVar(value="Temp: -- °C   |   Hum: -- %")
            v_sig = tk.StringVar(value="RSSI: -- dBm  |  EMA: --  |  d: -- m")
            v_sub = tk.StringVar(value="Avg20: -- dBm  |  Tx1m: -59 dBm  |  Seq: --")

            tk.Label(card, textvariable=v_env, bg="#ffffff", fg="#111111",
                     font=("Monospace", 10, "bold"), anchor="w").pack(fill=tk.X, pady=(4, 2))
            tk.Label(card, textvariable=v_sig, bg="#ffffff", fg="#222222",
                     font=("Monospace", 8), anchor="w").pack(fill=tk.X)
            tk.Label(card, textvariable=v_sub, bg="#ffffff", fg="#555555",
                     font=("Monospace", 8), anchor="w").pack(fill=tk.X)

            self.node_ui[nid] = (v_title, v_env, v_sig, v_sub)

        # Status Footer
        self.var_status = tk.StringVar(value="Scanning for NHOM7_1, NHOM7_2, NHOM7_3...")
        tk.Label(
            right_col, textvariable=self.var_status, bg="#ffffff", fg="#333333",
            font=("Monospace", 8), anchor="w", wraplength=370, justify=tk.LEFT
        ).pack(fill=tk.X, side=tk.BOTTOM)

    def reset_trail(self):
        self.trail.clear()
        self._draw_map()

    def calibrate_node_1m(self, nid: int):
        node = self.nodes[nid]
        avg = node.avg20_rssi()
        if avg is None:
            self.var_status.set(f"Node {nid} chua co mau RSSI de hieu chuan 1m.")
            return
        node.tx_override = round(avg, 1)
        self.var_status.set(f"Da luu Tx1m cho Node {nid} = {node.tx_override:.1f} dBm (tu Avg20 RSSI).")

    def toggle_mode(self):
        self.trail.clear()
        for n in self.nodes.values():
            n.reset_filters()
        self.est_pos = None
        if self.mode == "LIVE":
            self.mode = "SIM"
            self.stop_scan()
            self.btn_mode.configure(text="Mode: SIMULATION", bg="#f3f3f3", fg="#111111")
            self.var_hint.set(
                "SIMULATION: Click hoac keo chuot tren ban do 8x8.\n"
                "Dau '+' la vi tri that, cham do la vi tri uoc luong tu RSSI nhieu."
            )
            self.var_status.set("Che do mo phong: hay click/keo chuot tren ban do.")
        else:
            self.mode = "LIVE"
            self.btn_mode.configure(text="Mode: LIVE BLE", bg="#111111", fg="#ffffff")
            self.var_hint.set(
                "LIVE: Dat 3 board o (0,8), (8,8), (8,0).\n"
                "Bam 'Mode: LIVE BLE' de chuyen sang Mo phong keo chuot."
            )
            self.start_scan()
        self._draw_map()

    def _on_map_click(self, event):
        if self.mode != "SIM":
            return
        gx, gy = self._pixel_to_grid(event.x, event.y)
        self.sim_true_pos = (max(0.0, min(GRID_MAX, gx)), max(0.0, min(GRID_MAX, gy)))
        self._draw_map()

    def start_scan(self):
        if self.scanning:
            return
        self.scanning = True
        self.stop_event.clear()
        self.var_status.set("Dang quet BLE tim NHOM7_1, NHOM7_2, NHOM7_3 (0x1221)...")
        self.worker_thread = threading.Thread(target=self._run_ble_loop, daemon=True)
        self.worker_thread.start()

    def stop_scan(self):
        self.scanning = False
        self.stop_event.set()

    def _run_ble_loop(self):
        asyncio.run(self._ble_scan_async())

    async def _ble_scan_async(self):
        def callback(device, adv_data):
            name = device.name or adv_data.local_name or ""
            mfg = adv_data.manufacturer_data or {}
            if COMPANY_ID in mfg or name.startswith(TARGET_PREFIX):
                payload = mfg.get(COMPANY_ID)
                if payload:
                    dec = decode_nhom7_payload(payload)
                    if dec and dec["node_id"] in (1, 2, 3):
                        dec["rssi"] = adv_data.rssi
                        dec["name"] = name or f"{TARGET_PREFIX}_{dec['node_id']}"
                        self.q.put(("pkt", dec))

        try:
            async with BleakScanner(detection_callback=callback):
                while not self.stop_event.is_set():
                    await asyncio.sleep(0.2)
        except Exception as exc:
            self.q.put(("err", str(exc)))

    def _safe_float(self, var, default):
        try:
            return float(var.get())
        except Exception:
            return default

    def _step_simulation(self, now: float):
        n_exp = self._safe_float(self.var_n, 2.2)
        scale = self._safe_float(self.var_scale, 1.0)
        tx, ty = self.sim_true_pos
        self.sim_seq = (self.sim_seq + 1) & 0xFF
        base_env = {
            1: (27.4, 62.5),
            2: (28.1, 60.2),
            3: (29.0, 57.8),
        }
        for nid, node in self.nodes.items():
            d_m = math.hypot(tx - node.x, ty - node.y) * scale
            ideal_rssi = distance_to_rssi(d_m, -59.0, n_exp)
            noisy_rssi = round(ideal_rssi + random.gauss(0.0, 1.4), 1)
            bt, bh = base_env[nid]
            node.push_sample(
                noisy_rssi,
                bt + random.uniform(-0.08, 0.08),
                bh + random.uniform(-0.25, 0.25),
                0.0,
                self.sim_seq,
                -59,
                False,
                now,
            )

    def _tick(self):
        now = time.time()
        if self.mode == "SIM":
            self._step_simulation(now)
        else:
            while not self.q.empty():
                kind, data = self.q.get_nowait()
                if kind == "err":
                    self.var_status.set(f"BLE Error: {data} (Chuyen sang SIMULATION de test thuat toan)")
                    self.stop_scan()
                elif kind == "pkt":
                    nid = data["node_id"]
                    if nid in self.nodes:
                        self.nodes[nid].push_sample(
                            float(data["rssi"]),
                            data["temp_c"],
                            data["hum_pct"],
                            data["press_hpa"],
                            data["seq"],
                            data["tx_power_1m"],
                            data["aht_real"] or data["bmp_real"],
                            now,
                        )
                        self.var_status.set(
                            f"Nhan goi tu {data['name']} (Seq #{data['seq']}, RSSI {data['rssi']} dBm)"
                        )

        n_exp = self._safe_float(self.var_n, 2.2)
        scale = max(self._safe_float(self.var_scale, 1.0), 0.05)

        anchors = []
        for nid in (1, 2, 3):
            node = self.nodes[nid]
            v_title, v_env, v_sig, v_sub = self.node_ui[nid]
            online = node.is_online(now)
            state_str = "SIM" if self.mode == "SIM" else ("ONLINE" if online else "OFFLINE")
            v_title.set(f"NODE {nid} — ({int(node.x)},{int(node.y)})  [{state_str}]")

            if online and node.ema_rssi is not None:
                tx1m = node.effective_tx1m()
                d_m = rssi_to_distance(node.ema_rssi, tx1m, n_exp)
                d_grid = d_m / scale
                anchors.append((node.x, node.y, d_grid))

                src_tag = "SIM" if self.mode == "SIM" else ("REAL" if node.is_real else "MOCK")
                v_env.set(f"Temp: {node.temp_c:.2f} °C   |   Hum: {node.hum_pct:.2f} %")
                v_sig.set(f"RSSI: {node.last_rssi:.0f} dBm | EMA: {node.ema_rssi:.1f} | d≈{d_m:.2f}m")
                avg20 = node.avg20_rssi()
                v_sub.set(f"Avg20: {avg20:.1f} dBm | Tx1m: {tx1m:.0f} | Seq #{node.seq} ({src_tag})")
            else:
                v_env.set("Temp: -- °C   |   Hum: -- %")
                v_sig.set("RSSI: -- dBm  |  EMA: --  |  d: -- m")
                v_sub.set(f"Avg20: -- dBm  |  Tx1m: {node.effective_tx1m():.0f} dBm  |  Seq: --")

        if len(anchors) >= 3:
            ex, ey = trilaterate_grid_search(anchors, GRID_MAX, 0.2)
            self.est_pos = (ex, ey)
            self.trail.append((ex, ey))

            room = coord_to_room(ex, ey)
            if room == self.current_room:
                self.pending_room = None
                self.pending_count = 0
            elif room == self.pending_room:
                self.pending_count += 1
                if self.pending_count >= 2:
                    self.current_room = room
                    self.pending_room = None
                    self.pending_count = 0
            else:
                self.pending_room = room
                self.pending_count = 1
            if self.current_room == "--":
                self.current_room = room

            self.var_banner.set(
                f"VI TRI HIEN TAI: {self.current_room.upper()}  —  Toa do ({ex:.1f}, {ey:.1f})"
            )
        else:
            self.var_banner.set(
                f"VI TRI HIEN TAI: CAN DU 3 NODE ONLINE (Hien co {len(anchors)}/3)"
            )

        self._draw_map()
        self.root.after(150, self._tick)

    def _map_geom(self):
        w = max(self.canvas.winfo_width(), 300)
        h = max(self.canvas.winfo_height(), 300)
        pad = 42
        size = min(w, h) - 2 * pad
        x0 = (w - size) / 2.0
        y0 = (h - size) / 2.0
        return x0, y0, size

    def _grid_to_pixel(self, gx: float, gy: float):
        x0, y0, size = self._map_geom()
        px = x0 + (gx / GRID_MAX) * size
        py = y0 + (1.0 - gy / GRID_MAX) * size
        return px, py

    def _pixel_to_grid(self, px: float, py: float):
        x0, y0, size = self._map_geom()
        gx = ((px - x0) / size) * GRID_MAX
        gy = (1.0 - (py - y0) / size) * GRID_MAX
        return gx, gy

    def _draw_map(self):
        c = self.canvas
        c.delete("all")
        x0, y0, size = self._map_geom()
        if size <= 40:
            return

        # Highlight active room lightly
        room_boxes = {
            "Phòng 1": (0, 0, 4, 4),
            "Phòng 2": (4, 0, 8, 4),
            "Phòng 3": (4, 4, 8, 8),
            "Phòng 4": (0, 4, 4, 8),
        }
        if self.current_room in room_boxes:
            rx1, ry1, rx2, ry2 = room_boxes[self.current_room]
            px1, py1 = self._grid_to_pixel(rx1, ry2)
            px2, py2 = self._grid_to_pixel(rx2, ry1)
            c.create_rectangle(px1, py1, px2, py2, fill="#f2f2f2", outline="")

        # 8x8 Grid lines & axis ticks
        for i in range(9):
            px, _ = self._grid_to_pixel(i, 0)
            _, py = self._grid_to_pixel(0, i)
            c.create_line(px, y0, px, y0 + size, fill="#dddddd", width=1)
            c.create_line(x0, py, x0 + size, py, fill="#dddddd", width=1)
            c.create_text(px, y0 + size + 16, text=str(i), fill="#444444", font=("Monospace", 9))
            c.create_text(x0 - 16, py, text=str(i), fill="#444444", font=("Monospace", 9))

        # Outer border + 4-room dividing walls (x=4, y=4)
        c.create_rectangle(x0, y0, x0 + size, y0 + size, outline="#111111", width=2)
        mx, my = self._grid_to_pixel(4.0, 4.0)
        c.create_line(mx, y0, mx, y0 + size, fill="#111111", width=3)
        c.create_line(x0, my, x0 + size, my, fill="#111111", width=3)

        # Room labels
        for name, (cx, cy) in [
            ("Phòng 1", (2.0, 2.0)),
            ("Phòng 2", (6.0, 2.0)),
            ("Phòng 3", (6.0, 6.0)),
            ("Phòng 4", (2.0, 6.0)),
        ]:
            px, py = self._grid_to_pixel(cx, cy)
            c.create_text(px, py, text=name, fill="#777777", font=("Monospace", 10, "bold"))

        # Distance circles + Node markers
        now = time.time()
        n_exp = self._safe_float(self.var_n, 2.2)
        scale = max(self._safe_float(self.var_scale, 1.0), 0.05)

        for nid, node in self.nodes.items():
            nx, ny = self._grid_to_pixel(node.x, node.y)
            online = node.is_online(now)
            if online and node.ema_rssi is not None:
                d_grid = rssi_to_distance(node.ema_rssi, node.effective_tx1m(), n_exp) / scale
                r_px = (d_grid / GRID_MAX) * size
                c.create_oval(nx - r_px, ny - r_px, nx + r_px, ny + r_px,
                              outline="#999999", dash=(4, 4), width=1)

            fill_col = "#16a34a" if online else "#aaaaaa"
            c.create_oval(nx - 9, ny - 9, nx + 9, ny + 9, fill=fill_col, outline="#111111", width=2)
            c.create_text(nx, ny, text=str(nid), fill="#ffffff", font=("Monospace", 8, "bold"))

            # Sensor readout tag next to each node
            dx = 12 if node.x < 4 else -12
            dy = 14 if node.y > 4 else -14
            anc = "w" if node.x < 4 else "e"
            if online and node.temp_c is not None:
                lbl = f"N{nid}: {node.temp_c:.1f}°C {node.hum_pct:.0f}%"
            else:
                lbl = f"N{nid}: offline"
            c.create_text(nx + dx, ny + dy, text=lbl, fill="#111111",
                          font=("Monospace", 8, "bold"), anchor=anc)

        # Simulation ground-truth crosshair
        if self.mode == "SIM":
            tx, ty = self._grid_to_pixel(*self.sim_true_pos)
            c.create_line(tx - 8, ty, tx + 8, ty, fill="#2563eb", width=2)
            c.create_line(tx, ty - 8, tx, ty + 8, fill="#2563eb", width=2)
            c.create_text(tx, ty - 14, text=f"True ({self.sim_true_pos[0]:.1f},{self.sim_true_pos[1]:.1f})",
                          fill="#2563eb", font=("Monospace", 8))

        # Movement trail
        if len(self.trail) >= 2:
            pts = []
            for gx, gy in self.trail:
                pts.extend(self._grid_to_pixel(gx, gy))
            c.create_line(*pts, fill="#f87171", width=2, smooth=True)

        # Estimated user position (red dot)
        if self.est_pos is not None:
            ux, uy = self._grid_to_pixel(*self.est_pos)
            c.create_oval(ux - 8, uy - 8, ux + 8, uy + 8, fill="#dc2626", outline="#111111", width=2)
            c.create_text(
                ux, uy + 16,
                text=f"({self.est_pos[0]:.1f}, {self.est_pos[1]:.1f})",
                fill="#dc2626", font=("Monospace", 9, "bold")
            )


if __name__ == "__main__":
    root = tk.Tk()
    app = IndoorPositioningApp(root)
    root.protocol("WM_DELETE_WINDOW", lambda: (app.stop_scan(), root.destroy()))
    root.mainloop()
