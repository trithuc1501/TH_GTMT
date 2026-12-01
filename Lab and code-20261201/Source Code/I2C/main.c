/***************************************************************************//**
 * @file main.c
 * @brief MPU6050 tilt angles and temperature over USART0.
 *******************************************************************************
 * Copyright 2020 Silicon Laboratories Inc. www.silabs.com
 * Original project subject to Silicon Labs Master Software License Agreement.
 ******************************************************************************/
#include "sl_component_catalog.h"
#include "sl_system_init.h"
#include "app.h"

#if defined(SL_CATALOG_POWER_MANAGER_PRESENT)
#include "sl_power_manager.h"
#endif
#if defined(SL_CATALOG_KERNEL_PRESENT)
#include "sl_system_kernel.h"
#else
#include "sl_system_process_action.h"
#endif

#include "em_chip.h"
#include "em_cmu.h"
#include "em_gpio.h"
#include "em_usart.h"
#include "i2c.h"
#include "mpu6050.h"
#include "sl_sleeptimer.h"
#include <stdint.h>
#include <stdbool.h>
#include <math.h>

#define BSP_TXPORT      gpioPortA
#define BSP_RXPORT      gpioPortA
#define BSP_TXPIN       5
#define BSP_RXPIN       6
#define BSP_ENABLE_PORT gpioPortD
#define BSP_ENABLE_PIN  4

void initGPIO(void)
{
    GPIO_PinModeSet(BSP_TXPORT, BSP_TXPIN, gpioModePushPull, 1);
    GPIO_PinModeSet(BSP_RXPORT, BSP_RXPIN, gpioModeInput, 0);
    // Enable virtual COM port via board controller.
    GPIO_PinModeSet(BSP_ENABLE_PORT, BSP_ENABLE_PIN, gpioModePushPull, 1);
}

void initUSART0(void)
{
    USART_InitAsync_TypeDef init = USART_INITASYNC_DEFAULT;
    init.baudrate = 115200;
    init.hwFlowControl = usartHwFlowControlNone;

    GPIO->USARTROUTE[0].TXROUTE =
        (BSP_TXPORT << _GPIO_USART_TXROUTE_PORT_SHIFT) |
        (BSP_TXPIN << _GPIO_USART_TXROUTE_PIN_SHIFT);
    GPIO->USARTROUTE[0].RXROUTE =
        (BSP_RXPORT << _GPIO_USART_RXROUTE_PORT_SHIFT) |
        (BSP_RXPIN << _GPIO_USART_RXROUTE_PIN_SHIFT);
    GPIO->USARTROUTE[0].ROUTEEN =
        GPIO_USART_ROUTEEN_RXPEN | GPIO_USART_ROUTEEN_TXPEN;

    USART_InitAsync(USART0, &init);
}

static void uartSendString(const char *text)
{
    while (*text != '\0') {
        USART_Tx(USART0, (uint8_t)*text++);
    }
}

static void uartSendUnsigned(uint32_t value, uint8_t minimum_digits)
{
    char digits[10];
    uint8_t count = 0;

    do {
        digits[count++] = (char)('0' + (value % 10u));
        value /= 10u;
    } while ((value != 0u) || (count < minimum_digits));

    while (count > 0u) {
        USART_Tx(USART0, (uint8_t)digits[--count]);
    }
}

// Print a signed value stored in units of 0.01 (e.g. 1234 -> 12.34).
static void uartSendCentiValue(const char *label, int32_t centi_value,
                               const char *unit)
{
    uint32_t magnitude;
    uartSendString(label);
    if (centi_value < 0) {
        USART_Tx(USART0, '-');
        magnitude = (uint32_t)(-(int64_t)centi_value);
    } else {
        magnitude = (uint32_t)centi_value;
    }
    uartSendUnsigned(magnitude / 100u, 1u);
    USART_Tx(USART0, '.');
    uartSendUnsigned(magnitude % 100u, 2u);
    uartSendString(unit);
    uartSendString("\r\n");
}

