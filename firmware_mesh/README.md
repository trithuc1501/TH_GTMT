# Câu 3 – Hệ thống BLE Mesh (3 board, phát triển từ Lab 6)

Đề yêu cầu tối thiểu 3 thiết bị: 1 Provisioner và 2 node Mesh. Nhóm dùng đúng 3 board như Lab 6, mỗi board kiêm thêm một vai trò:

| Board | Project | Vai trò trong đề | Làm gì |
|---|---|---|---|
| 1 | `btmesh_soc_vendor_provisioner` | **Provisioner + Relay Node** | Cấp phát và cấu hình Client/Server (như Lab 6). Sau đó dùng vendor model **0x3333** của chính nó để nhận gói của Client (nhóm `0xC003`) rồi chuyển tiếp tới Server (nhóm `0xC002`). |
| 2 | `btmesh_soc_vendor_client` | **Client Node + thiết bị quảng bá BLE** | Đọc **AHT20 (I²C) + BMP280 (SPI)** bằng driver câu 1, xử lý → nén → mã hoá rồi publish lên Mesh. Đồng thời quảng bá BLE thường tên `NHOM07` (định dạng câu 1) cho ứng dụng quét BLE. |
| 3 | `btmesh_soc_vendor_server` | **Server Node** | Giải mã và kiểm tra gói, loại gói trùng, đếm gói mất, gửi ACK về Client. Xuất khung `$DATA` qua UART để **pc_app câu 1 lưu thẳng vào SQLite và đồng bộ MySQL**. |

```
 AHT20 ─I2C─┐                                                     ┌─UART $DATA─> PC: nhom7_gui ─> SQLite ─> MySQL
 BMP280─SPI─┤ CLIENT (0x2222) ──Mesh 0xC003──> RELAY (0x3333, trên ──Mesh 0xC002──> SERVER (0x1111)
            │   lọc EMA, hợp nhất                board Provisioner)                     │ giải mã + kiểm tra
            │   nén 8 B + AES-CTR                không có khoá E2E:                      │
            │                                    chỉ thấy seq + bản mã                   │
            │  <──────────────── ACK seq (0x05) qua nhóm 0xC001 ────────────────────────┘
            └─BLE adv "NHOM07" (500 ms)   ──> ble_scanner / Simplicity Connect
```

Client publish tới `0xC003` với TTL = 0 (chỉ tới hàng xóm trực tiếp) và Server không subscribe `0xC003`, nên **mọi gói dữ liệu bắt buộc phải đi qua Relay**. Log của Relay có cả `seq` để đối chiếu từng gói ở 3 node.

> Muốn so sánh khi không có Relay: đặt `RELAY_VIA_PROVISIONER 0` trong `provisioner/app.c`, factory reset rồi cấp phát lại. Lúc đó Client publish thẳng `0xC002`.
> Có board thứ 4 thì vẫn giữ nguyên code: chỉ cần chạy firmware câu 1 trên board đó (nó đã quảng bá `NHOM07`).

## Địa chỉ và opcode (`my_model_def.h`, Provisioner dùng cùng giá trị)

| Thông số | Giá trị |
|---|---|
| Company ID | `0x1221` |
| Model | Server `0x1111`, Client `0x2222`, Relay `0x3333` |
| `0xC001` | Server → Client: ACK |
| `0xC002` | Relay → Server: dữ liệu |
| `0xC003` | Client → Relay: dữ liệu |
| Opcode `0x01` | Dữ liệu cảm biến, 8 byte |
| Opcode `0x05` | ACK, 2 byte = `seq` Server đã nhận |
| NetKey/AppKey | Khoá riêng của nhóm (ghép từ MSSV, giữ nguyên từ Lab 6) |

## Xử lý, nén và bảo mật dữ liệu

**Xử lý (Client):**
- Driver câu 1 kiểm tra CRC‑8 của AHT20, kiểm tra Chip ID và dải đo của BMP280, rồi lọc EMA α = 0.3. Nếu mất cảm biến, firmware tự chuyển sang giá trị giả lập (cờ `MOCK`).
- Hợp nhất nhiệt độ của 2 cảm biến: lấy trung bình khi cả hai cảm biến thật; nếu chỉ một cảm biến thật thì dùng cảm biến đó.
- **Gửi khi thay đổi (deadband)** ở chế độ TIẾT KIỆM: chỉ publish khi ΔT ≥ 0,10 °C, ΔH ≥ 0,5 %RH, ΔP ≥ 0,2 hPa, khi cờ MOCK đổi, hoặc sau 10 mẫu (heartbeat). Số mẫu bị bỏ được ghi ở `suppressed`/`Skip`.
- **Server:** loại gói có giá trị ngoài dải vật lý (dấu hiệu sai khoá hoặc gói hỏng), loại gói trùng theo `seq` và phát hiện gói mất qua khoảng trống `seq`. Relay cũng bỏ gói trùng.

