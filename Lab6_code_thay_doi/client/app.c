/* [GHI CHU] Danh dau thay doi so voi code mau Lab 6:
 *   [THEM] = doan code them moi, [SUA] = doan code sua lai.
 *   Bai 1: gui MSSV (giu PB0).  Bai 2: gui uptime (PB0), trang thai 2 LED (PB1).
 *   Code mau (gui cam bien dinh ky) duoc rut gon: giu PB1 de gui cam bien. */
/***************************************************************************//**
 * @file app.c
 * @brief Core application logic for the vendor client node.
 *******************************************************************************
 * # License
 * <b>Copyright 2022 Silicon Laboratories Inc. www.silabs.com</b>
 *******************************************************************************
 *
 * SPDX-License-Identifier: Zlib
 *
 * The licensor of this software is Silicon Laboratories Inc.
 *
 * This software is provided 'as-is', without any express or implied
 * warranty. In no event will the authors be held liable for any damages
 * arising from the use of this software.
 *
 * Permission is granted to anyone to use this software for any purpose,
 * including commercial applications, and to alter it and redistribute it
 * freely, subject to the following restrictions:
 *
 * 1. The origin of this software must not be misrepresented; you must not
 *    claim that you wrote the original software. If you use this software
 *    in a product, an acknowledgment in the product documentation would be
 *    appreciated but is not required.
 * 2. Altered source versions must be plainly marked as such, and must not be
 *    misrepresented as being the original software.
 * 3. This notice may not be removed or altered from any source distribution.
 *
 ******************************************************************************
 * # Experimental Quality
 * This code has not been formally tested and is provided as-is. It is not
 * suitable for production environments. In addition, this code will not be
 * maintained and there may be no bug maintenance planned for these resources.
 * Silicon Labs may update projects from time to time.
 ******************************************************************************/
#include <stdio.h>
#include "em_common.h"
#include "app_assert.h"
#include "app_log.h"
#include "sl_status.h"
#include "app.h"
#include "gatt_db.h"

#include "sl_btmesh_api.h"
#include "sl_bt_api.h"
#include "app_timer.h"
#include "nvm3_default.h"  // [THEM] dung cho factory reset (xoa NVM)
#include "sl_sleeptimer.h"  // [THEM] lay thoi gian hoat dong (uptime)
#include "sl_sensor_rht.h"

#include "my_model_def.h"

#include "app_button_press.h"
#include "sl_simple_button.h"
#include "sl_simple_button_instances.h"
#include "sl_simple_led_instances.h"  // [THEM] dieu khien 2 LED that

// Tin hieu gui tu callback nut nhan sang sl_bt_on_event
#define EX_B0_PRESS                                 ((1) << 5)
#define EX_B0_LONG_PRESS                            ((1) << 6)
#define EX_B1_PRESS                                 ((1) << 7)
#define EX_B1_LONG_PRESS                            ((1) << 8)

#define BUTTON_PRESS_BUTTON_0                       0

/// Length of the display name buffer
#define NAME_BUF_LEN                   20

#ifdef SL_CATALOG_BTMESH_WSTK_LCD_PRESENT
#include "sl_btmesh_wstk_lcd.h"
#define lcd_print(...) sl_btmesh_LCD_write(__VA_ARGS__)
#else
#define lcd_print(...)
#endif // SL_CATALOG_BTMESH_WSTK_LCD_PRESENT

// >>> [THEM] danh sach MSSV + bo dem 2 bit cua LED
// MSSV cua cac thanh vien trong nhom (2-4 nguoi)
static const uint32_t mssv_list[] = {23207134, 23207115, 23207130, 23207092};

static uint8_t sensor_data[8];
static uint8_t led_state = 0;      // dem 2 bit: 00 -> 01 -> 10 -> 11 -> 00 ...
// <<< [HET THEM]
static uint16_t my_address = 0;

static my_model_t my_model = {
  .elem_index = PRIMARY_ELEMENT,
  .vendor_id = VENDOR_ID,
  .model_id = MY_VENDOR_CLIENT_ID,
  .publish = 1,
  .opcodes_len = NUMBER_OF_OPCODES,
  .opcodes_data = {sensor_status, student_id, uptime_status, led_status}  // [SUA] dang ky 4 opcode thay vi 1
};

static void factory_reset(void);
static void initialize_client_settings(void);

/**************************************************************************//**
 * Gui 1 goi tin vendor model (publish) toi dia chi da duoc Provisioner cau hinh.
 *****************************************************************************/
