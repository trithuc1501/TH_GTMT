#ifndef UART_PROTO_H
#define UART_PROTO_H

#include "sensors.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*uart_cfg_changed_cb_t)(void);

void uart_proto_init(uart_cfg_changed_cb_t on_cfg_changed);
void uart_proto_poll(void);
void uart_proto_send_data(const sensor_reading_t *r, const sys_config_t *cfg);
void uart_proto_send_cfg(const sys_config_t *cfg, bool aht_ok, bool bmp_ok);
void uart_proto_send_info(const char *msg);

#ifdef __cplusplus
}
#endif

#endif /* UART_PROTO_H */