**Nén:** 4 số `float` và `seq` (16 byte nhị phân, khoảng 40 byte nếu gửi dạng chữ) được nén thành **8 byte fixed‑point**:

| Byte | Trường | Đơn vị |
|---|---|---|
| 0–1 | `seq` (uint16, gửi dạng rõ) | – |
| 2–3 | nhiệt độ (int16) | 0,01 °C |
| 4–5 | độ ẩm (uint16, 14 bit) + **bit 15 = cờ MOCK** | 0,01 %RH |
| 6–7 | áp suất (uint16) | 0,1 hPa |

8 byte là mức tối đa của **một segment Mesh** (11 byte access − 3 byte opcode vendor). Nhờ vậy mỗi mẫu chỉ là 1 gói trên sóng, không phải phân mảnh (segmentation) và không cần ACK của tầng transport. Kết quả là ít lần phát hơn, ít gói mất hơn và tốn ít năng lượng hơn.

**Bảo mật (3 lớp):**
1. Lớp Mesh chuẩn: NetKey và AppKey dùng **AES‑CCM** (mã hoá + MIC), có chống replay theo IV index và sequence number.
2. **Mã hoá đầu‑cuối AES‑128‑CTR** ở tầng ứng dụng (`mesh_codec.c`). Khoá E2E khác AppKey và chỉ Client với Server biết, nên **Relay giải được lớp Mesh nhưng không đọc được giá trị cảm biến**: log Relay chỉ in bản mã. Nonce = `"N7M3" | seq`. AES đã được kiểm tra với vector chuẩn FIPS‑197 và NIST SP 800‑38A (`make -C tests`).
3. Khoá mạng riêng của nhóm và (tuỳ chọn) chỉ cấp phát các board có trong `my_boards[]`: đặt `ONLY_MY_BOARDS 1` khi làm gần nhóm khác.

Giới hạn cần nêu trong báo cáo: CTR không tự chống sửa gói (tính toàn vẹn dựa vào MIC của lớp Mesh ở từng chặng); `seq` 16 bit lặp lại sau 65 536 gói (khoảng 36 giờ ở chu kỳ 2 s).

## Tạo project trong Simplicity Studio (giống Lab 6)

Bộ thư mục này làm theo cách của Lab 6: **chép đè file vào project rồi Force Generation**.

1. Tạo 3 project "Bluetooth Mesh – SoC Empty" (SDK 2024.6.2, BRD4180B) với đúng tên `btmesh_soc_vendor_provisioner`, `btmesh_soc_vendor_client`, `btmesh_soc_vendor_server`. Cũng có thể ghi đè lên 3 project Lab 6 sẵn có, vì Lab 6 đã được lưu trong `Lab6_code_thay_doi.zip`.
2. Chép **toàn bộ** nội dung `provisioner/`, `client/`, `server/` (kể cả thư mục `config/`) vào project tương ứng và chọn Overwrite all. Studio có hỏi giữ hay ghi đè file config thì chọn **giữ file của nhóm**.
3. Mở file `.slcp` → **Force Generation** → Build. File `.slcp` đã khai báo sẵn các component:
   - Client: bỏ `sensor_rht_mock` và `simple_led` (vì PD02 = CS của BMP280), thêm `i2cspm` (instance `inst`, PB00/PB01) và `SL_BT_CONFIG_USER_ADVERTISERS = 1`.
   - Server: VCOM không dùng flow control, giống câu 1.
   - Provisioner: DCD có thêm vendor model `0x3333`.
4. Nối dây cảm biến **chỉ trên board Client**, giống hệt câu 1 (bảng nối chân trong `README.md` gốc): AHT20 SCL = PB00 (EXP_7), SDA = PB01 (EXP_9); BMP280 MOSI = PC00, MISO = PC01, SCK = PC02, CS = PD02.

Cả 3 firmware đã được build thử với toolchain GNU ARM 12.2 của Studio (SDK 2024.6.2) và **không có warning** (`-Wall -Wextra`). Bản build thử chỉ mô phỏng phần autogen nên vẫn phải Force Generation trên Studio.

## Chạy hệ thống

1. Factory reset Client và Server: giữ PB0 hoặc PB1 rồi nhấn Reset.
2. Factory reset Provisioner: giữ PB0 rồi nhấn Reset. Log phải có dòng `Relay subscribe 0xC003: 0x0`.
3. Trên Provisioner: nhấn PB0 để quét beacon, **giữ PB0 khoảng 1 s** để cấp phát node đầu tiên thấy được. Chờ `Configuration complete` rồi làm tiếp cho node thứ hai. Nên cấp phát Server trước.
4. Client tự đo mỗi 2 s. Nút trên Client:
   - **PB0**: gửi ngay 1 gói và in thống kê.
   - **PB1**: đổi chế độ **TK** (tiết kiệm, deadband) ↔ **ĐO** (gửi mọi mẫu, dùng khi đo mất gói và độ trễ).
