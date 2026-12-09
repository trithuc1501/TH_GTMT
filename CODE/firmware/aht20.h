#ifndef AHT20_H
#define AHT20_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AHT20_I2C_ADDR          0x38u
#define AHT20_MEAS_DELAY_MS     85u

typedef struct {
  int32_t temp_cdeg;      /* Temperature in 0.01 degC (e.g. 2954 = 29.54 C) */
  uint32_t hum_cpct;      /* Humidity in 0.01 %RH (e.g. 6820 = 68.20 %RH) */
  bool valid;
} aht20_data_t;

bool aht20_init(void);
bool aht20_trigger_measurement(void);
bool aht20_read_measurement(aht20_data_t *out);
bool aht20_is_present(void);

#ifdef __cplusplus
}
#endif

#endif /* AHT20_H */
