#ifndef PROTO_H
#define PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
  FRAME_NONE = 0,
  FRAME_COMMENT,
  FRAME_DATA,
  FRAME_CFG,
  FRAME_ACK,
  FRAME_ERR,
  FRAME_BAD_CRC,
  FRAME_MALFORMED
} frame_type_t;

typedef struct {
  uint32_t seq;
  double temp_aht;
  double hum_aht;
  double press_bmp;
  double temp_bmp;
  int filter_mode;
  uint32_t sample_ms;
  uint32_t adv_ms;
  int display_mask;
  char source[16];
  bool is_valid;
} data_frame_t;

typedef struct {
  uint32_t sample_ms;
  uint32_t adv_ms;
  int filter_mode;
  int display_mask;
  int aht_ok;
  int bmp_ok;
} cfg_frame_t;

typedef struct {
  char cmd[32];
  long value;
  char raw_reason[64];
} ack_err_frame_t;

typedef struct {
  frame_type_t type;
  data_frame_t data;
  cfg_frame_t cfg;
  ack_err_frame_t ack;
} parsed_frame_t;

uint8_t proto_xor_crc(const char *s, size_t len);
int proto_build_frame(char *out, size_t out_sz, const char *body);
bool proto_parse_line(const char *line, parsed_frame_t *out);
const char *proto_filter_name(int mode);

#endif /* PROTO_H */
