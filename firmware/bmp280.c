#include "bmp280.h"
#include "sl_clock_manager.h"
#include "sl_memlcd_usart_config.h"
#include "sl_sleeptimer.h"
#include "em_gpio.h"
#include "em_usart.h"
#include <stddef.h>

#define BMP280_REG_CALIB_START  0x88u
#define BMP280_REG_CHIP_ID      0xD0u
#define BMP280_REG_RESET        0xE0u
#define BMP280_REG_STATUS       0xF3u
#define BMP280_REG_CTRL_MEAS    0xF4u
#define BMP280_REG_CONFIG       0xF5u
#define BMP280_REG_PRESS_MSB    0xF7u

typedef struct {
  uint16_t dig_T1;
  int16_t  dig_T2;
  int16_t  dig_T3;
  uint16_t dig_P1;
  int16_t  dig_P2;
  int16_t  dig_P3;
  int16_t  dig_P4;
  int16_t  dig_P5;
  int16_t  dig_P6;
  int16_t  dig_P7;
  int16_t  dig_P8;
  int16_t  dig_P9;
} bmp280_calib_t;

static bmp280_calib_t s_calib;
static bool s_bmp280_present = false;
static int32_t s_t_fine = 0;

void bmp280_cs_idle_high(void)
{
  GPIO_PinOutSet(BMP280_CS_PORT, BMP280_CS_PIN);
}

static uint32_t s_saved_ctrl = 0;

static void bmp280_spi_ensure_bus(void)
{
  /* Keep LCD CS (PC03, active HIGH) de-asserted LOW while using USART2 for BMP280 */
  GPIO_PinModeSet(SL_MEMLCD_SPI_CS_PORT, SL_MEMLCD_SPI_CS_PIN, gpioModePushPull, 0);

  if ((USART2->EN & USART_EN_EN) == 0u) {
    USART_InitSync_TypeDef init = USART_INITSYNC_DEFAULT;
    init.baudrate = 1000000u;
    init.clockMode = usartClockMode0;
    init.msbf = true;

    GPIO_PinModeSet(SL_MEMLCD_SPI_TX_PORT, SL_MEMLCD_SPI_TX_PIN, gpioModePushPull, 0);
    GPIO_PinModeSet(SL_MEMLCD_SPI_CLK_PORT, SL_MEMLCD_SPI_CLK_PIN, gpioModePushPull, 0);
    USART_InitSync(USART2, &init);

    GPIO->USARTROUTE[2].TXROUTE =
      ((uint32_t)SL_MEMLCD_SPI_TX_PORT << _GPIO_USART_TXROUTE_PORT_SHIFT)
      | ((uint32_t)SL_MEMLCD_SPI_TX_PIN << _GPIO_USART_TXROUTE_PIN_SHIFT);
    GPIO->USARTROUTE[2].CLKROUTE =
      ((uint32_t)SL_MEMLCD_SPI_CLK_PORT << _GPIO_USART_CLKROUTE_PORT_SHIFT)
      | ((uint32_t)SL_MEMLCD_SPI_CLK_PIN << _GPIO_USART_CLKROUTE_PIN_SHIFT);
  }

  /* Save LCD SPI config (Mode 0) and switch to Mode 3 (CLKPOL=1, CLKPHA=1) for BMP280 */
  s_saved_ctrl = USART2->CTRL;
  USART_BaudrateSyncSet(USART2, 0u, 500000u);
  USART2->CTRL = (s_saved_ctrl & ~(USART_CTRL_CLKPOL | USART_CTRL_CLKPHA | USART_CTRL_SMSDELAY))
                 | USART_CTRL_CLKPOL | USART_CTRL_CLKPHA;

  /* Ensure USART2 RX (PC01 MISO) is enabled and routed */
  GPIO_PinModeSet(BMP280_MISO_PORT, BMP280_MISO_PIN, gpioModeInput, 0);
  GPIO->USARTROUTE[2].RXROUTE =
    ((uint32_t)BMP280_MISO_PORT << _GPIO_USART_RXROUTE_PORT_SHIFT)
    | ((uint32_t)BMP280_MISO_PIN << _GPIO_USART_RXROUTE_PIN_SHIFT);
  GPIO->USARTROUTE[2].ROUTEEN |= GPIO_USART_ROUTEEN_RXPEN
                               | GPIO_USART_ROUTEEN_TXPEN
                               | GPIO_USART_ROUTEEN_CLKPEN;

  /* Flush any stale bytes in USART2 RX FIFO */
  USART2->CMD = USART_CMD_CLEARRX;
}

