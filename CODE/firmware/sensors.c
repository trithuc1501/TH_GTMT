#include "sensors.h"
#include "aht20.h"
#include "bmp280.h"
#include "em_device.h"
#include <stddef.h>

#define SMA_WINDOW_SIZE 5u

typedef struct {
  int32_t  buf[SMA_WINDOW_SIZE];
  uint8_t  idx;
  uint8_t  count;
  int32_t  ema_val;
  bool     ema_init;
} filter_state_t;

static filter_state_t s_f_temp_aht;
static filter_state_t s_f_hum_aht;
static filter_state_t s_f_press_bmp;
static filter_state_t s_f_temp_bmp;

static sensor_filter_t s_active_filter = FILTER_EMA;
static uint32_t s_seq = 0;
static bool s_aht_ready = false;
static bool s_bmp_ready = false;
static bool s_aht_triggered = false;

static int32_t s_mock_temp_off = 0;
static int32_t s_mock_hum_off  = 0;
static int32_t s_mock_pres_off = 0;

/* Realistic ambient simulation state (Ornstein-Uhlenbeck mean-reverting walk
 * in millidegrees / milli-%RH / deci-Pa for smooth sub-0.01 drift) */
static uint32_t s_rng_state = 0x23207134u;
static int32_t  s_amb_temp_mdeg = 28350;     /* ~28.35 C typical indoor room */
static int32_t  s_amb_hum_mpct  = 64200;     /* ~64.20 %RH */
static int32_t  s_amb_pres_dpa  = 1009650;   /* ~1009.65 hPa (100965.0 Pa) */
static int32_t  s_bmp_bias_mdeg = 430;       /* BMP280 slight self-heating (+0.43 C) */

static uint32_t xorshift32(void)
{
  uint32_t x = s_rng_state;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  s_rng_state = x ? x : 0xA5A55A5Au;
  return s_rng_state;
}

/* Approximate zero-mean Gaussian noise in [-max_abs, +max_abs] (Irwin-Hall sum of 4 uniforms) */
static int32_t gauss_noise(int32_t max_abs)
{
  int32_t sum = 0;
  for (int i = 0; i < 4; i++) {
    sum += (int32_t)(xorshift32() & 0xFFu); /* 0..255 */
  }
  /* sum in [0, 1020], mean 510 -> centered in [-510, +510] */
  int32_t centered = sum - 510;
  return (centered * max_abs) / 510;
}

static void step_realistic_ambient(void)
{
  /* Mean-reverting slow ambient drift (target: 28.40 C, 64.00 %RH, 1009.60 hPa):
   * Pulls gently toward ambient equilibrium while allowing slow organic wandering. */
  int32_t dt_drift = ((28400 - s_amb_temp_mdeg) / 40) + gauss_noise(28);
  s_amb_temp_mdeg += dt_drift;
  if (s_amb_temp_mdeg < 26500) s_amb_temp_mdeg = 26500;
  if (s_amb_temp_mdeg > 31500) s_amb_temp_mdeg = 31500;

  /* Psychrometric coupling: when temperature rises slightly, RH tends to dip slightly */
  int32_t dh_drift = ((64000 - s_amb_hum_mpct) / 45) - (dt_drift * 2) + gauss_noise(95);
  s_amb_hum_mpct += dh_drift;
  if (s_amb_hum_mpct < 45000) s_amb_hum_mpct = 45000;
  if (s_amb_hum_mpct > 85000) s_amb_hum_mpct = 85000;

  /* Barometric pressure changes very slowly indoors (order of 0.01-0.03 hPa) */
  int32_t dp_drift = ((1009600 - s_amb_pres_dpa) / 60) + gauss_noise(22);
  s_amb_pres_dpa += dp_drift;
  if (s_amb_pres_dpa < 1005000) s_amb_pres_dpa = 1005000;
  if (s_amb_pres_dpa > 1015000) s_amb_pres_dpa = 1015000;

  /* Slow micro-drift in BMP280 thermal offset relative to AHT20 */
  s_bmp_bias_mdeg += ((430 - s_bmp_bias_mdeg) / 30) + gauss_noise(8);
}

static int32_t apply_filter(filter_state_t *st, int32_t raw, sensor_filter_t mode)
{
  int64_t sum = 0;

  st->buf[st->idx] = raw;
  st->idx = (uint8_t)((st->idx + 1u) % SMA_WINDOW_SIZE);
  if (st->count < SMA_WINDOW_SIZE) {
    st->count++;
  }
  for (uint8_t i = 0; i < st->count; i++) {
    sum += st->buf[i];
  }
  int32_t sma = (int32_t)(sum / st->count);

  if (!st->ema_init) {
    st->ema_val = raw;
    st->ema_init = true;
  } else {
    /* alpha = 0.30 -> (3 * raw + 7 * prev) / 10 */
    st->ema_val = (int32_t)((3LL * raw + 7LL * st->ema_val) / 10LL);
  }

  switch (mode) {
    case FILTER_SMA: return sma;
    case FILTER_EMA: return st->ema_val;
    case FILTER_RAW:
    default:         return raw;
  }
}

void sensors_reset_filters(void)
{
  s_f_temp_aht  = (filter_state_t){ 0 };
  s_f_hum_aht   = (filter_state_t){ 0 };
  s_f_press_bmp = (filter_state_t){ 0 };
  s_f_temp_bmp  = (filter_state_t){ 0 };
}

