# ĐỒ ÁN MÔN HỌC 2026 — NHOM7
Hệ thống đo & thu nhận dữ liệu môi trường (Nhiệt độ, Độ ẩm, Áp suất) trên **EFR32xG21 (BRD4180B + BRD4001A)** sử dụng **2 cảm biến với 2 chuẩn giao tiếp khác nhau (AHT20 I2C + BMP280 SPI)**, hiển thị **Memory LCD**, quảng bá **BLE (`NHOM7`)**, giao tiếp **UART 2 chiều với App PC viết bằng C**, lưu trữ **SQLite + Supabase Cloud** và **Dashboard đồ thị + giải mã BLE**.

---

## 1. Cấu trúc thư mục
- **Firmware EFR32xG21 (Simplicity Studio 6 / VS Code):**
  - `/home/trithuc/SimplicityStudio/v6_workspace/bt_soc_empty/`
  - Bản sao các file nguồn firmware trong repo: `firmware/`
- **App PC viết bằng C (Linux / Windows):**
  - `pc_app/` (`main.c`, `serial_port.c/.h`, `proto.c/.h`, `db.c/.h`, `cloud_sync.c/.h`, `third_party/sqlite3.*`, `Makefile`)
- **Web Dashboard đồ thị & Giải mã BLE Advertising:**
  - `web_dashboard/index.html`, `web_dashboard/run_dashboard.sh`

---

## 2. Sơ đồ nối dây phần cứng (EXP Header trên BRD4001A)

> **Lưu ý quan trọng:** Module **BMP280 phải là loại 6 chân** (có `CSB`, `SDO`) để đấu chuẩn **SPI** (khác chuẩn **I2C** của AHT20). Không dùng module gộp 4 chân I2C chung.

| Cảm biến | Chân trên cảm biến | Chân EXP Header (BRD4001A) | Chân MCU (EFR32xG21) | Ghi chú |
| :--- | :--- | :--- | :--- | :--- |
| **AHT20 (I2C0)** | `VCC` | `EXP_20` | `3V3` | Nguồn 3.3V |
| | `GND` | `EXP_1` | `GND` | Mass chung |
| | `SCL` | `EXP_7` | `PB00` | `I2C0_SCL` |
| | `SDA` | `EXP_9` | `PB01` | `I2C0_SDA` |
| **BMP280 (SPI - USART2)** | `VCC` | `EXP_20` | `3V3` | Nguồn 3.3V |
| | `GND` | `EXP_1` | `GND` | Mass chung |
| | `SDA / SDI` | `EXP_4` | `PC00` | `SPI_MOSI` |
| | `SDO` | `EXP_6` | `PC01` | `SPI_MISO` |
| | `SCL / SCK` | `EXP_8` | `PC02` | `SPI_CLK` |
| | `CSB` | `EXP_11` | `PD02` | **CS riêng** (active LOW, tách khỏi CS `PC03` của LCD) |

### Chuyển từ Mock sang Cảm biến thật:
- Hiện tại `SENSORS_AUTO_MOCK_FALLBACK` trong `sensors.h` đang để `1`:
  - Khi **chưa cắm cảm biến**, firmware tự sinh dữ liệu `MOCK` biến thiên mượt để test LCD, BLE, UART, App C và CSDL.
  - Khi **cắm AHT20 và BMP280 thật**, hệ thống tự động nhận và chuyển sang `REAL` (hoặc gõ lệnh `6` trong App C để `$REINIT` ngay không cần reset).
  - Trước khi demo chính thức, đổi `#define SENSORS_AUTO_MOCK_FALLBACK 0` trong `sensors.h` (và nạp lại) nếu muốn bắt buộc dùng phần cứng thật.

---

## 3. Hướng dẫn chạy App PC (C) + Dashboard

