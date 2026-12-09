#include "uart_proto.h"
#include "aht20.h"
#include "bmp280.h"
#include "custom_adv.h"
#include "sl_iostream.h"
#include "sl_iostream_init_usart_instances.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern sys_config_t g_sys_cfg;

#define RX_LINE_MAX 160u

static char s_rx_buf[RX_LINE_MAX];
static size_t s_rx_len = 0;
static uart_cfg_changed_cb_t s_cfg_cb = NULL;

static uint8_t calc_xor_crc(const char *start, size_t len)
{
  uint8_t crc = 0;
  for (size_t i = 0; i < len; i++) {
    crc ^= (uint8_t)start[i];
  }
  return crc;
}

static int hex_nibble(char c)
{
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
  if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
  return -1;
}

static void uart_send_raw(const char *s, size_t len)
{
  (void)sl_iostream_write(sl_iostream_vcom_handle, s, len);
}

static void uart_send_framed(const char *body_without_dollar)
{
  char out[200];
  size_t body_len = strlen(body_without_dollar);
  uint8_t crc = calc_xor_crc(body_without_dollar, body_len);
  int n = snprintf(out, sizeof(out), "$%s*%02X\r\n", body_without_dollar, (unsigned int)crc);
  if (n > 0) {
    uart_send_raw(out, (size_t)n);
  }
}

static void fmt_fixed2(char *buf, size_t sz, int32_t centi_val)
{
  uint32_t mag;
  const char *sign = "";
  if (centi_val < 0) {
    sign = "-";
    mag = (uint32_t)(-(int64_t)centi_val);
  } else {
    mag = (uint32_t)centi_val;
  }
  snprintf(buf, sz, "%s%lu.%02lu",
           sign,
           (unsigned long)(mag / 100u),
           (unsigned long)(mag % 100u));
}

void uart_proto_send_info(const char *msg)
{
  char out[160];
  int n = snprintf(out, sizeof(out), "# %s\r\n", msg);
  if (n > 0) {
    uart_send_raw(out, (size_t)n);
  }
}

void uart_proto_send_data(const sensor_reading_t *r, const sys_config_t *cfg)
{
  char body[160];
  char t_aht[16], h_aht[16], p_bmp[16], t_bmp[16];

  if (r == NULL || cfg == NULL) {
    return;
  }

  fmt_fixed2(t_aht, sizeof(t_aht), r->temp_aht_cdeg);
  fmt_fixed2(h_aht, sizeof(h_aht), (int32_t)r->hum_aht_cpct);
  fmt_fixed2(p_bmp, sizeof(p_bmp), (int32_t)r->press_bmp_pa);
  fmt_fixed2(t_bmp, sizeof(t_bmp), r->temp_bmp_cdeg);

  snprintf(body, sizeof(body),
           "DATA,%lu,%s,%s,%s,%s,%u,%lu,%u,%u,%s",
           (unsigned long)r->seq,
           t_aht,
           h_aht,
           p_bmp,
           t_bmp,
           (unsigned int)cfg->filter_mode,
           (unsigned long)cfg->sample_period_ms,
           (unsigned int)cfg->adv_interval_ms,
           (unsigned int)cfg->display_mask,
           r->is_mock ? "MOCK" : "REAL");
  uart_send_framed(body);
}

void uart_proto_send_cfg(const sys_config_t *cfg, bool aht_ok, bool bmp_ok)
{
  char body[128];
  if (cfg == NULL) {
    return;
  }
  snprintf(body, sizeof(body),
           "CFG,%lu,%u,%u,%u,%u,%u",
           (unsigned long)cfg->sample_period_ms,
           (unsigned int)cfg->adv_interval_ms,
           (unsigned int)cfg->filter_mode,
           (unsigned int)cfg->display_mask,
           aht_ok ? 1u : 0u,
           bmp_ok ? 1u : 0u);
  uart_send_framed(body);
}

static void send_ack(const char *cmd, long val)
{
  char body[80];
  snprintf(body, sizeof(body), "ACK,%s,%ld", cmd, val);
  uart_send_framed(body);
}

static void send_err(const char *reason)
{
  char body[80];
  snprintf(body, sizeof(body), "ERR,%s", reason);
  uart_send_framed(body);
}

static bool parse_long(const char *s, long *out)
{
  char *end = NULL;
  if (s == NULL || *s == '\0') {
    return false;
  }
  long v = strtol(s, &end, 10);
  if (end == s || *end != '\0') {
    return false;
  }
  *out = v;
  return true;
}