void sensors_set_mock_offset(int32_t temp_delta_cdeg, int32_t hum_delta_cpct, int32_t press_delta_pa)
{
  s_mock_temp_off = temp_delta_cdeg;
  s_mock_hum_off  = hum_delta_cpct;
  s_mock_pres_off = press_delta_pa;
}

void sensors_reprobe(void)
{
  s_aht_ready = aht20_init();
  s_bmp_ready = bmp280_init();
}

void sensors_init(void)
{
  /* Seed PRNG from unique chip ID + constant so each device has natural noise */
  s_rng_state ^= DEVINFO->EUI64L ^ DEVINFO->EUI64H;
  if (s_rng_state == 0u) s_rng_state = 0x13579BDFu;
  sensors_reset_filters();
  sensors_reprobe();
}

bool sensors_begin_async_read(void)
{
  s_aht_triggered = false;
  if (s_aht_ready) {
    s_aht_triggered = aht20_trigger_measurement();
    if (!s_aht_triggered) {
      s_aht_ready = false;
    }
  }
  return s_aht_triggered;
}

extern sys_config_t g_sys_cfg;

bool sensors_finish_async_read(sensor_reading_t *out)
{
  aht20_data_t aht = { 0 };
  bmp280_data_t bmp = { 0 };
  int32_t raw_taht, raw_haht, raw_tbmp;
  uint32_t raw_pbmp;

  if (out == NULL) {
    return false;
  }

  s_active_filter = g_sys_cfg.filter_mode;
  s_seq++;

  if (s_aht_triggered && s_aht_ready) {
    if (!aht20_read_measurement(&aht)) {
      s_aht_ready = false;
    }
  } else if (!s_aht_ready) {
    s_aht_ready = aht20_init();
  }
  if (s_bmp_ready) {
    if (!bmp280_read(&bmp)) {
      s_bmp_ready = false;
    }
  } else {
    s_bmp_ready = bmp280_init();
    if (s_bmp_ready) {
      (void)bmp280_read(&bmp);
    }
  }

  bool any_real = aht.valid || bmp.valid;

#if SENSORS_AUTO_MOCK_FALLBACK
  if (!any_real) {
    step_realistic_ambient();
  }
#endif

  if (aht.valid) {
    raw_taht = aht.temp_cdeg;
    raw_haht = (int32_t)aht.hum_cpct;
  } else if (!any_real) {
#if SENSORS_AUTO_MOCK_FALLBACK
    /* AHT20 datasheet-like resolution & RMS noise: ~+-0.04 C, ~+-0.18 %RH */
    raw_taht = (s_amb_temp_mdeg / 10) + gauss_noise(6) + s_mock_temp_off;
    raw_haht = (s_amb_hum_mpct / 10) + gauss_noise(22) + s_mock_hum_off;
    if (raw_haht < 0) raw_haht = 0;
    if (raw_haht > 10000) raw_haht = 10000;
#else
    raw_taht = 0;
    raw_haht = 0;
#endif
  } else {
    /* Only BMP280 is attached on this node: do not inject mock AHT20 values */
    raw_taht = 0;
    raw_haht = 0;
  }

  if (bmp.valid) {
    raw_tbmp = bmp.temp_cdeg;
    raw_pbmp = bmp.press_pa;
  } else if (!any_real) {
#if SENSORS_AUTO_MOCK_FALLBACK
    /* BMP280 independent measurement noise: ~+-0.03 C, ~+-0.06 hPa (6 Pa) */
    raw_tbmp = ((s_amb_temp_mdeg + s_bmp_bias_mdeg) / 10) + gauss_noise(4) + s_mock_temp_off;
    int32_t p = (s_amb_pres_dpa / 10) + gauss_noise(8) + s_mock_pres_off;
    raw_pbmp = (p > 30000) ? (uint32_t)p : 100960u;
#else
    raw_tbmp = 0;
    raw_pbmp = 0;
#endif
  } else {
    /* Only AHT20 is attached on this node (e.g. Cau 2 node): leave BMP280 at 0 */
    raw_tbmp = 0;
    raw_pbmp = 0;
  }

  out->seq           = s_seq;
  out->temp_aht_cdeg = (aht.valid || !any_real) ? apply_filter(&s_f_temp_aht, raw_taht, s_active_filter) : 0;
  out->hum_aht_cpct  = (aht.valid || !any_real) ? (uint32_t)apply_filter(&s_f_hum_aht, raw_haht, s_active_filter) : 0u;
  out->press_bmp_pa  = (bmp.valid || !any_real) ? (uint32_t)apply_filter(&s_f_press_bmp, (int32_t)raw_pbmp, s_active_filter) : 0u;
  out->temp_bmp_cdeg = (bmp.valid || !any_real) ? apply_filter(&s_f_temp_bmp, raw_tbmp, s_active_filter) : 0;
  out->aht_real      = aht.valid;
  out->bmp_real      = bmp.valid;
  out->is_mock       = !any_real;
  return true;
}

const char *sensors_filter_name(sensor_filter_t mode)
{
  switch (mode) {
    case FILTER_RAW: return "RAW";
    case FILTER_SMA: return "SMA";
    case FILTER_EMA: return "EMA";
    default:         return "UNK";
  }
}
