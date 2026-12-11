/* Cau 3 NHOM7 - SERVER NODE (phat trien tu server Lab 6, Model ID 0x1111)
 *
 *   Nhan goi 0x01 tu Relay (dia chi nhom 0xC002) -> giai ma AES-128-CTR -> giai nen 8 B
 *   -> kiem tra dai gia tri, loai goi trung, dem goi mat theo seq
 *   -> gui ACK (0x05) ve Client qua 0xC001 (Client do RTT)
 *   -> xuat khung "$DATA,...*XX" GIONG HET giao thuc UART cau 1, nen pc_app (nhom7_gui)
 *      nhan thang qua VCOM, luu SQLite va dong bo MySQL ma khong can sua.
 *   Moi dong log khac deu bat dau bang "# " (pc_app coi la dong thong tin).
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
#include "nvm3_default.h"
#include "sl_iostream.h"
#include "sl_iostream_init_usart_instances.h"

#include "my_model_def.h"
#include "mesh_codec.h"

#include "app_button_press.h"
#include "sl_simple_button.h"
#include "sl_simple_button_instances.h"

#define NAME_BUF_LEN   20
#define RX_LINE_MAX    96
#define STAT_EVERY     10u
#define ADV_MS_REPORT  500u   /* chu ky quang ba BLE cua Client (ADV_INTERVAL_DEFAULT_MS cau 1) */

#ifdef SL_CATALOG_BTMESH_WSTK_LCD_PRESENT
#include "sl_btmesh_wstk_lcd.h"
#define lcd_print(...) sl_btmesh_LCD_write(__VA_ARGS__)
#else
#define lcd_print(...)
#endif

/* Log cho nguoi doc: tien to "# " de pc_app khong bao "khung khong hop le" */
#define LOG(...) app_log("# " __VA_ARGS__)

static my_model_t my_model = {
  .elem_index = PRIMARY_ELEMENT,
  .vendor_id = VENDOR_ID,
  .model_id = MY_VENDOR_SERVER_ID,
  .publish = 1,
  .opcodes_len = NUMBER_OF_OPCODES,
  .opcodes_data = {sensor_status, sensor_ack}
};
static uint16_t my_address = 0;

static bool s_have_last = false;
static uint16_t s_last_seq;
static uint32_t s_rx, s_lost, s_dup, s_bad;
static bool s_last_mock = true;
static char s_rx_line[RX_LINE_MAX];
static size_t s_rx_len;

static void factory_reset(void);
static void initialize_server_settings(void);

static void lcd_printf(uint8_t row, const char *fmt, ...)
{
  char line[22];   /* LCD mesh strcpy vao dong 21 ky tu */
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(line, sizeof(line), fmt, ap);
  va_end(ap);
  lcd_print(line, row);
}

/* Khung UART cau 1: $BODY*XX\r\n, XX = XOR cac byte cua BODY */
static void send_frame(const char *body)
{
  uint8_t x = 0;
  for (const char *p = body; *p; p++) x ^= (uint8_t)*p;
  app_log("$%s*%02X\r\n", body, x);
}

/* value_x100 -> "12.34" / "-0.05" */
static void fmt2(char *out, size_t n, long value_x100)
{
  unsigned long a = (unsigned long)(value_x100 < 0 ? -value_x100 : value_x100);
  snprintf(out, n, "%s%lu.%02lu", value_x100 < 0 ? "-" : "", a / 100, a % 100);
}

static void send_data_frame(const mesh_sample_t *s)
{
  char t[12], h[12], p[12], body[96];
  fmt2(t, sizeof(t), s->temp_cdeg);
  fmt2(h, sizeof(h), s->hum_cpct);
  fmt2(p, sizeof(p), (long)s->press_dhpa * 10);
  /* DATA,seq,temp_aht,hum_aht,press_hpa,temp_bmp,filter,sample_ms,adv_ms,mask,REAL|MOCK
   * Client gui 1 nhiet do da hop nhat -> dung cho ca 2 cot nhiet do. filter 2 = EMA. */
  snprintf(body, sizeof(body), "DATA,%u,%s,%s,%s,%s,2,%lu,%u,3,%s", s->seq, t, h, p, t,
           (unsigned long)SAMPLE_PERIOD_MS, ADV_MS_REPORT, s->mock ? "MOCK" : "REAL");
  send_frame(body);
}

static void send_cfg_frame(void)
{
  char body[48];
  snprintf(body, sizeof(body), "CFG,%lu,%u,2,3,%u,%u", (unsigned long)SAMPLE_PERIOD_MS, ADV_MS_REPORT,
           s_last_mock ? 0u : 1u, s_last_mock ? 0u : 1u);
  send_frame(body);
}

