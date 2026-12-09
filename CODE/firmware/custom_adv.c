#include "custom_adv.h"
#include "sl_bluetooth.h"
#include "app_assert.h"
#include <string.h>

/* 28-byte legacy BLE advertising packet (max 31 bytes), backward-compatible with Cau 1:
 * [0..2]   Flags: 0x02, 0x01, 0x06
 * [3..18]  Manufacturer Specific (0xFF):
 *          len=15, type=0xFF, company_lo(0x21), company_hi(0x12),
 *          [0..1] temp_cdeg(i16 LE), [2..3] hum_cpct(u16 LE),
 *          [4..7] press_pa(u32 LE),  [8] seq(u8), [9] flags(u8),
 *          [10] node_id(u8),         [11] tx_power_1m(i8)
 * [19..27] Complete Local Name: len=8, type=0x09, "NHOM7_1" / "NHOM7_2" / "NHOM7_3"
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
  uint8_t  node_id;
  int8_t   tx_power_1m;

  uint8_t  len_name;
  uint8_t  type_name;
  char     name[7];
} nhom7_adv_packet_t;

static uint8_t s_adv_handle = 0xFFu;
static uint16_t s_adv_interval_ms = ADV_INTERVAL_DEFAULT_MS;
static uint8_t s_node_id = NODE_ID_DEFAULT;
static int8_t s_tx_power_1m = ADV_TX_POWER_1M_DEFAULT;
static nhom7_adv_packet_t s_pkt;
static bool s_started = false;

static void build_packet(const sensor_reading_t *r, uint8_t filter_mode)
{
  s_pkt.len_flags  = 0x02u;
  s_pkt.type_flags = 0x01u;
  s_pkt.val_flags  = 0x06u;

  s_pkt.len_manuf  = 15u; /* 1 (type) + 2 (company) + 12 (payload) */
  s_pkt.type_manuf = 0xFFu;
  s_pkt.company_lo = (uint8_t)(ADV_COMPANY_ID & 0xFFu);
  s_pkt.company_hi = (uint8_t)((ADV_COMPANY_ID >> 8) & 0xFFu);

  if (r != NULL) {
    /* Use AHT20 temp if present (or mock); fall back to BMP280 temp on BMP-only nodes */
    int32_t temp_val = (r->aht_real || r->is_mock) ? r->temp_aht_cdeg : r->temp_bmp_cdeg;
    s_pkt.temp_cdeg = (int16_t)temp_val;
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
  s_pkt.node_id     = s_node_id;
  s_pkt.tx_power_1m = s_tx_power_1m;

  s_pkt.len_name  = 8u; /* 1 (type) + 7 ("NHOM7_X") */
  s_pkt.type_name = 0x09u;
  memcpy(s_pkt.name, ADV_DEVICE_NAME_PREF, 6u);
  s_pkt.name[6]   = (char)('0' + (s_node_id % 10u));
}

static uint32_t ms_to_ble_units(uint16_t ms)
{
  /* 1 BLE unit = 0.625 ms -> units = ms * 1.6 = (ms * 8) / 5 */
  uint32_t u = ((uint32_t)ms * 8u) / 5u;
  if (u < 32u) u = 32u;       /* 20 ms minimum */
  if (u > 16384u) u = 16384u; /* ~10.24 s */
  return u;
}

void custom_adv_init(uint16_t interval_ms, uint8_t node_id, int8_t tx_power_1m)
{
  sl_status_t sc;
  int16_t set_power = 0;
  s_adv_interval_ms = interval_ms;
  s_node_id = node_id;
  s_tx_power_1m = tx_power_1m;

  sc = sl_bt_advertiser_create_set(&s_adv_handle);
  app_assert_status(sc);

  /* Fix TX power across all 3 nodes for consistent RSSI distance estimation */
  (void)sl_bt_advertiser_set_tx_power(s_adv_handle, ADV_TX_POWER_TENTH_DBM, &set_power);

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

void custom_adv_set_node(uint8_t node_id, int8_t tx_power_1m)
{
  s_node_id = node_id;
  s_tx_power_1m = tx_power_1m;
  if (!s_started || s_adv_handle == 0xFFu) {
    return;
  }
  s_pkt.node_id = s_node_id;
  s_pkt.tx_power_1m = s_tx_power_1m;
  s_pkt.name[6] = (char)('0' + (s_node_id % 10u));
  (void)sl_bt_legacy_advertiser_set_data(s_adv_handle, 0u,
                                         sizeof(s_pkt), (const uint8_t *)&s_pkt);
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