// >>> [THEM] ham chung de publish 1 goi vendor model
static void send_data(uint8_t opcode, uint8_t *data, uint8_t len)
{
  sl_status_t sc = sl_btmesh_vendor_model_set_publication(my_model.elem_index,
                                                          my_model.vendor_id,
                                                          my_model.model_id,
                                                          opcode,
                                                          1,
                                                          len,
                                                          data);
  if (sc == SL_STATUS_OK) {
    sc = sl_btmesh_vendor_model_publish(my_model.elem_index,
                                        my_model.vendor_id,
                                        my_model.model_id);
  }
  if (sc == SL_STATUS_OK) {
    app_log("Publish opcode 0x%02X done.\r\n", opcode);
  } else {
    app_log("Publish opcode 0x%02X error: 0x%04lX\r\n", opcode, sc);
  }
}
// <<< [HET THEM]

// >>> [THEM] Bai 2: gui uptime (4 byte, giay)
/// Gui thoi gian hoat dong (giay) ke tu luc cap nguon
static void send_uptime(void)
{
  uint64_t ms;
  sl_sleeptimer_tick64_to_ms(sl_sleeptimer_get_tick_count64(), &ms);
  uint32_t sec = (uint32_t)(ms / 1000);
  uint8_t data[4] = {sec, sec >> 8, sec >> 16, sec >> 24};
  app_log("Uptime = %lu s\r\n", sec);
  send_data(uptime_status, data, 4);
// <<< [HET THEM]
}

// >>> [THEM] Bai 2: gui trang thai 2 LED (1 byte)
/// Gui trang thai 2 LED (2 bit)
static void send_led_state(void)
{
  app_log("LED[0]: %s, LED[1]: %s\r\n",
          (led_state & 2) ? "ON" : "OFF", (led_state & 1) ? "ON" : "OFF");
  send_data(led_status, &led_state, 1);
// <<< [HET THEM]
}

// >>> [THEM] Bai 1: gui danh sach MSSV
/// Gui danh sach MSSV (moi MSSV 4 byte, byte thap truoc)
static void send_mssv(void)
{
  uint8_t data[4 * sizeof(mssv_list) / sizeof(mssv_list[0])];
  for (uint32_t i = 0; i < sizeof(mssv_list) / sizeof(mssv_list[0]); i++) {
    for (int j = 0; j < 4; j++) {
      data[i * 4 + j] = mssv_list[i] >> (8 * j);
    }
  }
  send_data(student_id, data, sizeof(data));
// <<< [HET THEM]
}

// >>> [SUA] gui cam bien (rut gon tu code mau)
/// Doc cam bien (gia lap) va gui: 4 byte do am + 4 byte nhiet do
static void send_sensor(void)
{
  uint32_t humidity;
  int32_t temperature;
  if (sl_sensor_rht_get(&humidity, &temperature) != SL_STATUS_OK) {
    app_log("Error while reading sensor.\r\n");
    return;
  }
  for (int i = 0; i < 4; i++) {
    sensor_data[i] = humidity >> (8 * i);
    sensor_data[i + 4] = temperature >> (8 * i);
  }
  send_data(sensor_status, sensor_data, 8);
// <<< [HET SUA]
}

// >>> [THEM] Bai 2: bo dem 2 bit tang moi 5 s, hien len 2 LED
/// Moi 5 giay tang bo dem 2 bit cua 2 LED
static app_timer_t led_timer;
static void led_timer_cb(app_timer_t *handle, void *data)
{
  (void)handle;
  (void)data;
  led_state = (led_state + 1) & 0x03;
  // Hien thi bo dem 2 bit len 2 LED that cua Client (bit1 = LED0, bit0 = LED1)
  if (led_state & 0x02) sl_led_turn_on(&sl_led_led0); else sl_led_turn_off(&sl_led_led0);
  if (led_state & 0x01) sl_led_turn_on(&sl_led_led1); else sl_led_turn_off(&sl_led_led1);
// <<< [HET THEM]
}

/**************************************************************************//**
 * Application Init.
 *****************************************************************************/
SL_WEAK void app_init(void)
{
  app_log("=================\r\n");
  app_log("Client Device\r\n");
  app_button_press_enable();
  app_timer_start(&led_timer, 5000, led_timer_cb, NULL, true);  // [THEM] chay timer 5 s cho bo dem LED
}

/**************************************************************************//**
 * Application Process Action.
 *****************************************************************************/