static void show_stats(void)
{
  uint32_t total = s_rx + s_lost;
  uint32_t loss_x10 = total ? s_lost * 1000u / total : 0;
  LOG("STAT rx=%lu lost=%lu dup=%lu bad=%lu loss=%lu.%lu%%\r\n", s_rx, s_lost, s_dup, s_bad,
      loss_x10 / 10, loss_x10 % 10);
  lcd_printf(5, "RX %lu Lost %lu", s_rx, s_lost);
  lcd_printf(6, "Loss %lu.%lu%% Dup %lu", loss_x10 / 10, loss_x10 % 10, s_dup);
}

static void send_ack(uint16_t seq, uint16_t appkey_index)
{
  uint8_t ack[2] = {(uint8_t)seq, (uint8_t)(seq >> 8)};
  sl_status_t sc = sl_btmesh_vendor_model_send(GRP_ACK_TO_CLIENT, 0, appkey_index, my_model.elem_index,
                                               my_model.vendor_id, my_model.model_id, 0, sensor_ack,
                                               1, sizeof(ack), ack);
  if (sc != SL_STATUS_OK) LOG("ACK seq=%u error 0x%04lX\r\n", seq, sc);
}

static void on_sensor(const sl_btmesh_evt_vendor_model_receive_t *rx)
{
  uint8_t pkt[MESH_PKT_LEN];
  mesh_sample_t s;
  if (rx->payload.len != MESH_PKT_LEN) {
    s_bad++;
    LOG("DROP: sai do dai %u B\r\n", rx->payload.len);
    return;
  }
  memcpy(pkt, rx->payload.data, MESH_PKT_LEN);
  LOG("RX tu 0x%04X cipher:", rx->source_address);
  for (unsigned i = 0; i < MESH_PKT_LEN; i++) app_log(" %02X", pkt[i]);
  app_log("\r\n");

  mesh_crypt(pkt);   /* giai ma */
  if (!mesh_unpack(pkt, &s)) {
    s_bad++;
    LOG("DROP seq=%u: gia tri ngoai dai (sai khoa hoac goi hong)\r\n", s.seq);
    return;
  }
  send_ack(s.seq, rx->appkey_index);   /* ACK ca goi trung: phong khi ACK truoc bi mat */

  uint16_t diff = (uint16_t)(s.seq - s_last_seq);
  if (s_have_last && diff == 0) {
    s_dup++;
    LOG("DUP seq=%u (bo qua)\r\n", s.seq);
    return;
  }
  if (s_have_last && diff < 0x8000u) {
    s_lost += diff - 1u;
    if (diff > 1u) LOG("MAT %u goi truoc seq=%u\r\n", diff - 1u, s.seq);
  } else if (s_have_last) {
    LOG("seq lui (Client khoi dong lai?) -> dat lai moc dem\r\n");
  }
  s_have_last = true;
  s_last_seq = s.seq;
  s_last_mock = s.mock;
  s_rx++;

  send_data_frame(&s);
  lcd_printf(3, "T%d.%02d H%u.%u %s", s.temp_cdeg / 100, (s.temp_cdeg < 0 ? -s.temp_cdeg : s.temp_cdeg) % 100,
             s.hum_cpct / 100, (s.hum_cpct % 100) / 10, s.mock ? "MOCK" : "REAL");
  lcd_printf(4, "P%u.%uhPa", s.press_dhpa / 10, s.press_dhpa % 10);
  lcd_printf(7, "seq %u via 0x%04X", s.seq, rx->source_address);
  if (s_rx % STAT_EVERY == 0) show_stats();
}

/* Lenh tu pc_app: tra loi GET_CFG; Server chi nhan du lieu nen tu choi lenh SET_* */
static void process_line(const char *line)
{
  if (strncmp(line, "$GET_CFG", 8) == 0) {
    send_cfg_frame();
  } else if (line[0] == '$') {
    send_frame("ERR,MESH_SERVER_READONLY");
  }
}

static void poll_uart(void)
{
  uint8_t ch;
  size_t n = 0;
  while (sl_iostream_read(sl_iostream_vcom_handle, &ch, 1, &n) == SL_STATUS_OK && n > 0) {
    if (ch == '\r') continue;
    if (ch == '\n') {
      s_rx_line[s_rx_len] = '\0';
      if (s_rx_len) process_line(s_rx_line);
      s_rx_len = 0;
    } else if (s_rx_len + 1 < RX_LINE_MAX) {
      s_rx_line[s_rx_len++] = (char)ch;
    } else {
      s_rx_len = 0;   /* dong qua dai: bo */
    }
  }
}

SL_WEAK void app_init(void)
{
  LOG("=================\r\n");
  LOG("NHOM7 Cau 3 - Server Node\r\n");
  app_button_press_enable();
}

