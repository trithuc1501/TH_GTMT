#ifndef SENSORS_H
#define SENSORS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Set to 0 when real hardware is wired and you want to disable mock fallback;
 * with AUTO_FALLBACK_TO_MOCK = 1, the system automatically reads real AHT20/BMP280
 * if detected on I2C/SPI, and falls back to realistic simulated values if absent. */
#define SENSORS_AUTO_MOCK_FALLBACK  1

#define SAMPLE_PERIOD_MIN_MS        500u
#define SAMPLE_PERIOD_MAX_MS        60000u
#define SAMPLE_PERIOD_DEFAULT_MS    1000u

#define ADV_INTERVAL_MIN_MS         100u
#define ADV_INTERVAL_MAX_MS         10000u
#define ADV_INTERVAL_DEFAULT_MS     150u

/* Cau 2 BLE Indoor Positioning defaults (change NODE_ID_DEFAULT to 1, 2, or 3 per board,
 * or configure dynamically via UART: $SET_NODE,<1..9> and $SET_TX1M,<-120..-20>) */
#ifndef NODE_ID_DEFAULT
#define NODE_ID_DEFAULT             1u
#endif
#define ADV_TX_POWER_TENTH_DBM      0     /* 0.0 dBm fixed TX power for uniform RSSI across 3 nodes */
#define ADV_TX_POWER_1M_DEFAULT     (-59) /* Calibrated RSSI (dBm) at 1 meter */

typedef enum {
  FILTER_RAW = 0,
  FILTER_SMA = 1,
  FILTER_EMA = 2
} sensor_filter_t;

#define DISPLAY_MASK_AHT20          (1u << 0)
#define DISPLAY_MASK_BMP280         (1u << 1)
#define DISPLAY_MASK_ALL            (DISPLAY_MASK_AHT20 | DISPLAY_MASK_BMP280)

typedef struct {
  uint32_t sample_period_ms;
  uint16_t adv_interval_ms;
  sensor_filter_t filter_mode;
  uint8_t display_mask;
  uint8_t node_id;
  int8_t  tx_power_1m;
} sys_config_t;

typedef struct {
  uint32_t seq;
  int32_t  temp_aht_cdeg;   /* Filtered AHT20/primary temperature (0.01 degC) */
  uint32_t hum_aht_cpct;    /* Filtered AHT20 humidity (0.01 %RH) */
  uint32_t press_bmp_pa;    /* Filtered BMP280 pressure (Pa) */
  int32_t  temp_bmp_cdeg;   /* Filtered BMP280 temperature (0.01 degC) */
  bool     aht_real;
  bool     bmp_real;
  bool     is_mock;         /* true if either sensor is simulated */
} sensor_reading_t;

void sensors_init(void);
void sensors_reprobe(void);
bool sensors_begin_async_read(void);
bool sensors_finish_async_read(sensor_reading_t *out);
void sensors_reset_filters(void);
void sensors_set_mock_offset(int32_t temp_delta_cdeg, int32_t hum_delta_cpct, int32_t press_delta_pa);
const char *sensors_filter_name(sensor_filter_t mode);

#ifdef __cplusplus
}
#endif

#endif /* SENSORS_H */
