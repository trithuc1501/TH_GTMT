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
  - Phát quảng bá **BLE (`NHOM07`, Company ID `0x1221`, 9 byte BCD decimal: `T_AHT`, `H_AHT`, `P_BMP`, `T_BMP`)** và giao tiếp **UART 2 chiều (`115200 baud`)** với PC.
- **App PC viết bằng C (`pc_app/`):**
  - `nhom7_gui`: Giao diện cửa sổ **GTK 3** phong cách Kỹ thuật/Lab, điều khiển chu kỳ đo, chu kỳ BLE, bộ lọc, chế độ hiển thị, vẽ đồ thị Cairo live, lưu & truy vấn **SQLite (`nhom7_data.db`)** kèm thống kê `Min/Avg/Max`.
  - `nhom7_pc`: Phiên bản CLI tương tác trên terminal.
- **App bắt & giải mã BLE (`ble_scanner/ble_app.py`):**
  - Quét gói quảng bá `NHOM07`, giải mã trực tiếp 9 byte BCD gồm Nhiệt độ AHT20, Độ ẩm, Áp suất BMP280, Nhiệt độ BMP280 và RSSI.
- **Web Dashboard (`web_dashboard/index.html`):**
  - Đọc `data.json` từ SQLite (hoặc Supabase Cloud) để vẽ 3 biểu đồ trực quan.

---

## 2. Sơ đồ nối dây nhanh (EXP Header — BRD4001A)
> Dùng nguồn **`EXP_20 (3V3)`** và **`EXP_1 (GND)`** (tránh `EXP_18 (5V)`).

- **AHT20 (I2C0):** `VCC -> EXP_20`, `GND -> EXP_1`, `SCL -> EXP_7 (PB00)`, `SDA -> EXP_9 (PB01)`
- **BMP280 6 chân (SPI):** `VCC -> EXP_20`, `GND -> EXP_1`, `SDA/SDI -> EXP_4 (PC00)`, `SDO -> EXP_6 (PC01)`, `SCL/SCK -> EXP_8 (PC02)`, `CSB -> EXP_11 (PD02)`

---

## 3. Cách nạp code & chạy hệ thống

### Nạp firmware xuống board
Mở project `bt_soc_empty_4` trong **Simplicity Studio** (`/home/hairui/SimplicityStudio/v5_workspace/bt_soc_empty_4`), bấm **Build** và **Flash** trực tiếp xuống board.
*(Bản sao mã nguồn firmware được lưu tại `firmware/`.)*

### Build & chạy App PC (C)
```bash
cd pc_app
make
./nhom7_gui /dev/ttyACM0   # Mở app -> bấm Connect
```

### Chạy App quét BLE
```bash
rfkill unblock bluetooth
bash ble_scanner/run_ble_scanner.sh
```

### Chạy Web Dashboard (tùy chọn)
```bash
bash web_dashboard/run_dashboard.sh
# Mở http://localhost:8080
```

---

## 4. Cách test nhanh
1. **Kiểm tra trạng thái:** Memory LCD, `nhom7_gui` và `ble_app.py` đều hiện **`REAL`**.
2. **Test AHT20:** Thở nhẹ hơi ấm vào AHT20 → Độ ẩm tăng lên ~75–95%, Nhiệt độ tăng nhẹ.
3. **Test BMP280:** Áp suất phòng bình thường ~1005–1015 hPa; chạm nhẹ tay lên BMP280 thấy `Temp BMP280` tăng; đưa vào túi nilon bóp nhẹ hoặc nâng/hạ độ cao sẽ thấy áp suất thay đổi.
4. **Test cấu hình UART:** Đổi `Sample (ms)` (`500` / `2000`), `Filter` (`RAW/SMA/EMA`), `Mode` (`AHT20/BMP280/ALL`) trên `nhom7_gui` → Memory LCD và đồ thị cập nhật theo ngay.
