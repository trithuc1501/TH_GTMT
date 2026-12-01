#include "custom_adv.h"
#include "sl_bluetooth.h"
#include "app_assert.h"
#include <string.h>

/* 24-byte legacy BLE advertising packet (max 31 bytes):
 * [0..2]   Flags: 0x02, 0x01, 0x06
 * [3..16]  Manufacturer Specific (0xFF):
 *          len=13, type=0xFF, company_lo, company_hi,
 *          temp_cdeg(i16), hum_cpct(u16), press_pa(u32), seq(u8), flags(u8)
 * [17..23] Complete Local Name: len=6, type=0x09, "NHOM7"
 */
typedef struct __attribute__((packed)) {
  uint8_t  len_flags;
  uint8_t  type_flags;
  uint8_t  val_flags;

  uint8_t  len_manuf;
  uint8_t  type_manuf;
  uint8_t  company_lo;
  uint8_t  company_hi;
  int16_t  temp_cdeg;
  uint16_t hum_cpct;
  uint32_t press_pa;
  uint8_t  seq;
  uint8_t  flags;

  uint8_t  len_name;
  uint8_t  type_name;
  char     name[5];
} nhom7_adv_packet_t;

static uint8_t s_adv_handle = 0xFFu;
static uint16_t s_adv_interval_ms = ADV_INTERVAL_DEFAULT_MS;
static nhom7_adv_packet_t s_pkt;
static bool s_started = false;

static void build_packet(const sensor_reading_t *r, uint8_t filter_mode)
{
  s_pkt.len_flags  = 0x02u;
  s_pkt.type_flags = 0x01u;
  s_pkt.val_flags  = 0x06u;

  s_pkt.len_manuf  = 13u; /* 1 (type) + 2 (company) + 10 (payload) */
  s_pkt.type_manuf = 0xFFu;
  s_pkt.company_lo = (uint8_t)(ADV_COMPANY_ID & 0xFFu);
  s_pkt.company_hi = (uint8_t)((ADV_COMPANY_ID >> 8) & 0xFFu);

  if (r != NULL) {
    s_pkt.temp_cdeg = (int16_t)r->temp_aht_cdeg;
    s_pkt.hum_cpct  = (uint16_t)r->hum_aht_cpct;
    s_pkt.press_pa  = r->press_bmp_pa;
    s_pkt.seq       = (uint8_t)(r->seq & 0xFFu);
    s_pkt.flags     = (uint8_t)((filter_mode & 0x03u)
                                | (r->aht_real ? 0x04u : 0x00u)
                                | (r->bmp_real ? 0x08u : 0x00u));
  } else {
    s_pkt.temp_cdeg = 0;
    s_pkt.hum_cpct  = 0;
    s_pkt.press_pa  = 0;
    s_pkt.seq       = 0;
    s_pkt.flags     = (uint8_t)(filter_mode & 0x03u);
  }

  s_pkt.len_name  = 6u;
  s_pkt.type_name = 0x09u;
  memcpy(s_pkt.name, ADV_DEVICE_NAME, 5u);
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
                                        sizeof(s_pkt), (const uint8_t *)&s_pkt);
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
                                         sizeof(s_pkt), (const uint8_t *)&s_pkt);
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
                                         sizeof(s_pkt), (const uint8_t *)&s_pkt);
  (void)sl_bt_legacy_advertiser_start(s_adv_handle, sl_bt_legacy_advertiser_connectable);
}
