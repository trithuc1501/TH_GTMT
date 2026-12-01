
#include "mpu6050.h"

#include "i2c.h"
#include "sl_sleeptimer.h"


#define MPU6050_REG_SMPLRT_DIV     /* TODO: Register address */
#define MPU6050_REG_CONFIG         /* TODO: Register address */
#define MPU6050_REG_GYRO_CONFIG    /* TODO: Register address */
#define MPU6050_REG_ACCEL_CONFIG   /* TODO: Register address */

#define MPU6050_REG_PWR_MGMT_1     /* TODO: Register address */
#define MPU6050_REG_WHO_AM_I       /* TODO: Register address */
#define MPU6050_WHO_AM_I_VALUE     /* TODO: Device ID */

// Register for Gyroscope Measurements
#define MPU6050_REG_GYRO_XOUT_H    /* TODO: Register address */

// Register for Temperature Measurements
#define MPU6050_REG_TEMP_OUT_H     /* TODO: Register address */

// Register for Accelerometer Measurements
#define MPU6050_REG_ACCEL_XOUT_H   /* TODO: Register address */

/* Parameter for Gyroscope sensitivity */
#define MPU6050_GYRO_SENSITIVITY   /* TODO: Sensitivity value */

/* Parameter for Accelerometer sensitivity */
#define MPU6050_ACCEL_SENSITIVITY  /* TODO: Sensitivity value */


/* Write data into MPU-6050 register */
static bool write_register(uint8_t reg, uint8_t value)
{
    return i2c_write_register(
        MPU6050_I2C_ADDRESS, reg, value
    ) == i2cTransferDone;
}

/* MPU-6050 Initialization */
bool mpu6050_init(void)
{
    uint8_t who_am_i = 0;

    // STEP 1: Read Device ID
    i2c_read_registers(MPU6050_I2C_ADDRESS,MPU6050_REG_WHO_AM_I, &who_am_i, 1);

    // STEP 2: Reset MPU-6050
    // TODO: MPU6050_REG_PWR_MGMT_1
    write_register(MPU6050_REG_PWR_MGMT_1, TODO: Reset value);
    sl_sleeptimer_delay_millisecond(100);

    // STEP 3: Wake up and select Internal Clock
    // TODO: MPU6050_REG_PWR_MGMT_1
    sl_sleeptimer_delay_millisecond(100);

    // STEP 4: Configure Digital Low-Pass Filter
    // TODO: MPU6050_REG_CONFIG

    // STEP 5: Configure Sample Rate 
    // TODO: MPU6050_REG_SMPLRT_DIV

    // STEP 6: Configure Gyroscope
    // TODO: MPU6050_REG_GYRO_CONFIG

    // STEP 7: Configure Accelerometer 
    // TODO: MPU6050_REG_ACCEL_CONFIG

    sl_sleeptimer_delay_millisecond(10);
    return true;
}



/* Read Gyroscope X, Y, Z and convert to dps */
bool mpu6050_read_gyro(mpu6050_gyro_t *gyro)
{
    uint8_t data[/* TODO */];

    int16_t raw_x;
    int16_t raw_y;
    int16_t raw_z;

    if (gyro == NULL ||
        i2c_read_registers(
            MPU6050_I2C_ADDRESS,
            MPU6050_REG_GYRO_XOUT_H,
            data,
            sizeof(data)
        ) != i2cTransferDone) {
        return false;
    }

    // Combine MSB and LSB
    raw_x = /* TODO */;
    raw_y = /* TODO */;
    raw_z = /* TODO */;

    // Convert raw data to angular velocity
    gyro->x_gyro = /* TODO */;
    gyro->y_gyro = /* TODO */;
    gyro->z_gyro = /* TODO */;

    return true;
}




/* Read Temperature and convert to Celsius */
bool mpu6050_read_temperature(mpu6050_temperature_t *temp)
{
    uint8_t data[/* TODO */];

    if (temp == NULL ||
        i2c_read_registers(
            MPU6050_I2C_ADDRESS,
            MPU6050_REG_TEMP_OUT_H,
            data,
            sizeof(data)
        ) != i2cTransferDone) {
        return false;
    }

    // Combine MSB and LSB
    temp->raw = /* TODO */;

    // Convert raw data to Celsius
    temp->celsius = /* TODO */;

    return true;
}


/* Read Accelerometer X, Y, Z and convert to g */
bool mpu6050_read_accel(mpu6050_accel_t *accel)
{
    uint8_t data[/* TODO */];

    int16_t raw_x;
    int16_t raw_y;
    int16_t raw_z;

    if (accel == NULL ||
        i2c_read_registers(
            MPU6050_I2C_ADDRESS,
            MPU6050_REG_ACCEL_XOUT_H,
            data,
            sizeof(data)
        ) != i2cTransferDone) {
        return false;
    }

    // Combine MSB and LSB
    raw_x = /* TODO */;
    raw_y = /* TODO */;
    raw_z = /* TODO */;

    // Convert raw data to acceleration in g
    accel->x_accel = /* TODO */;
    accel->y_accel = /* TODO */;
    accel->z_accel = /* TODO */;

    return true;
}

