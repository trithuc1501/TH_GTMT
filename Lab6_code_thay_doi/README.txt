LAB 6 - BLE MESH - CAC FILE DA THEM / SUA
Nhom: 23207134, 23207115, 23207130, 23207092

Ky hieu trong code:
  // >>> [THEM] ...   ... // <<< [HET THEM]   : doan code them moi
  // >>> [SUA]  ...   ... // <<< [HET SUA]    : doan code sua lai so voi code mau
  ...  // [THEM] / [SUA]                      : thay doi tren 1 dong
  Trong file .slcp: "# [THEM] Phu luc x" = component/cau hinh them theo Phu luc.

Cach dung: chep de (overwrite) cac file vao dung thu muc cua project tuong ung:
  server/      -> btmesh_soc_vendor_server/
  client/      -> btmesh_soc_vendor_client/
  provisioner/ -> btmesh_soc_vendor_provisioner/
Sau do mo file .slcp trong Simplicity Studio -> Force Generation -> Build.
Cac file main.c, app.h, config.c, config.h giu nguyen nhu code mau nen khong co trong zip.

---------------------------------------------------------------------------
SERVER (Model ID 0x1111)
  app.c          : [SUA] giai ma 4 opcode:
                     0x01 cam bien  -> in nhiet do C/F, do am
                     0x02 MSSV      -> in tung MSSV (Bai 1)
                     0x03 uptime    -> in console + LCD (Bai 2)
                     0x04 LED       -> in console + LCD, bat/tat 2 LED that (Bai 2)
                   [SUA] factory reset: xoa NVM roi reboot
                   [SUA] nettx (2,2): moi goi phat 3 lan
  my_model_def.h : [THEM] opcode student_id (0x2), uptime_status (0x3), led_status (0x4)
  .slcp          : [THEM] Log, USART vcom, Board Control (VCOM), Vendor Model, Test,
                   Button Press, WSTK LCD, Simple LED (led0, led1)
  config/btmeshconf/dcd_config.btmeshconf (JSON, khong ghi comment duoc):
                   [THEM] Vendor Model: Company ID 0x1221, Model ID 0x1111

CLIENT (Model ID 0x2222)
  app.c          : [THEM] danh sach MSSV, ham send_data() dung chung
                   [THEM] PB0 nhanh  -> gui uptime        (Bai 2)
                          PB1 nhanh  -> gui trang thai LED (Bai 2)
                          giu PB0    -> gui MSSV           (Bai 1)
                          giu PB1    -> gui du lieu cam bien
                   [THEM] bo dem 2 bit tang moi 5 s, hien len 2 LED that
                   [SUA] factory reset: xoa NVM roi reboot
                   [SUA] nettx (2,2)
  my_model_def.h : [THEM] 3 opcode moi (giong server)
  .slcp          : nhu server + [THEM] Relative Humidity and Temperature sensor (Mock)
  config/btmeshconf/dcd_config.btmeshconf:
                   [THEM] Vendor Model: Company ID 0x1221, Model ID 0x2222

PROVISIONER
  app.c          : [THEM] chi cap phat 2 board cua nhom (loc theo dia chi BLE)
                     -> NEU DOI BOARD thi sua mang my_boards[] (dia chi in trong log beacon)
                   [SUA] NetKey/AppKey rieng cua nhom (ghep tu MSSV) thay cho khoa chung
                     trong tai lieu (cac nhom dung chung khoa + dia chi 0x2001/0x2002 se
                     nghe nham goi tin cua nhau -> cau hinh bi timeout 0x7)
                   [THEM] tu gui lai (toi da 5 lan) khi buoc cau hinh bi timeout
                   [THEM] nettx (2,2), timeout cau hinh 10 s
  .slcp          : [THEM] Log, USART vcom, Board Control, Vendor Model, Test, Button Press,
                   WSTK LCD, Factory Reset, Btmesh Provisioner, Configuration Client
                   [THEM] cau hinh stack theo Phu luc 11 (max provisioned devices,
                   appkeys, netkeys, foundation client cmds, friendships = 4)
  config/btmeshconf/dcd_config.btmeshconf:
                   [THEM] Configuration Client (0x0001) vao Main (Phu luc 12)
