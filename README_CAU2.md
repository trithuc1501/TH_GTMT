# ĐẶC TẢ KỸ THUẬT & HỢP ĐỒNG LÀM VIỆC SONG SONG — CÂU 2 (NHÓM 7)

> **Mục đích tài liệu:** Chốt toàn bộ giao diện giao tiếp (Interface Contract), sơ đồ mặt bằng và phân công công việc để **Nhánh Firmware (Giai đoạn 1 & 2)** và **Nhánh Smartphone App (Giai đoạn 3+)** có thể phát triển **song song, độc lập** mà khi ghép nối không bị lệch dữ liệu.

---

## 1. Phân công công việc song song

| Nhánh | Phụ trách | Phạm vi công việc |
| :--- | :--- | :--- |
| **Nhánh A — Phần cứng & Firmware** | Thành viên làm GĐ 1 & 2 | Kiểm tra 3 kit `BRD4180B + BRD4001A` + 3 cảm biến `AHT20`; nâng cấp firmware Câu 1 thành 3 Node Beacon (`NHOM07_1..3`); hiển thị LCD; nạp & test phát BLE song song. |
| **Nhánh B — Smartphone App** | Thành viên làm GĐ 3+ | Viết App di động quét BLE, xin quyền, lọc & giải mã gói Manufacturer Data `0x1221`, lọc nhiễu RSSI, tính tọa độ $(x, y)$, ánh xạ 4 phòng và vẽ giao diện trực quan. |

---

## 2. Chốt thông số Phần cứng & Đấu nối (Giai đoạn 1)

- **Số lượng thiết bị:** **3 bộ** giống nhau hoàn toàn:
  - Kit: `BRD4180B` (EFR32xG21) + `BRD4001A` Mainboard.
  - Cảm biến: **3 × AHT20** (chuẩn `I2C0`).
  - Nguồn tạm thời: Cắm **USB Laptop** (gạt công tắc nguồn trên `BRD4001A` sang vị trí **`AEM`**).
- **Sơ đồ đấu nối I2C0 chuẩn cho cả 3 kit (giữ nguyên như Câu 1):**

| Chân AHT20 | Chân EXP Header (`BRD4001A`) | Chân MCU (`EFR32xG21`) |
| :--- | :--- | :--- |
| `VCC` | `EXP_20` | `3V3` (tránh nhầm sang `EXP_18` 5V) |
| `GND` | `EXP_1` | `GND` |
| `SCL` | `EXP_7` | `PB00` (`I2C0_SCL`) |
| `SDA` | `EXP_9` | `PB01` (`I2C0_SDA`) |