SL_WEAK void app_process_action(void)
{
}

/***************************************************************************//**
 * Set device name in the GATT database. A unique name is generated using
 * the two last bytes from the Bluetooth address of this device. Name is also
 * displayed on the LCD.
 *
 * @param[in] addr  Pointer to Bluetooth address.
 ******************************************************************************/
static void set_device_name(bd_addr *addr)
{
  char name[NAME_BUF_LEN];
  sl_status_t result;

  // Create unique device name using the last two bytes of the Bluetooth address
  snprintf(name, NAME_BUF_LEN, "Client %02x:%02x",
           addr->addr[1], addr->addr[0]);

  app_log("Device name: '%s'\r\n", name);

  result = sl_bt_gatt_server_write_attribute_value(gattdb_device_name,
                                                   0,
                                                   strlen(name),
                                                   (uint8_t *)name);
  if(result) {
    app_log("sl_bt_gatt_server_write_attribute_value() failed, code %lx\r\n", result);
  }

  // Show device name on the LCD
  lcd_print(name, SL_BTMESH_WSTK_LCD_ROW_NAME_CFG_VAL);
}

/**************************************************************************//**
 * Bluetooth stack event handler.
 *****************************************************************************/
void sl_bt_on_event(struct sl_bt_msg *evt)
{
  sl_status_t sc;
  switch (SL_BT_MSG_ID(evt->header)) {
    case sl_bt_evt_system_boot_id:
      // Factory reset the device if Button 0 or 1 is being pressed during reset
      if((sl_simple_button_get_state(&sl_button_btn0) == SL_SIMPLE_BUTTON_PRESSED) || (sl_simple_button_get_state(&sl_button_btn1) == SL_SIMPLE_BUTTON_PRESSED)) {
          factory_reset();
          break;
      }
      app_log("Node init\r\n");
      sc = sl_btmesh_node_init();
      switch (sc) {
        case 0x00: break;
        case 0x02: app_log("Node already initialized\r\n"); break;
        default: app_assert_status_f(sc, "Failed to init node\r\n");
      }
      break;

    // Xu ly nut nhan (tin hieu tu app_button_press_cb)
    // >>> [SUA] PB0: uptime, PB1: LED, giu PB0: MSSV, giu PB1: cam bien
    case sl_bt_evt_system_external_signal_id: {
      uint32_t sig = evt->data.evt_system_external_signal.extsignals;
      if (sig & EX_B0_PRESS) {
        app_log("B0 pressed: send uptime\r\n");
        send_uptime();
      }
      if (sig & EX_B1_PRESS) {
        app_log("B1 pressed: send LED state\r\n");
        send_led_state();
      }
      if (sig & EX_B0_LONG_PRESS) {
        app_log("B0 long pressed: send MSSV list\r\n");
        send_mssv();
      }
      if (sig & EX_B1_LONG_PRESS) {
        app_log("B1 long pressed: send sensor data\r\n");
        send_sensor();
    // <<< [HET SUA]
      }
      break;
    }

    default:
      break;
  }
}

/**************************************************************************//**
 * Bluetooth Mesh stack event handler.
 * This overrides the dummy weak implementation.
 *
 * @param[in] evt Event coming from the Bluetooth Mesh stack.
 *****************************************************************************/
