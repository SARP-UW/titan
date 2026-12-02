/* sf_titan_glue.h -- basically interfacing between sf and titan
 *
 * it takes titan's own sensor structs exactly how fire_state.c has them, so
 * each call site is one line:
 *
 *   sf_titan_boot();                       once at power up
 *   sf_titan_arm();                        when titan goes to ARMED
 *   sf_titan_step(&imu_result1, ...);      once a loop, after the sensor reads
 *   sf_titan_get_nav(&nav);                whenever titan wants the answers
 *   sf_titan_get_flight(&flight);
 *
 * it needs titan's device headers, so it only ever gets compiled inside
 * titan
 * 
 * this makes sure errors just log within sf instead of breaking titan
 */
#ifndef SF_SF_TITAN_GLUE_H
#define SF_SF_TITAN_GLUE_H

#include <stdbool.h>
#include <stddef.h>

#include "devices/barometer.h"
#include "devices/imu.h"
#include "sf_titan.h"

static inline sf_titan_imu_raw sf_titan_imu_from(const struct imu_result *r, bool ok)
{
    sf_titan_imu_raw x = {{0, 0, 0}, {0, 0, 0}, 0};
    if (r != NULL && ok) {
        x.accel[0] = r->accel_x;
        x.accel[1] = r->accel_y;
        x.accel[2] = r->accel_z;
        x.gyro[0] = r->gyro_x;
        x.gyro[1] = r->gyro_y;
        x.gyro[2] = r->gyro_z;
        x.ok = 1;
    }
    return x;
}

static inline sf_titan_baro_raw sf_titan_baro_from(const barometer_result_t *r, bool ok)
{
    sf_titan_baro_raw x = {0u, 0};
    if (r != NULL && ok) {
        x.pressure_pa = r->pressure;
        x.ok = 1;
    }
    return x;
}

/* the _ok flags mean "this read worked", so !sensor_status.imu1_error and so on */
static inline sf_status sf_titan_step(const struct imu_result *imu1, bool imu1_ok,
                                       const struct imu_result *imu2, bool imu2_ok,
                                       const barometer_result_t *baro1, bool baro1_ok,
                                       const barometer_result_t *baro2, bool baro2_ok)
{
    const sf_titan_imu_raw imu[SF_TITAN_N_IMU] = {sf_titan_imu_from(imu1, imu1_ok),
                                                    sf_titan_imu_from(imu2, imu2_ok)};
    const sf_titan_baro_raw baro[SF_TITAN_N_BARO] = {sf_titan_baro_from(baro1, baro1_ok),
                                                       sf_titan_baro_from(baro2, baro2_ok)};
    return sf_titan_step_raw(imu, baro);
}

#endif