SL_WEAK void app_process_action(void)
{
  poll_uart();
}

static void set_device_name(bd_addr *addr)
{
  char name[NAME_BUF_LEN];
  snprintf(name, NAME_BUF_LEN, "Server %02x:%02x", addr->addr[1], addr->addr[0]);
  LOG("Device name: '%s'\r\n", name);
  sl_status_t result = sl_bt_gatt_server_write_attribute_value(gattdb_device_name, 0, strlen(name),
                                                               (uint8_t *)name);
  if (result) {
    LOG("sl_bt_gatt_server_write_attribute_value() failed, code %lx\r\n", result);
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
      LOG("Node init\r\n");
      sc = sl_btmesh_node_init();
      if (sc != SL_STATUS_OK && sc != SL_STATUS_INVALID_STATE) {
        app_assert_status_f(sc, "Failed to init node\r\n");
      }
      break;
    default:
      break;
  }
}

void sl_btmesh_on_event(sl_btmesh_msg_t *evt)
{
  sl_status_t sc;
  switch (SL_BT_MSG_ID(evt->header)) {
    case sl_btmesh_evt_node_initialized_id: {
      LOG("Node initialized ...\r\n");
      sc = sl_btmesh_vendor_model_init(my_model.elem_index, my_model.vendor_id, my_model.model_id,
                                       my_model.publish, my_model.opcodes_len, my_model.opcodes_data);
      app_assert_status_f(sc, "Failed to initialize vendor model\r\n");
      bd_addr address;
      uint8_t address_type;
      sc = sl_bt_system_get_identity_address(&address, &address_type);
      app_assert_status_f(sc, "Failed to get Bluetooth address\r\n");
      set_device_name(&address);
      if (evt->data.evt_node_initialized.provisioned) {
        LOG("Node already provisioned.\r\n");
        initialize_server_settings();
      } else {
        LOG("Node unprovisioned, send unprovisioned beacons.\r\n");
        lcd_print("Node unprovisioned", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
      }
      break;
    }

    case sl_btmesh_evt_node_provisioned_id:
      LOG("Provisioning done. Address: 0x%04x, IV Index: 0x%lx\r\n",
          evt->data.evt_node_provisioned.address, evt->data.evt_node_provisioned.iv_index);
      initialize_server_settings();
      break;

    case sl_btmesh_evt_node_provisioning_failed_id:
      LOG("Provisioning failed. Result = 0x%04x\r\n", evt->data.evt_node_provisioning_failed.result);
      lcd_print("Provisioning failed", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
      break;

    case sl_btmesh_evt_node_provisioning_started_id:
      LOG("Provisioning started.\r\n");
      lcd_print("Provisioning...", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
      break;

    case sl_btmesh_evt_node_key_added_id:
      LOG("Got new %s key with index %x\r\n", evt->data.evt_node_key_added.type == 0 ? "network" : "application",
          evt->data.evt_node_key_added.index);
      break;

    case sl_btmesh_evt_node_model_config_changed_id:
      LOG("Model config changed, type: %d, elem_addr: %x, model_id: %x, vendor_id: %x\r\n",
          evt->data.evt_node_model_config_changed.node_config_state,
          evt->data.evt_node_model_config_changed.element_address,
          evt->data.evt_node_model_config_changed.model_id,
          evt->data.evt_node_model_config_changed.vendor_id);
      break;

    case sl_btmesh_evt_vendor_model_receive_id:
      if (evt->data.evt_vendor_model_receive.opcode == sensor_status) {
        on_sensor(&evt->data.evt_vendor_model_receive);
      }
      break;

    default:
      break;
  }
}

void app_button_press_cb(uint8_t button, uint8_t duration)
{
  (void)button;
  (void)duration;
}

static void factory_reset(void)
{
  LOG("Factory reset\r\n");
  nvm3_eraseAll(nvm3_defaultHandle);
  sl_bt_system_reboot();
}

static void initialize_server_settings(void)
{
  sl_status_t sc = sl_btmesh_test_set_relay(1, 0, 0);   /* Server cap nguon tu PC: giu relay */
  app_assert_status_f(sc, "Failed to set relay\r\n");
  sc = sl_btmesh_test_set_nettx(2, 2);
  app_assert_status_f(sc, "Failed to set network tx state\r\n");
  if (my_address == 0 && sl_btmesh_node_get_element_address(my_model.elem_index, &my_address) == SL_STATUS_OK) {
    LOG("Got node address: 0x%04x\r\n", my_address);
  }
  lcd_print("Mesh ready <- Relay", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
  LOG("Server ready: subscribe 0x%04X, ACK -> 0x%04X\r\n", GRP_TO_SERVER, GRP_ACK_TO_CLIENT);
}
