#ifndef CUSTOM_ADV_H
#define CUSTOM_ADV_H

#include <stdint.h>
#include <stdbool.h>
#include "sensors.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ADV_COMPANY_ID        0x1221u
#define ADV_DEVICE_NAME_PREF  "NHOM7_"

void custom_adv_init(uint16_t interval_ms, uint8_t node_id, int8_t tx_power_1m);
void custom_adv_update(const sensor_reading_t *reading, uint8_t filter_mode);
void custom_adv_set_interval(uint16_t interval_ms);
void custom_adv_set_node(uint8_t node_id, int8_t tx_power_1m);
void custom_adv_restart(void);

#ifdef __cplusplus
}
#endif

#endif /* CUSTOM_ADV_H */
