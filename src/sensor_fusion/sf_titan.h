/* sf_titan.h -- titan -> integer lib connection
 *
 * titan reads every sensor once per loop and gets raw structs back: IMU
 * counts straight off the chip, and baro pressure in Pa. 
 * converts to lib units to read better
 */
#ifndef SF_SF_TITAN_H
#define SF_SF_TITAN_H

#include <stdint.h>

#include "sf.h"

#define SF_TITAN_N_IMU 2
#define SF_TITAN_N_BARO 2

/* one IMU read, the way titan's struct imu_result has it */
typedef struct {
    int16_t accel[3];       /* raw counts, in the chip's own axes */
    int16_t gyro[3];
    int ok;                 /* titan's read worked */
} sf_titan_imu_raw;

/* one baro read, the way titan's barometer_result_t has it */
typedef struct {
    /* Pa (0.01 mbar). this assumes titan's baro driver gets fixed to give Pa,
     * right now it gives whole mbar (see P_MBAR_MAX in sf_titan.c) */
    uint32_t pressure_pa;
    int ok;
} sf_titan_baro_raw;

typedef struct {
    sf_config sf;          /* the vehicle sheet */
    int32_t accel_fs_g;     /* the accel range imu.c sets: 4, 8, 16 or 32 g */
    int32_t gyro_fs_mdps;   /* the gyro range imu.c sets, in thousandths of a deg/s:
                             * 31250, 62500, 125000, 250000, 500000, 1000000, 2000000 or 4000000 */
    int8_t axes[SF_TITAN_N_IMU][3];
    int32_t cpu_mhz;        /* what the cycle counter counts at. titan runs the core at 480 MHz */
} sf_titan_config;

typedef struct {
    int32_t steps;
    int32_t step_errors;            /* steps where the library returned an error */
    int32_t no_imu;                 /* steps with no usable IMU at all */
    int32_t no_baro;                /* steps with no usable baro at all */
    int32_t imu_used[SF_TITAN_N_IMU];
    int32_t imu_read_errors[SF_TITAN_N_IMU];
    int32_t imu_impossible[SF_TITAN_N_IMU]; /* skipped: under half a g on the pad */
    int32_t baro_used[SF_TITAN_N_BARO];
    int32_t baro_read_errors[SF_TITAN_N_BARO];
    int32_t baro_mbar[SF_TITAN_N_BARO]; /* looked like mbar, aka the driver isn't fixed yet */
    int32_t baro_out_of_range[SF_TITAN_N_BARO];
} sf_titan_counts;

typedef struct {
    sf_t sf;
    sf_titan_config cfg;
    int ready;              /* init worked. nothing runs until it has */
    uint32_t last_cycles;   /* the counter at the last call */
    int64_t cycles;         /* cycles since boot (64 bits, so it never wraps) */
    int64_t last_imu_us;    /* the last time any IMU sample went in, or -1 */
    sf_titan_counts counts;
} sf_titan_t;

/* the defaults: the vehicle sheet's placeholders and titan's loop rate. the
 * IMU range and orientation start at 0 (not filled in) */
void sf_titan_config_default(sf_titan_config *cfg);

sf_status sf_titan_init(sf_titan_t *t, const sf_titan_config *cfg, uint32_t cycles);
sf_status sf_titan_arm_at(sf_titan_t *t, uint32_t cycles);

sf_status sf_titan_step_at(sf_titan_t *t, uint32_t cycles,
                            const sf_titan_imu_raw imu[SF_TITAN_N_IMU],
                            const sf_titan_baro_raw baro[SF_TITAN_N_BARO]);

/* IMU i's raw counts in the rocket's axes: accel in um/s^2, gyro in urad/s */
sf_status sf_titan_convert(const sf_titan_t *t, int i, const sf_titan_imu_raw *r, int64_t acc[3],
                            int64_t gyr[3]);

int64_t sf_titan_time_us(const sf_titan_t *t);

sf_status sf_titan_boot(void);
sf_status sf_titan_arm(void);
sf_status sf_titan_step_raw(const sf_titan_imu_raw imu[SF_TITAN_N_IMU],
                             const sf_titan_baro_raw baro[SF_TITAN_N_BARO]);
sf_status sf_titan_get_nav(sf_nav *out);
sf_status sf_titan_get_flight(sf_flight *out);
const sf_titan_t *sf_titan_state(void);

#if !defined(__arm__)
/* the laptop doesn't have a cycle counter, so the tests fake it */
extern uint32_t sf_titan_fake_cycles;
#endif

#endif