static void bmp280_spi_restore_bus(void)
{
  USART2->CTRL = s_saved_ctrl;
}

static void bmp280_read_regs(uint8_t reg, uint8_t *buf, uint16_t len)
{
  bmp280_spi_ensure_bus();
  GPIO_PinOutClear(BMP280_CS_PORT, BMP280_CS_PIN);

  /* Bit 7 = 1 for SPI read */
  (void)USART_SpiTransfer(USART2, (uint8_t)(reg | 0x80u));
  for (uint16_t i = 0; i < len; i++) {
    buf[i] = USART_SpiTransfer(USART2, 0xFFu);
  }

  GPIO_PinOutSet(BMP280_CS_PORT, BMP280_CS_PIN);
  bmp280_spi_restore_bus();
}

static void bmp280_write_reg(uint8_t reg, uint8_t val)
{
  bmp280_spi_ensure_bus();
  GPIO_PinOutClear(BMP280_CS_PORT, BMP280_CS_PIN);

  /* Bit 7 = 0 for SPI write */
  (void)USART_SpiTransfer(USART2, (uint8_t)(reg & 0x7Fu));
  (void)USART_SpiTransfer(USART2, val);

  GPIO_PinOutSet(BMP280_CS_PORT, BMP280_CS_PIN);
  bmp280_spi_restore_bus();
}

static int32_t bmp280_compensate_T_int32(int32_t adc_T)
{
  int32_t var1, var2, T;
  var1 = ((((adc_T >> 3) - ((int32_t)s_calib.dig_T1 << 1))) * ((int32_t)s_calib.dig_T2)) >> 11;
  var2 = (((((adc_T >> 4) - ((int32_t)s_calib.dig_T1))
            * ((adc_T >> 4) - ((int32_t)s_calib.dig_T1))) >> 12)
          * ((int32_t)s_calib.dig_T3)) >> 14;
  s_t_fine = var1 + var2;
  T = (s_t_fine * 5 + 128) >> 8;
  return T; /* 0.01 degC */
}

static uint32_t bmp280_compensate_P_int64(int32_t adc_P)
{
  int64_t var1, var2, p;
  var1 = ((int64_t)s_t_fine) - 128000;
  var2 = var1 * var1 * (int64_t)s_calib.dig_P6;
  var2 = var2 + ((var1 * (int64_t)s_calib.dig_P5) << 17);
  var2 = var2 + (((int64_t)s_calib.dig_P4) << 35);
  var1 = ((var1 * var1 * (int64_t)s_calib.dig_P3) >> 8)
         + ((var1 * (int64_t)s_calib.dig_P2) << 12);
  var1 = (((((int64_t)1) << 47) + var1)) * ((int64_t)s_calib.dig_P1) >> 33;
  if (var1 == 0) {
    return 0u;
  }
  p = 1048576 - adc_P;
  p = (((p << 31) - var2) * 3125) / var1;
  var1 = (((int64_t)s_calib.dig_P9) * (p >> 13) * (p >> 13)) >> 25;
  var2 = (((int64_t)s_calib.dig_P8) * p) >> 19;
  p = ((p + var1 + var2) >> 8) + (((int64_t)s_calib.dig_P7) << 4);
  return (uint32_t)(p >> 8); /* Pa */
}

