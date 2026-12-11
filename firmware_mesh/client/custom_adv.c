#include "custom_adv.h"
#include "sl_bluetooth.h"
#include "app_assert.h"
#include <stdio.h>
#include <string.h>

/* Legacy BLE advertising packet (max 31 bytes):
 * [0..2]   Flags: 0x02, 0x01, 0x06
 * [3..10]  Complete Local Name (0x09): "NHOM07" (8 bytes)
 * [11..23] Manufacturer Specific (0xFF), BCD decimal payload (13 bytes):
 *          len=12, type=0xFF, company_lo, company_hi,
 *          temp_bcd[2] (AHT20 XX.XX C), hum_bcd[2] (AHT20 XX.XX %),
 *          press_bcd[3] (BMP280 XXXX.XX hPa), temp_bmp_bcd[2] (BMP280 XX.XX C)
 */
typedef struct __attribute__((packed)) {
  uint8_t  len_flags;
  uint8_t  type_flags;
  uint8_t  val_flags;

  uint8_t  len_name;
  uint8_t  type_name;
  char     name[6];

  uint8_t  len_manuf;
  uint8_t  type_manuf;
  uint8_t  company_lo;
  uint8_t  company_hi;
  uint8_t  temp_bcd[2];
  uint8_t  hum_bcd[2];
  uint8_t  press_bcd[3];
  uint8_t  temp_bmp_bcd[2];
} nhom7_adv_packet_t;

static uint8_t s_adv_handle = 0xFFu;
static uint16_t s_adv_interval_ms = ADV_INTERVAL_DEFAULT_MS;
static nhom7_adv_packet_t s_pkt;
static uint8_t s_pkt_len = sizeof(nhom7_adv_packet_t);
static bool s_started = false;

static uint8_t to_bcd(uint32_t v)
{
  uint32_t d = v % 100u;
  return (uint8_t)(((d / 10u) << 4) | (d % 10u));
}

static void build_packet(const sensor_reading_t *r, uint8_t filter_mode)
{
  (void)filter_mode;
  s_pkt.len_flags  = 0x02u;
  s_pkt.type_flags = 0x01u;
  s_pkt.val_flags  = 0x06u;

  s_pkt.len_name   = 7u; /* 1 (type) + 6 ("NHOM07") */
  s_pkt.type_name  = 0x09u;
  memcpy(s_pkt.name, ADV_DEVICE_NAME, 6u);

  s_pkt.len_manuf  = 12u; /* 1 (type) + 2 (company) + 9 (BCD payload) */
  s_pkt.type_manuf = 0xFFu;
  s_pkt.company_lo = (uint8_t)(ADV_COMPANY_ID & 0xFFu);
  s_pkt.company_hi = (uint8_t)((ADV_COMPANY_ID >> 8) & 0xFFu);

  if (r != NULL) {
    int t_cdeg = (int)r->temp_aht_cdeg;
    uint32_t t_abs = (uint32_t)((t_cdeg < 0) ? 0 : t_cdeg);
    if (t_abs > 9999u) {
      t_abs = 9999u;
    }
    uint32_t h_cpct = (uint32_t)r->hum_aht_cpct;
    if (h_cpct > 9999u) {
      h_cpct = 9999u;
    }
    uint32_t p_pa = r->press_bmp_pa;
    if (p_pa > 999999u) {
      p_pa = 999999u;
    }
    int tb_cdeg = (int)r->temp_bmp_cdeg;
    uint32_t tb_abs = (uint32_t)((tb_cdeg < 0) ? 0 : tb_cdeg);
    if (tb_abs > 9999u) {
      tb_abs = 9999u;
    }

    s_pkt.temp_bcd[0]     = to_bcd(t_abs / 100u);
    s_pkt.temp_bcd[1]     = to_bcd(t_abs % 100u);
    s_pkt.hum_bcd[0]      = to_bcd(h_cpct / 100u);
    s_pkt.hum_bcd[1]      = to_bcd(h_cpct % 100u);
    s_pkt.press_bcd[0]    = to_bcd(p_pa / 10000u);
    s_pkt.press_bcd[1]    = to_bcd((p_pa / 100u) % 100u);
    s_pkt.press_bcd[2]    = to_bcd(p_pa % 100u);
    s_pkt.temp_bmp_bcd[0] = to_bcd(tb_abs / 100u);
    s_pkt.temp_bmp_bcd[1] = to_bcd(tb_abs % 100u);
  } else {
    memset(s_pkt.temp_bcd, 0, sizeof(s_pkt.temp_bcd));
    memset(s_pkt.hum_bcd, 0, sizeof(s_pkt.hum_bcd));
    memset(s_pkt.press_bcd, 0, sizeof(s_pkt.press_bcd));
    memset(s_pkt.temp_bmp_bcd, 0, sizeof(s_pkt.temp_bmp_bcd));
  }

  s_pkt_len = (uint8_t)sizeof(nhom7_adv_packet_t);
}

static uint32_t ms_to_ble_units(uint16_t ms)
{
  /* 1 BLE unit = 0.625 ms -> units = ms * 1.6 = (ms * 8) / 5 */
  uint32_t u = ((uint32_t)ms * 8u) / 5u;
  if (u < 32u) u = 32u;       /* 20 ms minimum */
  if (u > 16384u) u = 16384u; /* ~10.24 s */
  return u;
}

void custom_adv_init(uint16_t interval_ms)
{
  sl_status_t sc;
  s_adv_interval_ms = interval_ms;

  sc = sl_bt_advertiser_create_set(&s_adv_handle);
  app_assert_status(sc);

  uint32_t units = ms_to_ble_units(s_adv_interval_ms);
  sc = sl_bt_advertiser_set_timing(s_adv_handle, units, units, 0, 0);
  app_assert_status(sc);

  sc = sl_bt_advertiser_set_channel_map(s_adv_handle, 7u);
  app_assert_status(sc);

  build_packet(NULL, 0u);
  sc = sl_bt_legacy_advertiser_set_data(s_adv_handle, 0u,
                                        s_pkt_len, (const uint8_t *)&s_pkt);
  app_assert_status(sc);

  sc = sl_bt_legacy_advertiser_start(s_adv_handle, sl_bt_legacy_advertiser_connectable);
  app_assert_status(sc);
  s_started = true;
}

void custom_adv_update(const sensor_reading_t *reading, uint8_t filter_mode)
{
  if (!s_started || s_adv_handle == 0xFFu) {
    return;
  }
  build_packet(reading, filter_mode);
  (void)sl_bt_legacy_advertiser_set_data(s_adv_handle, 0u,
                                         s_pkt_len, (const uint8_t *)&s_pkt);
}

void custom_adv_set_interval(uint16_t interval_ms)
{
  s_adv_interval_ms = interval_ms;
  if (!s_started || s_adv_handle == 0xFFu) {
    return;
  }
  (void)sl_bt_advertiser_stop(s_adv_handle);
  uint32_t units = ms_to_ble_units(s_adv_interval_ms);
  (void)sl_bt_advertiser_set_timing(s_adv_handle, units, units, 0, 0);
  (void)sl_bt_legacy_advertiser_start(s_adv_handle, sl_bt_legacy_advertiser_connectable);
}

void custom_adv_restart(void)
{
  if (!s_started || s_adv_handle == 0xFFu) {
    return;
  }
  (void)sl_bt_legacy_advertiser_set_data(s_adv_handle, 0u,
                                         s_pkt_len, (const uint8_t *)&s_pkt);
  (void)sl_bt_legacy_advertiser_start(s_adv_handle, sl_bt_legacy_advertiser_connectable);
}
