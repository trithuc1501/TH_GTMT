#include "aht20.h"
#include "sl_i2cspm_instances.h"
#include "sl_sleeptimer.h"
#include "em_i2c.h"
#include <stddef.h>

static bool s_aht20_present = false;

static I2C_TransferReturn_TypeDef i2c_tx(uint8_t addr, const uint8_t *buf, uint16_t len)
{
  I2C_TransferSeq_TypeDef seq = { 0 };
  seq.addr = (uint16_t)addr << 1;
  seq.flags = I2C_FLAG_WRITE;
  seq.buf[0].data = (uint8_t *)buf;
  seq.buf[0].len = len;
  return I2CSPM_Transfer(sl_i2cspm_inst, &seq);
}

static I2C_TransferReturn_TypeDef i2c_rx(uint8_t addr, uint8_t *buf, uint16_t len)
{
  I2C_TransferSeq_TypeDef seq = { 0 };
  seq.addr = (uint16_t)addr << 1;
  seq.flags = I2C_FLAG_READ;
  seq.buf[0].data = buf;
  seq.buf[0].len = len;
  return I2CSPM_Transfer(sl_i2cspm_inst, &seq);
}

static uint8_t aht20_crc8(const uint8_t *data, uint8_t len)
{
  uint8_t crc = 0xFFu;
  for (uint8_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (uint8_t bit = 0; bit < 8; bit++) {
      if (crc & 0x80u) {
        crc = (uint8_t)((crc << 1) ^ 0x31u);
      } else {
        crc <<= 1;
      }
    }
  }
  return crc;
}

bool aht20_init(void)
{
  uint8_t status = 0;
  s_aht20_present = false;

  sl_sleeptimer_delay_millisecond(20);

  if (i2c_rx(AHT20_I2C_ADDR, &status, 1u) != i2cTransferDone) {
    /* Try soft reset once in case bus or sensor was mid-transfer */
    uint8_t reset_cmd = 0xBAu;
    if (i2c_tx(AHT20_I2C_ADDR, &reset_cmd, 1u) != i2cTransferDone) {
      return false;
    }
    sl_sleeptimer_delay_millisecond(20);
    if (i2c_rx(AHT20_I2C_ADDR, &status, 1u) != i2cTransferDone) {
      return false;
    }
  }

  /* Check calibration bit [3] */
  if ((status & 0x08u) == 0u) {
    uint8_t init_cmd[3] = { 0xBEu, 0x08u, 0x00u };
    if (i2c_tx(AHT20_I2C_ADDR, init_cmd, sizeof(init_cmd)) != i2cTransferDone) {
      return false;
    }
    sl_sleeptimer_delay_millisecond(15);
  }

  s_aht20_present = true;
  return true;
}

bool aht20_trigger_measurement(void)
{
  uint8_t cmd[3] = { 0xACu, 0x33u, 0x00u };
  if (i2c_tx(AHT20_I2C_ADDR, cmd, sizeof(cmd)) != i2cTransferDone) {
    s_aht20_present = false;
    return false;
  }
  return true;
}

bool aht20_read_measurement(aht20_data_t *out)
{
  uint8_t rx[7] = { 0 };
  uint32_t raw_hum;
  uint32_t raw_temp;
  int64_t calc;

  if (out == NULL) {
    return false;
  }
  out->valid = false;

  if (i2c_rx(AHT20_I2C_ADDR, rx, sizeof(rx)) != i2cTransferDone) {
    s_aht20_present = false;
    return false;
  }

  /* Bit [7] == 1 means sensor is still busy converting */
  if (rx[0] & 0x80u) {
    return false;
  }

  /* Verify CRC-8 over bytes 0..5 against byte 6 */
  if (aht20_crc8(rx, 6u) != rx[6]) {
    return false;
  }

  raw_hum = (((uint32_t)rx[1] << 16) | ((uint32_t)rx[2] << 8) | (uint32_t)rx[3]) >> 4;
  raw_temp = (((uint32_t)(rx[3] & 0x0Fu) << 16) | ((uint32_t)rx[4] << 8) | (uint32_t)rx[5]);

  /* RH(%) = (raw_hum / 1048576) * 100 -> in 0.01% = (raw_hum * 10000) / 1048576 */
  calc = ((int64_t)raw_hum * 10000LL) >> 20;
  if (calc < 0) calc = 0;
  if (calc > 10000) calc = 10000;
  out->hum_cpct = (uint32_t)calc;

  /* T(C) = (raw_temp / 1048576) * 200 - 50 -> in 0.01C = ((raw_temp * 20000) >> 20) - 5000 */
  calc = (((int64_t)raw_temp * 20000LL) >> 20) - 5000LL;
  out->temp_cdeg = (int32_t)calc;

  out->valid = true;
  s_aht20_present = true;
  return true;
}

bool aht20_is_present(void)
{
  return s_aht20_present;
}
