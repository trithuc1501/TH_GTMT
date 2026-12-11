/* Cau 3 NHOM7 - CLIENT NODE (phat trien tu client Lab 6, Model ID 0x2222)
 *
 *   AHT20 (I2C) + BMP280 (SPI)  --(driver cau 1, loc EMA, kiem tra CRC/dai do)-->
 *   xu ly: hop nhat 2 nhiet do + gui khi thay doi (deadband) / gui deu (che do do)
 *   nen 16 B -> 8 B (1 segment)  ->  AES-128-CTR dau-cuoi  ->  publish 0xC003 (Relay)
 *   Dong thoi quang ba BLE thuong "NHOM07" (cung dinh dang cau 1) cho app quet BLE.
 *   Nhan ACK (opcode 0x05) tu Server qua 0xC001 -> do RTT va ty le mat goi.
 *
 *   PB0 nhan nhanh : gui ngay 1 goi + in thong ke
 *   PB1 nhan nhanh : doi che do  TIET KIEM (deadband) <-> DO (gui moi mau)
 *   Giu PB0/PB1 khi reset : factory reset (xoa NVM, cho cap phat lai)
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "em_common.h"
#include "app_assert.h"
#include "app_log.h"
#include "sl_status.h"
#include "app.h"
#include "gatt_db.h"

#include "sl_btmesh_api.h"
#include "sl_bt_api.h"
#include "app_timer.h"
#include "nvm3_default.h"
#include "sl_sleeptimer.h"

#include "my_model_def.h"
#include "mesh_codec.h"
#include "sensors.h"
#include "aht20.h"
#include "custom_adv.h"

#include "app_button_press.h"
#include "sl_simple_button.h"
#include "sl_simple_button_instances.h"

#define EX_B0_PRESS            (1u << 5)
#define EX_B1_PRESS            (1u << 6)
#define BUTTON_PRESS_BUTTON_0  0
#define NAME_BUF_LEN           20

/* Deadband: chi gui khi thay doi du lon, hoac sau HEARTBEAT_SAMPLES mau (tiet kiem nang luong) */
#define DB_TEMP_CDEG           10    /* 0.10 C   */
#define DB_HUM_CPCT            50    /* 0.50 %RH */
#define DB_PRESS_DHPA          2     /* 0.2 hPa  */
#define HEARTBEAT_SAMPLES      10
#define RTT_SLOTS              32u   /* so goi dang cho ACK toi da */
#define STAT_EVERY             10u   /* in thong ke moi 10 goi */

#ifdef SL_CATALOG_BTMESH_WSTK_LCD_PRESENT
#include "sl_btmesh_wstk_lcd.h"
#define lcd_print(...) sl_btmesh_LCD_write(__VA_ARGS__)
#else
#define lcd_print(...)
#endif

/* LCD mesh chep chuoi bang strcpy vao dong 21 ky tu -> luon cat chuoi truoc khi ghi */
static void lcd_printf(uint8_t row, const char *fmt, ...)
{
  char line[22];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(line, sizeof(line), fmt, ap);
  va_end(ap);
  lcd_print(line, row);
}

/* sensors.c (cau 1) doc bo loc tu bien toan cuc nay */
sys_config_t g_sys_cfg = {
  .sample_period_ms = SAMPLE_PERIOD_MS,
  .adv_interval_ms  = ADV_INTERVAL_DEFAULT_MS,
  .filter_mode      = FILTER_EMA,
  .display_mask     = DISPLAY_MASK_ALL
};

static my_model_t my_model = {
  .elem_index = PRIMARY_ELEMENT,
  .vendor_id = VENDOR_ID,
  .model_id = MY_VENDOR_CLIENT_ID,
  .publish = 1,
  .opcodes_len = NUMBER_OF_OPCODES,
  .opcodes_data = {sensor_status, sensor_ack}
};

static uint16_t my_address = 0;
static bool s_mesh_ready = false;
static bool s_measure_mode = false;     /* true = gui moi mau (do loss/delay) */
static bool s_force_send = false;
static app_timer_t s_sample_timer, s_aht_timer;

static mesh_sample_t s_last_sent;
static bool s_have_sent = false;
static uint8_t s_skipped = 0;
static uint16_t s_seq = 0;

static struct { uint16_t seq; uint32_t t_ms; bool pending; } s_rtt[RTT_SLOTS];
static uint32_t s_sent, s_acked, s_suppressed, s_rtt_sum, s_rtt_min = UINT32_MAX, s_rtt_max;

static void factory_reset(void);
static void initialize_client_settings(void);

