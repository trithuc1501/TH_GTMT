#include "lcd_ui.h"
#include "bmp280.h"
#include "sl_board_control.h"
#include "em_assert.h"
#include "glib.h"
#include "dmd.h"
#include <stdio.h>
#include <stdlib.h>

static GLIB_Context_t s_glib_ctx;
static bool s_lcd_ok = false;

static void fmt_fixed2(char *buf, size_t sz, int32_t centi_val)
{
  uint32_t mag;
  const char *sign = "";
  if (centi_val < 0) {
    sign = "-";
    mag = (uint32_t)(-(int64_t)centi_val);
  } else {
    mag = (uint32_t)centi_val;
  }
  snprintf(buf, sz, "%s%lu.%02lu",
           sign,
           (unsigned long)(mag / 100u),
           (unsigned long)(mag % 100u));
}

void lcd_ui_init(void)
{
  uint32_t status;

  /* Make sure BMP280 CS is idle HIGH before LCD uses USART2 */
  bmp280_cs_idle_high();

  status = sl_board_enable_display();
  if (status != SL_STATUS_OK) {
    return;
  }
  status = DMD_init(0);
  if (status != DMD_OK) {
    return;
  }
  status = GLIB_contextInit(&s_glib_ctx);
  if (status != GLIB_OK) {
    return;
  }

  s_glib_ctx.backgroundColor = White;
  s_glib_ctx.foregroundColor = Black;
  GLIB_clear(&s_glib_ctx);
  GLIB_setFont(&s_glib_ctx, (GLIB_Font_t *)&GLIB_FontNarrow6x8);

  GLIB_drawStringOnLine(&s_glib_ctx, "=== NHOM7 MONITOR ===", 0, GLIB_ALIGN_LEFT, 2, 4, true);
  GLIB_drawStringOnLine(&s_glib_ctx, "Init sensors & BLE...", 2, GLIB_ALIGN_LEFT, 2, 4, true);
  DMD_updateDisplay();
  s_lcd_ok = true;
}

void lcd_ui_update(const sensor_reading_t *r, const sys_config_t *cfg)
{
  char line[32];
  char num[16];

  if (!s_lcd_ok || r == NULL || cfg == NULL) {
    return;
  }

  /* Ensure BMP280 is deselected before touching shared SPI bus */
  bmp280_cs_idle_high();

  GLIB_clear(&s_glib_ctx);

  snprintf(line, sizeof(line), "NHOM7 N%u #%lu",
           (unsigned int)cfg->node_id, (unsigned long)r->seq);
  GLIB_drawStringOnLine(&s_glib_ctx, line, 0, GLIB_ALIGN_LEFT, 2, 2, true);
  GLIB_drawStringOnLine(&s_glib_ctx, "---------------------", 1, GLIB_ALIGN_LEFT, 2, 2, true);

  if (cfg->display_mask & DISPLAY_MASK_AHT20) {
    if (r->aht_real || r->is_mock) {
      fmt_fixed2(num, sizeof(num), r->temp_aht_cdeg);
      snprintf(line, sizeof(line), "Temp: %s C", num);
      GLIB_drawStringOnLine(&s_glib_ctx, line, 2, GLIB_ALIGN_LEFT, 2, 2, true);

      fmt_fixed2(num, sizeof(num), (int32_t)r->hum_aht_cpct);
      snprintf(line, sizeof(line), "Humi: %s %%", num);
      GLIB_drawStringOnLine(&s_glib_ctx, line, 3, GLIB_ALIGN_LEFT, 2, 2, true);
    } else {
      GLIB_drawStringOnLine(&s_glib_ctx, "Temp: --", 2, GLIB_ALIGN_LEFT, 2, 2, true);
      GLIB_drawStringOnLine(&s_glib_ctx, "Humi: --", 3, GLIB_ALIGN_LEFT, 2, 2, true);
    }
  } else {
    GLIB_drawStringOnLine(&s_glib_ctx, "AHT20: [HIDDEN]", 2, GLIB_ALIGN_LEFT, 2, 2, true);
    GLIB_drawStringOnLine(&s_glib_ctx, " ", 3, GLIB_ALIGN_LEFT, 2, 2, true);
  }

  if (cfg->display_mask & DISPLAY_MASK_BMP280) {
    if (r->bmp_real || r->is_mock) {
      fmt_fixed2(num, sizeof(num), (int32_t)r->press_bmp_pa);
      snprintf(line, sizeof(line), "Pres: %s hPa", num);
      GLIB_drawStringOnLine(&s_glib_ctx, line, 4, GLIB_ALIGN_LEFT, 2, 2, true);

      fmt_fixed2(num, sizeof(num), r->temp_bmp_cdeg);
      snprintf(line, sizeof(line), "Tbmp: %s C", num);
      GLIB_drawStringOnLine(&s_glib_ctx, line, 5, GLIB_ALIGN_LEFT, 2, 2, true);
    } else {
      GLIB_drawStringOnLine(&s_glib_ctx, "Pres: --", 4, GLIB_ALIGN_LEFT, 2, 2, true);
      GLIB_drawStringOnLine(&s_glib_ctx, "Tbmp: --", 5, GLIB_ALIGN_LEFT, 2, 2, true);
    }
  } else {
    GLIB_drawStringOnLine(&s_glib_ctx, "BMP280: [HIDDEN]", 4, GLIB_ALIGN_LEFT, 2, 2, true);
    GLIB_drawStringOnLine(&s_glib_ctx, " ", 5, GLIB_ALIGN_LEFT, 2, 2, true);
  }

  GLIB_drawStringOnLine(&s_glib_ctx, "---------------------", 6, GLIB_ALIGN_LEFT, 2, 2, true);

  snprintf(line, sizeof(line), "Smp : %lu ms", (unsigned long)cfg->sample_period_ms);
  GLIB_drawStringOnLine(&s_glib_ctx, line, 7, GLIB_ALIGN_LEFT, 2, 2, true);

  snprintf(line, sizeof(line), "Adv:%ums Tx1m:%d",
           (unsigned int)cfg->adv_interval_ms, (int)cfg->tx_power_1m);
  GLIB_drawStringOnLine(&s_glib_ctx, line, 8, GLIB_ALIGN_LEFT, 2, 2, true);

  snprintf(line, sizeof(line), "Filt: %s  Src:%s",
           sensors_filter_name(cfg->filter_mode),
           r->is_mock ? "MOCK" : "REAL");
  GLIB_drawStringOnLine(&s_glib_ctx, line, 9, GLIB_ALIGN_LEFT, 2, 2, true);

  snprintf(line, sizeof(line), "AHT:%s  BMP:%s",
           r->aht_real ? "OK" : "--",
           r->bmp_real ? "OK" : "--");
  GLIB_drawStringOnLine(&s_glib_ctx, line, 10, GLIB_ALIGN_LEFT, 2, 2, true);

  DMD_updateDisplay();
}