static bool readTiltAngles(int32_t *angle_x_cdeg, int32_t *angle_y_cdeg)
{
    uint8_t data[6];
    int16_t accel_x, accel_y, accel_z;
    float angle_x, angle_y;
    const float rad_to_deg = 57.2957795f;

    if (angle_x_cdeg == NULL || angle_y_cdeg == NULL) {
        return false;
    }
    if (i2c_read_registers(MPU6050_I2C_ADDRESS, 0x3Bu,
                           data, sizeof(data)) != i2cTransferDone) {
        return false;
    }

    accel_x = (int16_t)(((uint16_t)data[0] << 8) | data[1]);
    accel_y = (int16_t)(((uint16_t)data[2] << 8) | data[3]);
    accel_z = (int16_t)(((uint16_t)data[4] << 8) | data[5]);

    // Tilt angles derived from accelerometer readings.
    angle_x = atan2f((float)accel_y,
                     sqrtf(((float)accel_x * (float)accel_x) +
                           ((float)accel_z * (float)accel_z))) * rad_to_deg;
    angle_y = atan2f(-(float)accel_x,
                     sqrtf(((float)accel_y * (float)accel_y) +
                           ((float)accel_z * (float)accel_z))) * rad_to_deg;

    *angle_x_cdeg = (int32_t)(angle_x * 100.0f);
    *angle_y_cdeg = (int32_t)(angle_y * 100.0f);
    return true;
}

static void uartSendTilt(int32_t angle_x_cdeg, int32_t angle_y_cdeg)
{
    uartSendCentiValue("AngleX: ", angle_x_cdeg, " degree");
    uartSendCentiValue("AngleY: ", angle_y_cdeg, " degree");
}

static void uartSendTemperature(const mpu6050_temperature_t *temperature)
{
    float celsius;
    int32_t centi_celsius;

    if (temperature == NULL) {
        return;
    }
    celsius = temperature->celsius;

    // Round to the nearest 0.01 C, preserving the sign.
    centi_celsius = (int32_t)(celsius * 100.0f);
    uartSendCentiValue("Temperature: ", centi_celsius, " C");
}

static void uartSendAccel(const mpu6050_accel_t *accel)
{
    if (accel == NULL) {
        return;
    }

    uartSendCentiValue("AccelX: ",
        (int32_t)(accel->x_accel * 100.0f), " g");

    uartSendCentiValue("AccelY: ",
        (int32_t)(accel->y_accel * 100.0f), " g");

    uartSendCentiValue("AccelZ: ",
        (int32_t)(accel->z_accel * 100.0f), " g");
}

int main(void)
{
    sl_system_init();
    app_init();

#if defined(SL_CATALOG_KERNEL_PRESENT)
    sl_system_kernel_start();
#else
    bool sensor_ready;
    int32_t angle_x_cdeg = 0;
    int32_t angle_y_cdeg = 0;
    mpu6050_temperature_t temperature = {0};
    mpu6050_accel_t accel = {0};
    uint32_t last_read_tick;
    const uint32_t read_period_ticks = sl_sleeptimer_ms_to_tick(1000u);

    initGPIO();
    initUSART0();
    uartSendString("UART Ready\r\n");

    uartSendString("Initializing MPU6050 at 0x68...\r\n");
    sensor_ready = mpu6050_init();
    if (sensor_ready) {
        uartSendString("MPU6050 Ready\r\n\r\n");
    } else {
        uartSendString("MPU6050 initialization failed - check address/wiring\r\n");
    }

    last_read_tick = sl_sleeptimer_get_tick_count();
    while (1) {
        sl_system_process_action();
        app_process_action();

        uint32_t now = sl_sleeptimer_get_tick_count();
        if ((uint32_t)(now - last_read_tick) >= read_period_ticks) {
            last_read_tick = now;
            if (sensor_ready) {
                // Read TiltAngles
                if (readTiltAngles(&angle_x_cdeg, &angle_y_cdeg)) {
                    uartSendTilt(angle_x_cdeg, angle_y_cdeg);
                    uartSendString("\r\n");
                } else {
                    uartSendString("MPU6050 TiltAngles read failed\r\n");
                }
                // Read Temperature
                if (mpu6050_read_temperature(&temperature)) {
                    uartSendTemperature(&temperature);
                    uartSendString("\r\n");
                } else {
                    uartSendString("MPU6050 temperature read failed\r\n");
                }

                // Read Accelerometer X, Y, Z
                if (mpu6050_read_accel(&accel)) {
                    uartSendAccel(&accel);
                    uartSendString("\r\n");
                } else {
                    uartSendString("MPU6050 accelerometer read failed\r\n");
                }
            } else {
                uartSendString("MPU6050 unavailable\r\n");
            }
        }

#if defined(SL_CATALOG_POWER_MANAGER_PRESENT)
        sl_power_manager_sleep();
#endif
    }
#endif
}