static uint32_t now_ms(void)
{
  return sl_sleeptimer_tick_to_ms(sl_sleeptimer_get_tick_count());
}

static void log_hex(const char *label, const uint8_t *p, unsigned n)
{
  app_log("%s", label);
  for (unsigned i = 0; i < n; i++) app_log("%02X ", p[i]);
  app_log("\r\n");
}

static void show_stats(void)
{
  uint32_t lost_x10 = s_sent ? (s_sent - s_acked) * 1000u / s_sent : 0;
  app_log("STAT sent=%lu acked=%lu loss=%lu.%lu%% suppressed=%lu rtt_avg=%lu min=%lu max=%lu ms\r\n",
          s_sent, s_acked, lost_x10 / 10, lost_x10 % 10, s_suppressed,
          s_acked ? s_rtt_sum / s_acked : 0, s_acked ? s_rtt_min : 0, s_rtt_max);
  lcd_printf(5, "TX %lu ACK %lu", s_sent, s_acked);
  lcd_printf(6, "Loss %lu.%lu%% Skip %lu", lost_x10 / 10, lost_x10 % 10, s_suppressed);
  lcd_printf(7, "RTT %lums", s_acked ? s_rtt_sum / s_acked : 0);
}

/* Xu ly du lieu: hop nhat nhiet do 2 cam bien (uu tien cam bien that) */
static int32_t fuse_temp(const sensor_reading_t *r)
{
  if (r->aht_real && !r->bmp_real) return r->temp_aht_cdeg;
  if (r->bmp_real && !r->aht_real) return r->temp_bmp_cdeg;
  return (r->temp_aht_cdeg + r->temp_bmp_cdeg) / 2;
}

static int iabs(int v) { return v < 0 ? -v : v; }

static bool should_send(const mesh_sample_t *s)
{
  if (s_force_send || s_measure_mode || !s_have_sent || s_skipped + 1 >= HEARTBEAT_SAMPLES) return true;
  return iabs(s->temp_cdeg - s_last_sent.temp_cdeg) >= DB_TEMP_CDEG
         || iabs((int32_t)s->hum_cpct - s_last_sent.hum_cpct) >= DB_HUM_CPCT
         || iabs((int32_t)s->press_dhpa - s_last_sent.press_dhpa) >= DB_PRESS_DHPA
         || s->mock != s_last_sent.mock;
}

static void publish_sample(mesh_sample_t *s)
{
  uint8_t pkt[MESH_PKT_LEN];
  s->seq = s_seq++;
  mesh_pack(s, pkt);
  app_log("TX seq=%u T=%d.%02dC H=%u.%02u%% P=%u.%uhPa %s | 16B -> %uB\r\n",
          s->seq, s->temp_cdeg / 100, iabs(s->temp_cdeg % 100), s->hum_cpct / 100, s->hum_cpct % 100,
          s->press_dhpa / 10, s->press_dhpa % 10, s->mock ? "MOCK" : "REAL", (unsigned)MESH_PKT_LEN);
  log_hex("   plain : ", pkt, MESH_PKT_LEN);
  mesh_crypt(pkt);
  log_hex("   cipher: ", pkt, MESH_PKT_LEN);

  sl_status_t sc = sl_btmesh_vendor_model_set_publication(my_model.elem_index, my_model.vendor_id,
                                                          my_model.model_id, sensor_status, 1,
                                                          MESH_PKT_LEN, pkt);
  if (sc == SL_STATUS_OK) {
    sc = sl_btmesh_vendor_model_publish(my_model.elem_index, my_model.vendor_id, my_model.model_id);
  }
  if (sc != SL_STATUS_OK) {
    app_log("Publish error 0x%04lX\r\n", sc);
    return;
  }
  unsigned slot = s->seq % RTT_SLOTS;
  s_rtt[slot].seq = s->seq;
  s_rtt[slot].t_ms = now_ms();
  s_rtt[slot].pending = true;
  s_sent++;
  s_last_sent = *s;
  s_have_sent = true;
  s_skipped = 0;
  if (s_sent % STAT_EVERY == 0) show_stats();
}

static void on_ack(const uint8_t *data, uint8_t len)
{
  if (len < 2) return;
  uint16_t seq = (uint16_t)(data[0] | (data[1] << 8));
  unsigned slot = seq % RTT_SLOTS;
  if (!s_rtt[slot].pending || s_rtt[slot].seq != seq) return;   /* ACK lap / qua cu */
  uint32_t rtt = now_ms() - s_rtt[slot].t_ms;
  s_rtt[slot].pending = false;
  s_acked++;
  s_rtt_sum += rtt;
  if (rtt < s_rtt_min) s_rtt_min = rtt;
  if (rtt > s_rtt_max) s_rtt_max = rtt;
  app_log("ACK seq=%u RTT=%lu ms (mot chieu ~%lu ms)\r\n", seq, rtt, rtt / 2);
}