bool bmp280_init(void)
{
  uint8_t id = 0;
  uint8_t cal[24] = { 0 };

  s_bmp280_present = false;
  sl_clock_manager_enable_bus_clock(SL_BUS_CLOCK_GPIO);
  sl_clock_manager_enable_bus_clock(SL_BUS_CLOCK_USART2);

  /* Configure BMP280 CS (PD02) idle HIGH */
  GPIO_PinModeSet(BMP280_CS_PORT, BMP280_CS_PIN, gpioModePushPull, 1);

  /* Read chip ID */
  bmp280_read_regs(BMP280_REG_CHIP_ID, &id, 1u);
  if (id != BMP280_CHIP_ID_VALUE) {
    return false;
  }

  /* Soft reset */
  bmp280_write_reg(BMP280_REG_RESET, 0xB6u);
  sl_sleeptimer_delay_millisecond(10);

  /* Read 24-byte calibration table (0x88..0x9F) */
  bmp280_read_regs(BMP280_REG_CALIB_START, cal, sizeof(cal));
  s_calib.dig_T1 = (uint16_t)(cal[0]  | ((uint16_t)cal[1]  << 8));
  s_calib.dig_T2 = (int16_t) (cal[2]  | ((uint16_t)cal[3]  << 8));
  s_calib.dig_T3 = (int16_t) (cal[4]  | ((uint16_t)cal[5]  << 8));
  s_calib.dig_P1 = (uint16_t)(cal[6]  | ((uint16_t)cal[7]  << 8));
  s_calib.dig_P2 = (int16_t) (cal[8]  | ((uint16_t)cal[9]  << 8));
  s_calib.dig_P3 = (int16_t) (cal[10] | ((uint16_t)cal[11] << 8));
  s_calib.dig_P4 = (int16_t) (cal[12] | ((uint16_t)cal[13] << 8));
  s_calib.dig_P5 = (int16_t) (cal[14] | ((uint16_t)cal[15] << 8));
  s_calib.dig_P6 = (int16_t) (cal[16] | ((uint16_t)cal[17] << 8));
  s_calib.dig_P7 = (int16_t) (cal[18] | ((uint16_t)cal[19] << 8));
  s_calib.dig_P8 = (int16_t) (cal[20] | ((uint16_t)cal[21] << 8));
  s_calib.dig_P9 = (int16_t) (cal[22] | ((uint16_t)cal[23] << 8));

  if (s_calib.dig_T1 == 0u || s_calib.dig_P1 == 0u) {
    return false;
  }

  /* config (0xF5): t_sb = 500ms (100), IIR filter = x4 (010), 4-wire SPI (0) */
  bmp280_write_reg(BMP280_REG_CONFIG, (4u << 5) | (2u << 2));
  /* ctrl_meas (0xF4): osrs_t = x2 (010), osrs_p = x16 (101), mode = Normal (11) */
  bmp280_write_reg(BMP280_REG_CTRL_MEAS, (2u << 5) | (5u << 2) | 3u);

  s_bmp280_present = true;
  return true;
}

bool bmp280_read(bmp280_data_t *out)
{
  uint8_t raw[6] = { 0 };
  uint8_t id = 0;
  int32_t adc_P, adc_T;

  if (out == NULL) {
    return false;
  }
  out->valid = false;

  bmp280_read_regs(BMP280_REG_CHIP_ID, &id, 1u);
  if (id != BMP280_CHIP_ID_VALUE) {
    s_bmp280_present = false;
    return false;
  }

  bmp280_read_regs(BMP280_REG_PRESS_MSB, raw, sizeof(raw));
  adc_P = ((int32_t)raw[0] << 12) | ((int32_t)raw[1] << 4) | ((int32_t)raw[2] >> 4);
  adc_T = ((int32_t)raw[3] << 12) | ((int32_t)raw[4] << 4) | ((int32_t)raw[5] >> 4);

  if (adc_P == 0x80000 || adc_T == 0x80000) {
    return false;
  }

  out->temp_cdeg = bmp280_compensate_T_int32(adc_T);
  out->press_pa = bmp280_compensate_P_int64(adc_P);
  out->valid = (out->press_pa >= 30000u && out->press_pa <= 110000u);
  s_bmp280_present = out->valid;
  return out->valid;
}

bool bmp280_is_present(void)
{
  return s_bmp280_present;
}
