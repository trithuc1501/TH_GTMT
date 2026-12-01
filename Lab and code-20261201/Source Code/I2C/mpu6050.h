#ifndef LAB2_MPU6050_H
#define LAB2_MPU6050_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
  float x_gyro;
  float y_gyro;
  float z_gyro;
} mpu6050_gyro_t;


/*This is the struct to measure temperature*/
typedef struct {
    int16_t raw;
    float celsius;
} mpu6050_temperature_t;


typedef struct {
    float x_accel;
    float y_accel;
    float z_accel;
} mpu6050_accel_t;


/* Based on the student ID of the student programming this device:
 * - Even student ID: connect AD0 to GND (LOW level).
 * - Odd student ID: connect AD0 to 3.3 V (HIGH level).
 * Refer to the MPU6050 datasheet to determine MPU6050_I2C_ADDRESS.
 */

#define MPU6050_I2C_ADDRESS  /* TODO: Find the I2C device address */

bool mpu6050_init(void);
bool mpu6050_read_gyro(mpu6050_gyro_t *gyro);

/*This is the function to measure temperature*/
bool mpu6050_read_temperature(mpu6050_temperature_t *temp);

/*This is the function to measure accelerometer*/
bool mpu6050_read_accel(mpu6050_accel_t *accel);

#endif