static void complete_sample(void)
{
  sensor_reading_t r;
  if (!sensors_finish_async_read(&r)) return;
  custom_adv_update(&r, (uint8_t)g_sys_cfg.filter_mode);   /* quang ba BLE thuong (cau 1) */

  mesh_sample_t s = {
    .temp_cdeg = (int16_t)fuse_temp(&r),
    .hum_cpct = (uint16_t)r.hum_aht_cpct,
    .press_dhpa = (uint16_t)((r.press_bmp_pa + 5u) / 10u),
    .mock = r.is_mock,
  };
  lcd_printf(3, "T%d.%02d H%u.%u %s", s.temp_cdeg / 100, iabs(s.temp_cdeg % 100),
             s.hum_cpct / 100, (s.hum_cpct % 100) / 10, s.mock ? "MOCK" : "REAL");
  lcd_printf(4, "P%u.%uhPa %s", s.press_dhpa / 10, s.press_dhpa % 10, s_measure_mode ? "DO" : "TK");

  if (!s_mesh_ready) return;
  if (should_send(&s)) {
    s_force_send = false;
    publish_sample(&s);
  } else {
    s_skipped++;
    s_suppressed++;
  }
}

static void aht_timer_cb(app_timer_t *t, void *d) { (void)t; (void)d; complete_sample(); }

static void sample_timer_cb(app_timer_t *t, void *d)
{
  (void)t; (void)d;
  if (sensors_begin_async_read()) {   /* AHT20 can ~85 ms de do, khong chan CPU */
    app_timer_start(&s_aht_timer, AHT20_MEAS_DELAY_MS + 5u, aht_timer_cb, NULL, false);
  } else {
    complete_sample();
  }
}

SL_WEAK void app_init(void)
{
  app_log("=================\r\n");
  app_log("NHOM7 Cau 3 - Client Node\r\n");
  sensors_init();   /* sau khi LCD da khoi tao (BMP280 dung chung USART2 voi LCD) */
  app_button_press_enable();
  app_timer_start(&s_sample_timer, SAMPLE_PERIOD_MS, sample_timer_cb, NULL, true);
}

SL_WEAK void app_process_action(void)
{
}

static void set_device_name(bd_addr *addr)
{
  char name[NAME_BUF_LEN];
  snprintf(name, NAME_BUF_LEN, "Client %02x:%02x", addr->addr[1], addr->addr[0]);
  app_log("Device name: '%s'\r\n", name);
  sl_status_t result = sl_bt_gatt_server_write_attribute_value(gattdb_device_name, 0, strlen(name),
                                                               (uint8_t *)name);
  if (result) {
    app_log("sl_bt_gatt_server_write_attribute_value() failed, code %lx\r\n", result);
  }
  lcd_print(name, SL_BTMESH_WSTK_LCD_ROW_NAME_CFG_VAL);
}

void sl_bt_on_event(struct sl_bt_msg *evt)
{
  sl_status_t sc;
  switch (SL_BT_MSG_ID(evt->header)) {
    case sl_bt_evt_system_boot_id:
      if ((sl_simple_button_get_state(&sl_button_btn0) == SL_SIMPLE_BUTTON_PRESSED)
          || (sl_simple_button_get_state(&sl_button_btn1) == SL_SIMPLE_BUTTON_PRESSED)) {
        factory_reset();
        break;
      }
      custom_adv_init(g_sys_cfg.adv_interval_ms);
      app_log("Node init\r\n");
      sc = sl_btmesh_node_init();
      if (sc != SL_STATUS_OK && sc != SL_STATUS_INVALID_STATE) {
        app_assert_status_f(sc, "Failed to init node\r\n");
      }
      break;

    case sl_bt_evt_connection_closed_id:
      custom_adv_restart();
      break;

    case sl_bt_evt_system_external_signal_id: {
      uint32_t sig = evt->data.evt_system_external_signal.extsignals;
      if (sig & EX_B0_PRESS) {
        app_log("PB0: gui ngay 1 goi\r\n");
        s_force_send = true;
        show_stats();
      }
      if (sig & EX_B1_PRESS) {
        s_measure_mode = !s_measure_mode;
        app_log("PB1: che do %s\r\n", s_measure_mode ? "DO (gui moi mau)" : "TIET KIEM (deadband)");
      }
      break;
    }

    default:
      break;
  }
}

