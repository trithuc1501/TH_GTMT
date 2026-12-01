#ifndef BMP280_H
#define BMP280_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* SPI wiring on BRD4180B EXP header (shared USART2 with Memory LCD):
 * - MOSI (SDI): PC00 (EXP_4)
 * - MISO (SDO): PC01 (EXP_6)
 * - CLK  (SCK): PC02 (EXP_8)
 * - CSB  (CS) : PD02 (EXP_11) -- active LOW, separate from LCD CS (PC03 active HIGH)
 */
#define BMP280_CS_PORT          gpioPortD
#define BMP280_CS_PIN           2u

#define BMP280_MISO_PORT        gpioPortC
#define BMP280_MISO_PIN         1u

#define BMP280_CHIP_ID_VALUE    0x58u

typedef struct {
  int32_t temp_cdeg;      /* Temperature in 0.01 degC */
  uint32_t press_pa;      /* Pressure in Pa (e.g. 101325 = 1013.25 hPa) */
  bool valid;
} bmp280_data_t;

bool bmp280_init(void);
bool bmp280_read(bmp280_data_t *out);
bool bmp280_is_present(void);
void bmp280_cs_idle_high(void);

#ifdef __cplusplus
}
#endif

#endif /* BMP280_H */
