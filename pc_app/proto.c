#define _CRT_SECURE_NO_WARNINGS
#include "proto.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint8_t proto_xor_crc(const char *s, size_t len)
{
  uint8_t crc = 0;
  for (size_t i = 0; i < len; i++) {
    crc ^= (uint8_t)s[i];
  }
  return crc;
}

int proto_build_frame(char *out, size_t out_sz, const char *body)
{
  if (!out || !body) return -1;
  uint8_t crc = proto_xor_crc(body, strlen(body));
  return snprintf(out, out_sz, "$%s*%02X\r\n", body, (unsigned int)crc);
}

static int hex_nibble(char c)
{
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
  if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
  return -1;
}

bool proto_parse_line(const char *line, parsed_frame_t *out)
{
  char buf[256];
  if (!line || !out) return false;
  memset(out, 0, sizeof(*out));

  while (*line == ' ' || *line == '\t' || *line == '\r' || *line == '\n') {
    line++;
  }
  if (*line == '\0') {
    out->type = FRAME_NONE;
    return false;
  }
  if (*line == '#') {
    out->type = FRAME_COMMENT;
    snprintf(out->ack.raw_reason, sizeof(out->ack.raw_reason), "%s", line);
    return true;
  }
  if (*line != '$') {
    out->type = FRAME_MALFORMED;
    return false;
  }

  snprintf(buf, sizeof(buf), "%s", line + 1);
  char *star = strchr(buf, '*');
  if (!star || strlen(star + 1) < 2) {
    out->type = FRAME_MALFORMED;
    return false;
  }

  int hi = hex_nibble(star[1]);
  int lo = hex_nibble(star[2]);
  if (hi < 0 || lo < 0) {
    out->type = FRAME_BAD_CRC;
    return false;
  }
  uint8_t rx_crc = (uint8_t)((hi << 4) | lo);
  uint8_t calc_crc = proto_xor_crc(buf, (size_t)(star - buf));
  if (rx_crc != calc_crc) {
    out->type = FRAME_BAD_CRC;
    return false;
  }
  *star = '\0';

  char *tok = strtok(buf, ",");
  if (!tok) {
    out->type = FRAME_MALFORMED;
    return false;
  }

  if (strcmp(tok, "DATA") == 0) {
    char *f[10] = { 0 };
    for (int i = 0; i < 10; i++) {
      f[i] = strtok(NULL, ",");
      if (!f[i]) {
        out->type = FRAME_MALFORMED;
        return false;
      }
    }
    out->type = FRAME_DATA;
    out->data.seq = (uint32_t)strtoul(f[0], NULL, 10);
    out->data.temp_aht = strtod(f[1], NULL);
    out->data.hum_aht = strtod(f[2], NULL);
    out->data.press_bmp = strtod(f[3], NULL);
    out->data.temp_bmp = strtod(f[4], NULL);
    out->data.filter_mode = atoi(f[5]);
    out->data.sample_ms = (uint32_t)strtoul(f[6], NULL, 10);
    out->data.adv_ms = (uint32_t)strtoul(f[7], NULL, 10);
    out->data.display_mask = atoi(f[8]);
    snprintf(out->data.source, sizeof(out->data.source), "%s", f[9]);

    /* Sanity check physical sensor bounds */
    out->data.is_valid =
      (out->data.temp_aht >= -40.0 && out->data.temp_aht <= 85.0) &&
      (out->data.hum_aht >= 0.0 && out->data.hum_aht <= 100.0) &&
      (out->data.press_bmp >= 300.0 && out->data.press_bmp <= 1100.0);
    return true;
  }

  if (strcmp(tok, "CFG") == 0) {
    char *f[6] = { 0 };
    for (int i = 0; i < 6; i++) {
      f[i] = strtok(NULL, ",");
      if (!f[i]) {
        out->type = FRAME_MALFORMED;
        return false;
      }
    }
    out->type = FRAME_CFG;
    out->cfg.sample_ms = (uint32_t)strtoul(f[0], NULL, 10);
    out->cfg.adv_ms = (uint32_t)strtoul(f[1], NULL, 10);
    out->cfg.filter_mode = atoi(f[2]);
    out->cfg.display_mask = atoi(f[3]);
    out->cfg.aht_ok = atoi(f[4]);
    out->cfg.bmp_ok = atoi(f[5]);
    return true;
  }

  if (strcmp(tok, "ACK") == 0) {
    char *cmd = strtok(NULL, ",");
    char *val = strtok(NULL, ",");
    if (!cmd || !val) {
      out->type = FRAME_MALFORMED;
      return false;
    }
    out->type = FRAME_ACK;
    snprintf(out->ack.cmd, sizeof(out->ack.cmd), "%s", cmd);
    out->ack.value = strtol(val, NULL, 10);
    return true;
  }

  if (strcmp(tok, "ERR") == 0) {
    char *reason = strtok(NULL, ",");
    out->type = FRAME_ERR;
    snprintf(out->ack.raw_reason, sizeof(out->ack.raw_reason), "%s",
             reason ? reason : "UNKNOWN");
    return true;
  }

  out->type = FRAME_MALFORMED;
  return false;
}

const char *proto_filter_name(int mode)
{
  switch (mode) {
    case 0:  return "RAW";
    case 1:  return "SMA";
    case 2:  return "EMA";
    default: return "UNK";
  }
}