void sl_btmesh_on_event(sl_btmesh_msg_t *evt)
{
  sl_status_t sc;
  switch (SL_BT_MSG_ID(evt->header)) {
    case sl_btmesh_evt_node_initialized_id: {
      app_log("Node initialized ...\r\n");
      sc = sl_btmesh_vendor_model_init(my_model.elem_index, my_model.vendor_id, my_model.model_id,
                                       my_model.publish, my_model.opcodes_len, my_model.opcodes_data);
      app_assert_status_f(sc, "Failed to initialize vendor model\r\n");
      bd_addr address;
      uint8_t address_type;
      sc = sl_bt_system_get_identity_address(&address, &address_type);
      app_assert_status_f(sc, "Failed to get Bluetooth address\r\n");
      set_device_name(&address);
      if (evt->data.evt_node_initialized.provisioned) {
        app_log("Node already provisioned.\r\n");
        initialize_client_settings();
      } else {
        app_log("Node unprovisioned, send unprovisioned beacons.\r\n");
        lcd_print("Node unprovisioned", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
      }
      break;
    }

    case sl_btmesh_evt_node_provisioned_id:
      app_log("Provisioning done. Address: 0x%04x, IV Index: 0x%lx\r\n",
              evt->data.evt_node_provisioned.address, evt->data.evt_node_provisioned.iv_index);
      initialize_client_settings();
      break;

    case sl_btmesh_evt_node_provisioning_failed_id:
      app_log("Provisioning failed. Result = 0x%04x\r\n", evt->data.evt_node_provisioning_failed.result);
      lcd_print("Provisioning failed", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
      break;

    case sl_btmesh_evt_node_provisioning_started_id:
      app_log("Provisioning started.\r\n");
      lcd_print("Provisioning...", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
      break;

    case sl_btmesh_evt_node_key_added_id:
      app_log("Got new %s key with index %x\r\n",
              evt->data.evt_node_key_added.type == 0 ? "Network" : "Application",
              evt->data.evt_node_key_added.index);
      break;

    case sl_btmesh_evt_node_model_config_changed_id:
      app_log("Model config changed, type: %d, elem_addr: %x, model_id: %x, vendor_id: %x\r\n",
              evt->data.evt_node_model_config_changed.node_config_state,
              evt->data.evt_node_model_config_changed.element_address,
              evt->data.evt_node_model_config_changed.model_id,
              evt->data.evt_node_model_config_changed.vendor_id);
      break;

    case sl_btmesh_evt_vendor_model_receive_id: {
      sl_btmesh_evt_vendor_model_receive_t *rx = &evt->data.evt_vendor_model_receive;
      if (rx->opcode == sensor_ack) {
        on_ack(rx->payload.data, rx->payload.len);
      }
      break;
    }

    default:
      break;
  }
}

void app_button_press_cb(uint8_t button, uint8_t duration)
{
  if (duration == APP_BUTTON_PRESS_DURATION_SHORT || duration == APP_BUTTON_PRESS_DURATION_MEDIUM) {
    sl_bt_external_signal(button == BUTTON_PRESS_BUTTON_0 ? EX_B0_PRESS : EX_B1_PRESS);
  }
}

static void factory_reset(void)
{
  app_log("Factory reset\r\n");
  nvm3_eraseAll(nvm3_defaultHandle);   /* xoa khoa mang, dia chi... roi khoi dong lai (nhu Lab 6) */
  sl_bt_system_reboot();
}

static void initialize_client_settings(void)
{
  sl_status_t sc;
  /* Client la node la (leaf): tat relay de giam so lan phat -> tiet kiem nang luong */
  sc = sl_btmesh_test_set_relay(0, 0, 0);
  app_assert_status_f(sc, "Failed to set relay\r\n");
  /* Moi goi phat 3 lan, cach 20 ms (tang do tin cay, doi lai ton nang luong) */
  sc = sl_btmesh_test_set_nettx(2, 2);
  app_assert_status_f(sc, "Failed to set network tx state\r\n");
  if (my_address == 0 && sl_btmesh_node_get_element_address(my_model.elem_index, &my_address) == SL_STATUS_OK) {
    app_log("Got node address: 0x%04x\r\n", my_address);
  }
  s_mesh_ready = true;
  lcd_print("Mesh ready -> Relay", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
  lcd_print("PB0 gui  PB1 che do", 8);
  app_log("Client ready: publish 0x%04X (Relay), ACK tu 0x%04X\r\n", GRP_TO_RELAY, GRP_ACK_TO_CLIENT);
}