static void process_frame(char *line)
{
  /* Strip leading whitespace */
  while (*line == ' ' || *line == '\t' || *line == '\r' || *line == '\n') {
    line++;
  }
  if (*line == '\0') {
    return;
  }
  if (*line != '$') {
    send_err("BAD_SOF");
    return;
  }

  char *payload = line + 1;
  char *star = strchr(payload, '*');
  if (star == NULL || strlen(star + 1) < 2u) {
    send_err("MISSING_CRC");
    return;
  }

  int hi = hex_nibble(star[1]);
  int lo = hex_nibble(star[2]);
  if (hi < 0 || lo < 0) {
    send_err("BAD_CRC_HEX");
    return;
  }
  uint8_t rx_crc = (uint8_t)((hi << 4) | lo);
  uint8_t calc_crc = calc_xor_crc(payload, (size_t)(star - payload));
  if (rx_crc != calc_crc) {
    send_err("BAD_CRC");
    return;
  }

  *star = '\0';

  /* Split CSV tokens */
  char *cmd = strtok(payload, ",");
  char *arg1 = strtok(NULL, ",");
  char *arg2 = strtok(NULL, ",");
  char *arg3 = strtok(NULL, ",");

  if (cmd == NULL) {
    send_err("EMPTY_CMD");
    return;
  }

  if (strcmp(cmd, "GET_CFG") == 0) {
    uart_proto_send_cfg(&g_sys_cfg, aht20_is_present(), bmp280_is_present());
    return;
  }

  if (strcmp(cmd, "REINIT") == 0) {
    sensors_reprobe();
    send_ack("REINIT", (aht20_is_present() ? 1 : 0) | (bmp280_is_present() ? 2 : 0));
    uart_proto_send_cfg(&g_sys_cfg, aht20_is_present(), bmp280_is_present());
    if (s_cfg_cb) s_cfg_cb();
    return;
  }

  if (strcmp(cmd, "SET_SAMPLE") == 0) {
    long ms = 0;
    if (!parse_long(arg1, &ms)
        || ms < (long)SAMPLE_PERIOD_MIN_MS
        || ms > (long)SAMPLE_PERIOD_MAX_MS) {
      send_err("RANGE_SAMPLE");
      return;
    }
    g_sys_cfg.sample_period_ms = (uint32_t)ms;
    send_ack("SET_SAMPLE", ms);
    if (s_cfg_cb) s_cfg_cb();
    return;
  }

  if (strcmp(cmd, "SET_ADV") == 0) {
    long ms = 0;
    if (!parse_long(arg1, &ms)
        || ms < (long)ADV_INTERVAL_MIN_MS
        || ms > (long)ADV_INTERVAL_MAX_MS) {
      send_err("RANGE_ADV");
      return;
    }
    g_sys_cfg.adv_interval_ms = (uint16_t)ms;
    custom_adv_set_interval(g_sys_cfg.adv_interval_ms);
    send_ack("SET_ADV", ms);
    if (s_cfg_cb) s_cfg_cb();
    return;
  }

  if (strcmp(cmd, "SET_FILTER") == 0) {
    long mode = 0;
    if (!parse_long(arg1, &mode) || mode < 0 || mode > 2) {
      send_err("RANGE_FILTER");
      return;
    }
    g_sys_cfg.filter_mode = (sensor_filter_t)mode;
    send_ack("SET_FILTER", mode);
    if (s_cfg_cb) s_cfg_cb();
    return;
  }

  if (strcmp(cmd, "SET_MODE") == 0) {
    long mask = 0;
    if (!parse_long(arg1, &mask) || mask < 1 || mask > 3) {
      send_err("RANGE_MODE");
      return;
    }
    g_sys_cfg.display_mask = (uint8_t)mask;
    send_ack("SET_MODE", mask);
    if (s_cfg_cb) s_cfg_cb();
    return;
  }

  if (strcmp(cmd, "SET_NODE") == 0) {
    long nid = 0;
    if (!parse_long(arg1, &nid) || nid < 1 || nid > 9) {
      send_err("RANGE_NODE");
      return;
    }
    g_sys_cfg.node_id = (uint8_t)nid;
    send_ack("SET_NODE", nid);
    if (s_cfg_cb) s_cfg_cb();
    return;
  }

  if (strcmp(cmd, "SET_TX1M") == 0) {
    long tx1m = 0;
    if (!parse_long(arg1, &tx1m) || tx1m < -120 || tx1m > -20) {
      send_err("RANGE_TX1M");
      return;
    }
    g_sys_cfg.tx_power_1m = (int8_t)tx1m;
    send_ack("SET_TX1M", tx1m);
    if (s_cfg_cb) s_cfg_cb();
    return;
  }

  if (strcmp(cmd, "SET_MOCK_OFF") == 0) {
    long dt = 0, dh = 0, dp = 0;
    if (!parse_long(arg1, &dt) || !parse_long(arg2, &dh) || !parse_long(arg3, &dp)) {
      send_err("BAD_ARGS");
      return;
    }
    sensors_set_mock_offset((int32_t)dt, (int32_t)dh, (int32_t)dp);
    send_ack("SET_MOCK_OFF", dt);
    return;
  }

  send_err("UNKNOWN_CMD");
}

void uart_proto_init(uart_cfg_changed_cb_t on_cfg_changed)
{
  s_rx_len = 0;
  s_cfg_cb = on_cfg_changed;
}

void uart_proto_poll(void)
{
  uint8_t ch = 0;
  size_t nread = 0;

  while (sl_iostream_read(sl_iostream_vcom_handle, &ch, 1u, &nread) == SL_STATUS_OK && nread > 0u) {
    if (ch == '\r') {
      continue;
    }
    if (ch == '\n') {
      s_rx_buf[s_rx_len] = '\0';
      if (s_rx_len > 0u) {
        process_frame(s_rx_buf);
      }
      s_rx_len = 0;
    } else if (s_rx_len + 1u < RX_LINE_MAX) {
      s_rx_buf[s_rx_len++] = (char)ch;
    } else {
      /* Buffer overflow: reset line and report error */
      s_rx_len = 0;
      send_err("RX_OVERFLOW");
    }
  }
}