### Bước 1: Biên dịch & chạy App PC (`pc_app`)
```bash
cd /home/trithuc/Projects/th_gtmt/pc_app
make
./nhom7_pc --port /dev/ttyACM0
```
Các lệnh điều khiển nhanh khi đang chạy:
- `1 <ms>` : Đổi chu kỳ lấy mẫu (`500..60000` ms) — phản ánh ngay lên **Memory LCD**
- `2 <ms>` : Đổi chu kỳ quảng bá BLE (`100..10000` ms)
- `3 <0|1|2>` : Đổi bộ lọc (`0=RAW`, `1=SMA`, `2=EMA`)
- `4 <1|2|3>` : Chọn chế độ hiển thị (`1=AHT20`, `2=BMP280`, `3=ALL`)
- `5` : Đồng bộ cấu hình từ MCU (`$GET_CFG`)
- `6` : Quét lại cảm biến I2C/SPI (`$REINIT`)
- `7` : Thống kê SQLite (`MIN / AVG / MAX` + số bản ghi chờ sync)
- `8 [from] [to]` : Truy vấn bản ghi từ SQLite
- `9` : Đẩy đồng bộ lên Supabase & kiểm tra đọc lại từ xa
- `m <dT> <dH> <dP>` : Chỉnh độ lệch mock (centi-units) để test cảnh báo ngưỡng

### Bước 2: Bật đồng bộ Cloud Supabase (tùy chọn để đạt F4 - 1.5/1.5đ)
1. Tạo project miễn phí trên [Supabase](https://supabase.com).
2. Vào **SQL Editor**, chạy nội dung file `pc_app/supabase_schema.sql`.
3. Copy `pc_app/supabase.conf.example` thành `pc_app/supabase.conf` và điền `SUPABASE_URL` + `SUPABASE_KEY` (`anon public`).
4. Chạy lại `./nhom7_pc`: App C tự động lưu SQLite local trước, đẩy HTTPS lên Supabase qua OpenSSL, và tự **retry** nếu mất mạng!

### Bước 3: Mở Web Dashboard & Giải mã BLE
```bash
cd /home/trithuc/Projects/th_gtmt/web_dashboard
./run_dashboard.sh
```
Mở trình duyệt tại `http://localhost:8080`:
- Xem **3 biểu đồ thời gian thực** (Nhiệt độ, Độ ẩm, Áp suất), thống kê Min/Avg/Max, cảnh báo ngưỡng.
- Có thể chọn đọc từ **Local SQLite (`data.json`)** hoặc trực tiếp từ **Supabase REST API**.
- Dùng mục **BLE Advertising Scanner & Packet Decoder** để quét `NHOM7` (Web Bluetooth trên Chrome) hoặc dán chuỗi hex Manufacturer Data (`0xFF`, Company ID `0x1221`) từ app **Simplicity Connect** để giải mã trực tiếp.

---

## 4. Đặc tả khung gói tin

### Khung UART (`115200 8N1`, XOR Checksum `*XX\r\n`)
- **MCU $\rightarrow$ PC:**
  `$DATA,<seq>,<temp_aht>,<hum_aht>,<press_bmp>,<temp_bmp>,<filter>,<sample_ms>,<adv_ms>,<mask>,<MOCK|REAL>*XX\r\n`
  `$CFG,<sample_ms>,<adv_ms>,<filter>,<mask>,<aht_ok>,<bmp_ok>*XX\r\n`
  `$ACK,<cmd>,<val>*XX\r\n` / `$ERR,<reason>*XX\r\n`
- **PC $\rightarrow$ MCU:**
  `$SET_SAMPLE,<ms>*XX\r\n`, `$SET_ADV,<ms>*XX\r\n`, `$SET_FILTER,<0|1|2>*XX\r\n`, `$SET_MODE,<1|2|3>*XX\r\n`, `$GET_CFG*XX\r\n`, `$REINIT*XX\r\n`

### Gói BLE Advertising (`24 / 31` byte)
- `[0..2]` Flags: `02 01 06`
- `[3..16]` Manufacturer Specific (`0xFF`): `0D FF 21 12` + `temp_cdeg(int16 LE)` + `hum_cpct(uint16 LE)` + `press_pa(uint32 LE)` + `seq(uint8)` + `flags(uint8: bit0-1=filter, bit2=aht_real, bit3=bmp_real)`
- `[17..23]` Complete Local Name (`0x09`): `06 09 "NHOM7"`