void sl_btmesh_on_event(sl_btmesh_msg_t *evt)
{
  sl_status_t sc;
  switch (SL_BT_MSG_ID(evt->header)) {
    case sl_btmesh_evt_node_initialized_id:
      app_log("Node initialized ...\r\n");
      sc = sl_btmesh_vendor_model_init(my_model.elem_index,
                                       my_model.vendor_id,
                                       my_model.model_id,
                                       my_model.publish,
                                       my_model.opcodes_len,
                                       my_model.opcodes_data);
      app_assert_status_f(sc, "Failed to initialize vendor model\r\n");
      bd_addr address;
      uint8_t address_type;
      sc = sl_bt_system_get_identity_address(&address, &address_type);
      app_assert_status_f(sc, "Failed to get Bluetooth address\r\n");
      set_device_name(&address);

      if(evt->data.evt_node_initialized.provisioned) {
        app_log("Node already provisioned.\r\n");
        initialize_client_settings();
        lcd_print("Node ready", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
      } else {
        app_log("Node unprovisioned\r\n");
        // Start unprovisioned Beaconing using PB-ADV and PB-GATT Bearers (done automatically now)
        app_log("Send unprovisioned beacons.\r\n");
        lcd_print("Node unprovisioned", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
      }
      break;

    // -------------------------------
    // Provisioning Events
    case sl_btmesh_evt_node_provisioned_id:
      app_log("Provisioning done. Address: 0x%04x, IV Index: 0x%lx\r\n",
              evt->data.evt_node_provisioned.address,
              evt->data.evt_node_provisioned.iv_index);
      initialize_client_settings();
      lcd_print("Provisioning done.", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
      break;

    case sl_btmesh_evt_node_provisioning_failed_id:
      app_log("Provisioning failed. Result = 0x%04x\r\n",
              evt->data.evt_node_provisioning_failed.result);
      lcd_print("Provisioning failed", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
      break;

    case sl_btmesh_evt_node_provisioning_started_id:
      app_log("Provisioning started.\r\n");
      lcd_print("Provisioning...", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
      break;

    case sl_btmesh_evt_node_key_added_id:
      app_log("Got new %s key with index %x\r\n",
              evt->data.evt_node_key_added.type == 0 ? "Network" : "Application",
              evt->data.evt_node_key_added.index);
      break;

    case sl_btmesh_evt_node_config_set_id:
      app_log("Evt_node_config_set_id\r\n\t");
      break;

    case sl_btmesh_evt_node_model_config_changed_id:
      app_log("Model config changed, type: %d, elem_addr: %x, model_id: %x, vendor_id: %x\r\n",
              evt->data.evt_node_model_config_changed.node_config_state,
              evt->data.evt_node_model_config_changed.element_address,
              evt->data.evt_node_model_config_changed.model_id,
              evt->data.evt_node_model_config_changed.vendor_id);
      break;

    // -------------------------------
    // Default event handler.
    default:
      break;
  }
}

// >>> [SUA] chuyen nut nhan thanh tin hieu cho sl_bt_on_event
void app_button_press_cb(uint8_t button, uint8_t duration)
{
  switch (duration) {
    case APP_BUTTON_PRESS_DURATION_SHORT:
    case APP_BUTTON_PRESS_DURATION_MEDIUM:
      sl_bt_external_signal(button == BUTTON_PRESS_BUTTON_0 ? EX_B0_PRESS : EX_B1_PRESS);
      break;
    case APP_BUTTON_PRESS_DURATION_LONG:
      sl_bt_external_signal(button == BUTTON_PRESS_BUTTON_0 ? EX_B0_LONG_PRESS : EX_B1_LONG_PRESS);
      break;
    default:
      break;
  }
}
// <<< [HET SUA]

/// Reset
static void factory_reset(void)
{
  app_log("Factory reset\r\n");
  // >>> [SUA] factory reset: xoa NVM roi reboot (tranh loi assert khi node_reset)
  // Xoa toan bo NVM (khoa mang, dia chi...) roi khoi dong lai
  nvm3_eraseAll(nvm3_defaultHandle);
  sl_bt_system_reboot();
  // <<< [HET SUA]
}

/**************************************************************************//**
 * Initialize client settings for the node.
 * This function is called both for newly provisioned nodes and already provisioned nodes.
 *****************************************************************************/
static void initialize_client_settings(void)
{
  sl_status_t sc;
  
  app_log("Setting up client functionality...\r\n");
  
  // Enable relay functionality
  sc = sl_btmesh_test_set_relay(1, 0, 0);
  app_assert_status_f(sc, "Failed to set relay\r\n");
  app_log("Relay enabled\r\n");
  
  // Set network transmission state
  sc = sl_btmesh_test_set_nettx(2, 2);  // phat moi goi 3 lan cho chac  // [SUA] tu (0, 0)
  app_assert_status_f(sc, "Failed to set network tx state\r\n");
  app_log("Network tx state set\r\n");
  
  // If my_address is not set yet (for already provisioned nodes), get it
    if (my_address == 0) {
      uint16_t node_address;
      sc = sl_btmesh_node_get_element_address(my_model.elem_index, &node_address);
      if (sc == SL_STATUS_OK) {
        my_address = node_address;
        app_log("Got node address: 0x%04x\r\n", my_address);
      } else {
        app_log("Failed to get node address, error: 0x%lx\r\n", sc);
      }
    }


  app_log("Client initialization complete\r\n");
  // >>> [THEM] huong dan nut nhan tren LCD
  lcd_print("PB0: uptime PB1: LED", 3);
  lcd_print("Hold PB0: MSSV", 4);
  // <<< [HET THEM]
}