> **Lưu ý quan trọng cho Firmware GĐ 2:** Ở code Câu 1 ([sensors.c](file:///home/hairui/Project/Giaotiepmaytinh/2_Thuc_Hanh_Nhom7/TH_GTMT/firmware/sensors.c#L237)), biến `is_mock` được tính là `!(aht.valid && bmp.valid)` và `sensors_reprobe()` có dò `BMP280` trên bus SPI dùng chung với LCD. Khi chuyển sang Câu 2 (chỉ dùng **AHT20**), cần **bỏ qua kiểm tra BMP280** và đặt `is_mock = !aht.valid` để LCD báo đúng **`REAL`** khi cắm AHT20 thật.

---

## 3. Chốt Bản đồ, Hệ tọa độ & Vị trí đặt 3 Beacon

### 3.1. Kích thước lưới & Phân chia 4 phòng
- **Lưới ma trận logic:** **`8 × 8`**, tọa độ liên tục $x \in [0.0,\; 7.0]$, $y \in [0.0,\; 7.0]$.
- **Gốc tọa độ $(0, 0)$:** Góc dưới-trái của Phòng 1.
- **Tỉ lệ thực tế (Scale) dự kiến cho không gian rộng:**
  - Khuyến nghị: **`1 đơn vị lưới = 0.5 m`** $\rightarrow$ vùng lưới $7 \times 7$ bước tương ứng **`3.5 m × 3.5 m`** (mặt bằng 4 phòng `4 m × 4 m`).
  - *(App sẽ thiết kế tham số `scale_m_per_unit` chỉnh được trực tiếp trên giao diện để linh hoạt khi quay demo thực tế).*

| Phòng | Vùng tọa độ liên tục | Ô ma trận nguyên (`clamp(round(x), 0, 7)`) |
| :--- | :--- | :--- |
| **Phòng 1** | $x < 3.5, \; y < 3.5$ | $x \in [0, 3], \; y \in [0, 3]$ |
| **Phòng 2** | $x \ge 3.5, \; y < 3.5$ | $x \in [4, 7], \; y \in [0, 3]$ |
| **Phòng 3** | $x < 3.5, \; y \ge 3.5$ | $x \in [0, 3], \; y \in [4, 7]$ |
| **Phòng 4** | $x \ge 3.5, \; y \ge 3.5$ | $x \in [4, 7], \; y \in [4, 7]$ |

### 3.2. Tọa độ cố định 3 Beacon (Tam giác cân đối xứng)

```text
  y = 7.0 +-----------------+-----------------+ (7, 7)
          |                 N3 (3.5, 7.0)     |
          |     PHONG 3      ^      PHONG 4   |
          |    x:[0..3]      |     x:[4..7]   |
          |    y:[4..7]      |     y:[4..7]   |
  y = 3.5 +------------------+----------------+
          |     PHONG 1      |      PHONG 2   |
          |    x:[0..3]      |     x:[4..7]   |
          |    y:[0..3]      |     y:[0..3]   |
  y = 0.0 N1 (0.0, 0.0) -----+------------- N2 (7.0, 0.0)
         x=0.0             x=3.5            x=7.0
```

| Beacon | `NODE_ID` | Device Name | Tọa độ lưới $(x, y)$ | Giá trị đóng gói (`× 10`) | Vị trí đặt thực tế (nếu `1 đơn vị = 0.5m`) |
| :--- | :---: | :--- | :---: | :---: | :--- |
| **Node 1** | `1` | `NHOM07_1` | `(0.0, 0.0)` | `pos_x=0`, `pos_y=0` | Góc dưới-trái Phòng 1 |
| **Node 2** | `2` | `NHOM07_2` | `(7.0, 0.0)` | `pos_x=70`, `pos_y=0` | Cách Node 1 sang phải **`3.5 m`** |
| **Node 3** | `3` | `NHOM07_3` | `(3.5, 7.0)` | `pos_x=35`, `pos_y=70` | Chính giữa cạnh $N_1 N_2$ (`1.75 m`), tiến lên **`3.5 m`** |

- **Thuật toán định vị phía App:** Dùng **Grid Search Weighted Least-Squares** trên miền $[0..7] \times [0..7]$ (ưu tiên trọng số $w_i = 1 / d_i^2$) để ước lượng được cả 4 phòng (kể cả góc Phòng 3 và Phòng 4 nằm ngoài tam giác) mà không bị văng ra khỏi bản đồ.

---

## 4. Hợp đồng Gói tin BLE Advertising (Interface Contract)

> **Yêu cầu bắt buộc:** Cả Firmware và App phải tuân thủ tuyệt đối từng byte bên dưới. Mọi thay đổi định dạng đều phải cập nhật lại bảng này trước khi code.

### 4.1. Cấu hình phát sóng RF & Timing
- **Loại gói tin:** Legacy BLE Advertising (`31 bytes` tối đa, Non-extended).
- **Chu kỳ quảng bá (`adv_interval_ms`):** **`100 ms`** (khuyến nghị `100–150 ms`, thống nhất cả 3 node để App nhận nhiều mẫu RSSI liên tục).
- **Chu kỳ đọc AHT20 (`sample_period_ms`):** **`1000 ms`** (1 giây cập nhật giá trị cảm biến & tăng `seq` thêm 1).
- **Công suất phát TX Power:** Cả 3 node phải đặt **cùng 1 mức công suất** (dùng mặc định hoặc hạ về `0 dBm` nếu quay trong vùng hẹp để tránh bão hòa RSSI; sẽ chốt sau khi đo thử thực tế).
- **Bộ lọc dữ liệu cảm biến trên MCU:** `FILTER_EMA` (như Câu 1).

### 4.2. Cấu trúc khung gói Advertising (`27 bytes` / tối đa `31 bytes`)

| Offset gói BLE | Độ dài | AD Type | Nội dung | Giá trị Hex / Mô tả |
| :---: | :---: | :--- | :--- | :--- |
| `0..2` | 3 B | `0x01` (Flags) | LE General Discoverable + BR/EDR Not Supported | `02 01 06` |
| `3..12` | 10 B | `0x09` (Complete Local Name) | Tên thiết bị đúng 8 ký tự ASCII | `09 09` + `"NHOM07_1"` / `"NHOM07_2"` / `"NHOM07_3"` |
| `13..26` | 14 B | `0xFF` (Manufacturer Specific) | Header `4 B` + Payload Câu 2 `10 B` | `0D FF 21 12` + `<10 byte payload>` |

- **Company ID:** **`0x1221`** (trên đường truyền Little-Endian là `21 12`).

### 4.3. Chi tiết 10 byte Payload Manufacturer Data (mã hóa Binary Little-Endian)

Khi App Android/Python lấy dữ liệu qua Company ID `0x1221` (tức bỏ 4 byte header `0D FF 21 12`), mảng `payload[0..9]` có cấu trúc chính xác như sau:

| Byte index | Tên trường | Kiểu C / Kotlin | Độ phân giải & Miền giá trị | Giải thích |
| :---: | :--- | :--- | :--- | :--- |
| `0` | `node_id` | `uint8` / `UByte` | `1`, `2`, hoặc `3` | Định danh node cứng (không sợ OS cache tên BLE). |
| `1` | `seq` | `uint8` / `UByte` | `0..255` (quay vòng) | Tăng +1 mỗi lần đọc cảm biến xong; giúp App phát hiện gói mới / node sống. |
| `2..3` | `temp_cdeg` | `int16_t LE` / `Short LE` | `0.01 °C` (VD `2845` = `28.45 °C`) | Nhiệt độ AHT20 đã qua bộ lọc. Byte `2` là LSB, byte `3` là MSB. |
| `4..5` | `hum_cpct` | `uint16_t LE` / `UShort LE` | `0.01 %RH` (VD `6420` = `64.20 %`) | Độ ẩm AHT20 đã qua bộ lọc. Byte `4` là LSB, byte `5` là MSB. |
| `6` | `tx_power_1m` | `int8_t` / `Byte` (có dấu) | `dBm` (VD `-59` = `0xC5`) | RSSI tham chiếu tại khoảng cách `1.0 m` của node (dùng làm mặc định cho công thức tính khoảng cách). |
| `7` | `pos_x_d10` | `uint8` / `UByte` | `x × 10` (VD `35` = `3.5`) | Tọa độ X cố định trên lưới `8 × 8`. |
| `8` | `pos_y_d10` | `uint8` / `UByte` | `y × 10` (VD `70` = `7.0`) | Tọa độ Y cố định trên lưới `8 × 8`. |
| `9` | `flags` | `uint8` / `UByte` | Bitmask trạng thái | `bit 0`: `1 = AHT20 REAL`, `0 = MOCK`<br>`bit 1..2`: `filter` (`0=RAW`, `1=SMA`, `2=EMA`)<br>`bit 3..7`: dự phòng (`0`). |

### 4.4. Test Vector chuẩn (Dùng để 2 bên kiểm thử độc lập)
Giả sử **Node 3 (`NHOM07_3`)** tại tọa độ **`(3.5, 7.0)`**, đo được **`28.45 °C`** (`2845 = 0x0B1D`), **`64.20 %RH`** (`6420 = 0x1914`), `seq = 10` (`0x0A`), `tx_power_1m = -59 dBm` (`0xC5`), cảm biến **`REAL`** (`bit 0 = 1`) + **`EMA`** (`bits 1..2 = 2` $\rightarrow$ `flags = 0x05`):

- **10 byte Payload (`0x1221`):**
  `03 0A 1D 0B 14 19 C5 23 46 05`
  - `03` $\rightarrow$ `node_id = 3`
  - `0A` $\rightarrow$ `seq = 10`
  - `1D 0B` $\rightarrow$ `0x0B1D = 2845` $\rightarrow$ `28.45 °C`
  - `14 19` $\rightarrow$ `0x1914 = 6420` $\rightarrow$ `64.20 %RH`
  - `C5` $\rightarrow$ `(int8)0xC5 = -59 dBm`
  - `23` $\rightarrow$ `0x23 = 35` $\rightarrow$ `pos_x = 3.5`
  - `46` $\rightarrow$ `0x46 = 70` $\rightarrow$ `pos_y = 7.0`
  - `05` $\rightarrow$ `0b00000101` $\rightarrow$ `REAL = true`, `filter = EMA (2)`
- **Toàn bộ 27 byte gói Advertising:**
  `02 01 06 09 09 4E 48 4F 4D 30 37 5F 33 0D FF 21 12 03 0A 1D 0B 14 19 C5 23 46 05`

---

## 5. Checklist kiểm thử độc lập & Ghép nối (Integration)

### Khi làm song song:
- **Nhánh A (Firmware):**
  1. Cắm 3 bộ kit + 3 AHT20, đảm bảo cả 3 Memory LCD đều hiện **`NODE 1` / `NODE 2` / `NODE 3`**, trạng thái **`REAL`**, nhiệt độ & độ ẩm nhảy đúng khi thổi hơi ấm.
  2. Mở *Simplicity Connect* trên điện thoại kiểm tra thấy đủ `NHOM07_1`, `NHOM07_2`, `NHOM07_3` và đối chiếu chuỗi Manufacturer Data `0x1221` đúng 10 byte theo Test Vector mục 4.4.
- **Nhánh B (App):**
  1. Viết Unit Test cho hàm giải mã bằng đúng Test Vector mục 4.4 (`03 0A 1D 0B 14 19 C5 23 46 05`).
  2. Test thuật toán định vị và giao diện bản đồ bằng dữ liệu RSSI giả lập (di chuyển qua cả 4 phòng) trước khi nhận 3 kit thật.

### Khi ghép nối 2 nhánh (Bước chuyển sang Giai đoạn 4):
1. Bật cả 3 kit cùng lúc $\rightarrow$ App nhận đủ 3 Node với `node_id = 1, 2, 3`, `seq` tăng đều và giá trị `T / H` cập nhật đúng.
2. Đặt điện thoại cách từng kit đúng **`1.0 m`**, đo RSSI trung bình trong 10 giây của cả 3 kit để chốt giá trị hiệu chuẩn **`tx_power_1m`** và hệ số suy hao **`n`** tại địa điểm quay demo.
