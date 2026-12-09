#include "em_common.h"
#include "em_gpio.h"
#include "app_assert.h"
#include "app_timer.h"
#include "sl_bluetooth.h"
#include "app.h"

#include "aht20.h"
#include "bmp280.h"
#include "sensors.h"
#include "custom_adv.h"
#include "lcd_ui.h"
#include "uart_proto.h"

/* Heartbeat LED1 on BRD4180B (PD03) -- avoid PD02 (LED0) which is BMP280 CS */
#define HEARTBEAT_LED_PORT gpioPortD
#define HEARTBEAT_LED_PIN  3u

sys_config_t g_sys_cfg = {
  .sample_period_ms = SAMPLE_PERIOD_DEFAULT_MS,
  .adv_interval_ms  = ADV_INTERVAL_DEFAULT_MS,
  .filter_mode      = FILTER_EMA,
  .display_mask     = DISPLAY_MASK_ALL,
  .node_id          = NODE_ID_DEFAULT,
  .tx_power_1m      = ADV_TX_POWER_1M_DEFAULT
};

static app_timer_t s_sample_timer;
static app_timer_t s_aht_wait_timer;
static sensor_reading_t s_last_reading;
static bool s_have_reading = false;

static void complete_sample_cycle(void)
{
  if (!sensors_finish_async_read(&s_last_reading)) {
    return;
  }
  s_have_reading = true;

  GPIO_PinOutToggle(HEARTBEAT_LED_PORT, HEARTBEAT_LED_PIN);
  lcd_ui_update(&s_last_reading, &g_sys_cfg);
  custom_adv_update(&s_last_reading, (uint8_t)g_sys_cfg.filter_mode);
  uart_proto_send_data(&s_last_reading, &g_sys_cfg);
}

static void aht_wait_timer_cb(app_timer_t *timer, void *data)
{
  (void)timer;
  (void)data;
  complete_sample_cycle();
}

static void sample_timer_cb(app_timer_t *timer, void *data)
{
  (void)timer;
  (void)data;

  if (sensors_begin_async_read()) {
    /* AHT20 is present and triggered; wait 90ms non-blocking for conversion */
    (void)app_timer_start(&s_aht_wait_timer,
                          AHT20_MEAS_DELAY_MS + 5u,
                          aht_wait_timer_cb,
                          NULL,
                          false);
  } else {
    /* Either AHT20 is absent (mock fallback) or only BMP280 is present */
    complete_sample_cycle();
  }
}

static void restart_sample_timer(void)
{
  (void)app_timer_stop(&s_sample_timer);
  sl_status_t sc = app_timer_start(&s_sample_timer,
                                   g_sys_cfg.sample_period_ms,
                                   sample_timer_cb,
                                   NULL,
                                   true);
  app_assert_status(sc);
}

static void on_uart_cfg_changed(void)
{
  restart_sample_timer();
  custom_adv_set_node(g_sys_cfg.node_id, g_sys_cfg.tx_power_1m);
  if (s_have_reading) {
    lcd_ui_update(&s_last_reading, &g_sys_cfg);
    custom_adv_update(&s_last_reading, (uint8_t)g_sys_cfg.filter_mode);
  }
}

SL_WEAK void app_init(void)
{
  GPIO_PinModeSet(HEARTBEAT_LED_PORT, HEARTBEAT_LED_PIN, gpioModePushPull, 0);

  /* Initialize LCD first so USART2 SPI bus is configured before BMP280 probe */
  lcd_ui_init();
  sensors_init();
  uart_proto_init(on_uart_cfg_changed);

  uart_proto_send_info("NHOM7 firmware initialized");
  uart_proto_send_cfg(&g_sys_cfg, aht20_is_present(), bmp280_is_present());

  restart_sample_timer();
}

SL_WEAK void app_process_action(void)
{
  uart_proto_poll();
}

void sl_bt_on_event(sl_bt_msg_t *evt)
{
  switch (SL_BT_MSG_ID(evt->header)) {
    case sl_bt_evt_system_boot_id:
      custom_adv_init(g_sys_cfg.adv_interval_ms, g_sys_cfg.node_id, g_sys_cfg.tx_power_1m);
      if (s_have_reading) {
        custom_adv_update(&s_last_reading, (uint8_t)g_sys_cfg.filter_mode);
      }
      uart_proto_send_info("BLE advertising started (NHOM7_X)");
      break;

    case sl_bt_evt_connection_opened_id:
      uart_proto_send_info("BLE client connected");
      break;

    case sl_bt_evt_connection_closed_id:
      custom_adv_restart();
      uart_proto_send_info("BLE client disconnected, advertising restarted");
      break;

    default:
      break;
  }
}