5. Cắm Server vào PC và chạy `pc_app/nhom7_gui <cổng COM của Server>`. Dữ liệu hiện lên đồ thị, lưu `nhom7_data.db` và đồng bộ MySQL như câu 1. Nên đổi Device ID trong trang Cấu hình thành `MESH-NHOM7` để tách khỏi dữ liệu câu 1. Server chỉ nhận dữ liệu: `GET_CFG` được trả lời bằng `$CFG`, còn lệnh `SET_*` bị từ chối bằng `$ERR,MESH_SERVER_READONLY`.
6. Ứng dụng quét BLE: `ble_scanner/` (hoặc Simplicity Connect) thấy Client dưới tên `NHOM07`, với payload giống câu 1.

**Quan sát dữ liệu ở từng node (115200 8N1):**

| Node | Log tiêu biểu |
|---|---|
| Client | `TX seq=12 T=25.31C ...`, `plain : ...`, `cipher: ...`, `ACK seq=12 RTT=48 ms`, `STAT sent= acked= loss= rtt_avg= min= max=` |
| Relay | `RELAY seq=12 0x2002 -> 0xC002, 8 B ban ma: ...`, LCD `Fwd n Dup m` |
| Server | `# RX tu 0x2001 cipher: ...`, `$DATA,12,...*XX`, `# MAT 1 goi truoc seq=..`, `# STAT rx= lost= dup= bad= loss=` |

## Đánh giá hệ thống (task T05)

Chưa có số đo thật: **chỉ điền bảng sau khi chạy trên board**, và ghi rõ điều kiện đo (khoảng cách, vật cản, chế độ, thời gian đo).

| Tiêu chí | Cách đo | Lấy số ở đâu |
|---|---|---|
| **Tỷ lệ mất gói** | Client ở chế độ ĐO, chạy ≥ 300 gói (khoảng 10 phút). Lặp lại ở 1 m / 5 m / qua tường, và với `RELAY_VIA_PROVISIONER` 1 so với 0. | `STAT` của Server (`lost/(rx+lost)`, tính theo khoảng trống `seq`). `STAT` của Client (`1 − acked/sent`, tính cả ACK bị mất nên là cận trên). Hoặc trong DB: `SELECT COUNT(*), MAX(seq)-MIN(seq)+1 FROM measurements WHERE device_id='MESH-NHOM7';` |
| **Độ trễ** | RTT = thời gian từ lúc Client publish tới lúc nhận ACK. Độ trễ một chiều ≈ RTT/2. Lưu ý chiều đi có 2 chặng (qua Relay), chiều về 1 chặng. | `rtt_avg/min/max` trong `STAT` của Client, dòng `ACK seq=.. RTT=..` |
| **Năng lượng** | Simplicity Studio → Tools → **Energy Profiler** → Start Energy Capture trên board Client, ghi dòng trung bình trong 60 s cho các trường hợp: (a) chế độ TK, (b) chế độ ĐO, (c) nettx `(2,2)` so với `(0,0)`. Năng lượng mỗi gói ≈ ΔI × 3,3 V × thời gian xung TX. | Ảnh chụp Energy Profiler |
| **Bảo mật** | So sánh `plain` và `cipher` ở Client, bản mã ở Relay, giá trị đã giải ở Server. Thử đổi 1 byte khoá E2E ở Server: gói bị loại (`bad` tăng). Thử provision bằng khoá chung của tài liệu: không vào được mạng của nhóm. | Log 3 node |

**Các biện pháp hướng tới tiết kiệm năng lượng đã áp dụng:**
- Gửi khi thay đổi (deadband + heartbeat).
- Gói chỉ 1 segment.
- Tắt relay trên Client (node lá).
- Đọc AHT20 bất đồng bộ bằng timer (không vòng chờ), để MCU vào EM1/EM2 khi rảnh.
- Chu kỳ quảng bá BLE 500 ms (`ADV_INTERVAL_DEFAULT_MS`, tăng lên để tiết kiệm hơn).

Giới hạn: node Mesh phải quét liên tục để nhận gói, nên dòng nền vẫn cao. Muốn giảm thật sâu thì Client phải là **Low Power Node** có Friend (Server), nhưng cách này chưa được làm.

## Kiểm thử trên PC

```bash
make -C tests      # AES theo vector chuẩn + nén/giải nén + mã hoá/giải mã + 2 bản codec giống nhau
```
`mesh_codec.[ch]` và `my_model_def.h` có 2 bản giống hệt nhau ở `client/` và `server/`. Sửa một bản thì chép sang bản kia, vì test sẽ báo lỗi nếu hai bản khác nhau.
