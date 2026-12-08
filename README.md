# ĐỒ ÁN MÔN HỌC 2026 — NHÓM 7 (CÂU 1)

**Thành viên:**
- Phan Phi Phàm — `23207092`
- Nguyễn Trí Thức — `23207115`
- Mạc Quang Khải — `23207130`
- Phạm Quốc Trung — `23207132`

---

## 1. Những gì đã hoàn thành
- **Firmware EFR32MG21 (`firmware/`):**
  - Đọc 2 cảm biến thật qua 2 chuẩn: **AHT20 (`I2C0`: PB00/PB01)** và **BMP280 (`SPI USART2`: PC00/PC01/PC02/PD02, SPI Mode 3)**, tự dò lại cảm biến nếu lỏng dây.
  - Hiển thị thông số, chu kỳ lấy mẫu, bộ lọc (`RAW/SMA/EMA`) và trạng thái `REAL/MOCK` lên **Memory LCD**.
  - Phát quảng bá **BLE (`NHOM7`, Company ID `0x1221`)** và giao tiếp **UART 2 chiều (`115200 baud`)** với PC.
- **App PC viết bằng C (`pc_app/`):**
  - `nhom7_gui`: Giao diện cửa sổ **GTK 3** phong cách Kỹ thuật/Lab, điều khiển chu kỳ đo, chu kỳ BLE, bộ lọc, chế độ hiển thị, vẽ đồ thị Cairo live, lưu & truy vấn **SQLite (`nhom7_data.db`)** kèm thống kê `Min/Avg/Max`.
  - `nhom7_pc`: Phiên bản CLI tương tác trên terminal.
- **App bắt & giải mã BLE (`ble_scanner/ble_app.py`):**
  - Quét gói quảng bá `NHOM7`, giải mã trực tiếp Nhiệt độ, Độ ẩm, Áp suất, RSSI, `Seq`, `Filter`, `REAL/MOCK`.
- **Web Dashboard (`web_dashboard/index.html`):**
  - Đọc `data.json` từ SQLite (hoặc Supabase Cloud) để vẽ 3 biểu đồ trực quan.

---

## 2. Sơ đồ nối dây nhanh (EXP Header — BRD4001A)
> Dùng nguồn **`EXP_20 (3V3)`** và **`EXP_1 (GND)`** (tránh `EXP_18 (5V)`).

- **AHT20 (I2C0):** `VCC -> EXP_20`, `GND -> EXP_1`, `SCL -> EXP_7 (PB00)`, `SDA -> EXP_9 (PB01)`
- **BMP280 6 chân (SPI):** `VCC -> EXP_20`, `GND -> EXP_1`, `SDA/SDI -> EXP_4 (PC00)`, `SDO -> EXP_6 (PC01)`, `SCL/SCK -> EXP_8 (PC02)`, `CSB -> EXP_11 (PD02)`

---

## 3. Cài đặt nhanh & chạy trên mọi máy (Linux / macOS / Windows)

### Cài thư viện cần thiết (1 lần duy nhất)
- **Ubuntu/Debian:** `sudo apt install build-essential libssl-dev libgtk-3-dev pkg-config python3-venv python3-tk`
- **macOS:** `brew install openssl gtk+3 pkg-config python-tk`
- **Windows (MSYS2 UCRT64):** `pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-gtk3 mingw-w64-ucrt-x86_64-pkgconf make`

### Nạp firmware xuống board
```bash
bash flash.sh                      # Tự dò Commander & file *_0x0000.s37
bash flash.sh boot                 # Board có sẵn Gecko Bootloader (0x4000)
bash flash.sh /duong/dan/fw.s37    # Hoặc chỉ định trực tiếp file .s37
```

### Build & chạy App PC (C)
```bash
cd pc_app
make                 # Tự build nhom7_pc (CLI) + nhom7_gui (GTK3 nếu có)
./nhom7_gui          # Tự dò cổng COM/ttyACM/cu.usbmodem -> bấm Connect
# Hoặc chỉ định cổng thủ công: ./nhom7_gui /dev/ttyACM0  |  ./nhom7_pc --port COM7
```

### Chạy App quét BLE
```bash
bash ble_scanner/run_ble_scanner.sh   # Tự tạo .venv & cài bleak nếu chưa có
# Windows (PowerShell): pip install -r ble_scanner/requirements.txt && python ble_scanner/ble_app.py
```

### Chạy Web Dashboard (tùy chọn)
```bash
bash web_dashboard/run_dashboard.sh        # Mặc định cổng 8080 (hoặc truyền cổng khác: ... 8081)
# Mở http://localhost:8080
```

---

## 4. Cách test nhanh
1. **Kiểm tra trạng thái:** Memory LCD, `nhom7_gui` và `ble_app.py` đều hiện **`REAL`**.
2. **Test AHT20:** Thở nhẹ hơi ấm vào AHT20 → Độ ẩm tăng lên ~75–95%, Nhiệt độ tăng nhẹ.
3. **Test BMP280:** Áp suất phòng bình thường ~1005–1015 hPa; chạm nhẹ tay lên BMP280 thấy `Temp BMP280` tăng; đưa vào túi nilon bóp nhẹ hoặc nâng/hạ độ cao sẽ thấy áp suất thay đổi.
4. **Test cấu hình UART:** Đổi `Sample (ms)` (`500` / `2000`), `Filter` (`RAW/SMA/EMA`), `Mode` (`AHT20/BMP280/ALL`) trên `nhom7_gui` → Memory LCD và đồ thị cập nhật theo ngay.
