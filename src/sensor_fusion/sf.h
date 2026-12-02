/* sf.h -- this is the API
 *
 *   sf_config_default(&cfg);  ...fill in the vehicle sheet...
 *   sf_init(&sf, &cfg);
 *   sf_arm(&sf, t);                  when titan goes to armed
 *   sf_imu(&sf, &imu);               every IMU sample
 *   sf_baro(&sf, &baro);             every barometer sample
 *   sf_get_nav(&sf, &nav);           whenever you want the estimate
 *   sf_get_flight(&sf, &flight);     whenever you want the phase and events
 */
#ifndef SF_SF_H
#define SF_SF_H

#include <stdint.h>

#include "sf_events.h"
#include "sf_vert.h"

/* the vehicle sheet (vehicle.csv in the sensor fusion repo), in integer units */
typedef struct {
    int32_t pad_temp_mc;        /* air temperature at the pad, milli-degrees C (15 C = 15000) */
    int32_t liftoff_accel_mg;   /* net upward accel off the rail, milli-g (4 g = 4000) */
    int32_t burn_time_ms;       /* nominal burn time, ms */
    int32_t max_tilt_mdeg;      /* worst angle off vertical on the way up, millidegrees */
    int32_t imu_rate_mhz;       /* IMU sample rate, milli-Hz (10 Hz = 10000) */
    int32_t accel_noise;        /* accel noise in flight, um/s^2/sqrt(Hz) */
    int32_t accel_range_mg;     /* accel full-scale range, milli-g (32 g = 32000) */
    int32_t accel_bias_rw;      /* how fast the accel bias drifts, um/s^2/sqrt(s) */
    int32_t baro_rate_mhz;      /* baro sample rate, milli-Hz */
    int32_t baro_noise_mpa;     /* baro noise, milli-pascals rms */
    int32_t baro_lag_us;        /* how far behind the baro reads, us */
} sf_config;

typedef struct {
    int64_t t_us;
    int32_t gyro[3];            /* urad/s, body frame (limit +-1e9) */
    int32_t accel[3];           /* specific force, um/s^2, body frame (limit +-1e9, about 100 g) */
} sf_imu_sample;

typedef struct {
    int64_t t_us;
    int32_t pressure_pa;        /* Pa, what the MS5611 math gives */
} sf_baro_sample;

/* a running mean for the pad calibration, so just a sum and a count */
typedef struct {
    int32_t n;
    int64_t sum;
} sf_stat;

typedef struct {
    int32_t imu;
    int32_t baro_accepted;
    int32_t baro_rejected;
    int32_t baro_locked;        /* skipped cuz of the Mach lockout */
    int32_t imu_clipped;        /* accel samples at the end of its range */
    int32_t out_of_order;
    int32_t imu_gaps;
    int32_t faults;             /* any other step that returned an error */
    int64_t last_fault_us;      /* when the latest fault happened */
    int32_t last_fault;         /* and its sf_status */
    /* times the filter figured it was the one that's wrong and let the baro
     * back in (the gate lockout way out, see GATE_REOPEN_US in sf_baro.c) */
    int32_t gate_reopened;
    int64_t imu_dead_us;        /* when the IMU last got called dead, -1 if it never did */
    int32_t imu_deaths;         /* times it got called dead */
    int32_t imu_revived;        /* ...and times it came back */
} sf_counts;

#define SF_RING_N 5

// checking dead imu on the pad, but it can turn back on if it starts giving "realistic" data. 
// tested this with airbrakes test data, their sensor died but then worked again
#define SF_IMU_DEAD_UMS2 4903325LL     /* half a g, um/s^2 */
#define SF_IMU_DEAD_HOLD_US 1000000LL

typedef struct {
    sf_config cfg;
    /* worked out from cfg in sf_init */
    sf_vert_config vert_cfg;
    int64_t pad_temp_mk;        /* pad air temperature, millikelvin */
    int32_t min_pad_imu;
    int32_t min_pad_baro;
    int64_t max_imu_gap_us;
    int64_t clip;               /* a reading this big means the accel clipped, um/s^2 */
    /* running state */
    sf_events events;
    sf_vert vert;
    int started;                /* vertical filter's running */
    int still;                  /* last IMU sample looked still */
    int64_t t_imu_us;
    sf_stat pad_f_axial;       /* um/s^2 */
    sf_stat pad_f_norm;        /* um/s^2 */
    sf_stat pad_pressure;      /* Pa */
    int64_t baro_ring[SF_RING_N]; /* the last few baro heights, um */
    int baro_idx;
    int baro_fill;
    int baro_clean;             /* baro samples in a row outside the lockout */
    int baro_locked;            /* Mach lockout's on right now */
    int64_t last_f_axial;
    int64_t last_f_norm;
    int64_t reject_since_us;    /* first baro reading in the current run of gate rejections, or -1 */
    int32_t reject_n;           /* ...and how many are in the run */
    int imu_dead;               /* the IMU's dead right now, so the baro drives everything */
    int64_t imu_run_us;         /* start of the run that could flip imu_dead, or -1 */
    int32_t imu_run_n;          /* ...and how many samples are in it */
    sf_counts counts;
} sf_t;

/* essentially the two "libraries" though are both in /sensor_fusion
 *
 *   sf_nav     sensor fusion: where we are and how fast we're going, plus how
 *              sure the filter is about it
 *   sf_flight  flight state: which phase we're in and when each event
 *              happened
 *
 * sf_output is everything at once, in the fine units, for logging and replay. */
typedef struct {
    int64_t t_us;
    int valid;                  /* 0 until the pad calibration finishes */
    int32_t h_mm, sigma_h_mm;   /* height above the pad, give or take (mm) */
    int32_t v_mms, sigma_v_mms; /* vertical velocity, give or take (mm/s) */
    int32_t a_mms2;             /* vertical acceleration (mm/s^2) */
    int32_t p_descending_ppm;   /* 0 to 1000000 (so 0 to 1 in ppm), the filter's confidence right now */
    int baro_ok;                /* baro's trusted right now (0 near Mach 1) */
    int imu_ok;                 /* 0 while the IMU's dead, so everything above is baro only */
} sf_nav;

typedef struct {
    int64_t t_us;
    sf_phase phase;            /* safe / armed / boost / coast / descent / landed */
    int descending;             /* just a boolean (apogee confirmation is 2 of 3 votes, as height
                                 * was not always reliable in monte carlo testing) */
    int32_t p_descending_ppm;   /* 0 to 1000000 (so 0 to 1 in ppm), the filter's confidence right now */
    unsigned apogee_votes;      /* this is for looking back later: which votes agreed
                                 * (filter, baro, timer), as SF_APO_VOTE_* bits */
    sf_event events[SF_EV_COUNT]; /* launch, burnout, apogee, landing: when each happened */
} sf_flight;

typedef struct {
    int64_t t_us;
    sf_phase phase;
    int valid;
    int64_t h_um, v_ums, bias_ums2, a_ums2;
    int64_t sigma_h_um, sigma_v_ums;
    int32_t p_descending_ppm;
    int64_t baro_h_um;          /* smoothed raw baro height */
    int baro_ok;
    int64_t last_nis_milli;     /* latest baro NIS x1000 */
    sf_event events[SF_EV_COUNT];
    sf_counts counts;
} sf_output;

void sf_config_default(sf_config *cfg);
sf_status sf_init(sf_t *sf, const sf_config *cfg);
sf_status sf_arm(sf_t *sf, int64_t t_us);
sf_status sf_imu(sf_t *sf, const sf_imu_sample *s);
sf_status sf_baro(sf_t *sf, const sf_baro_sample *s);

sf_status sf_imu_dead(sf_t *sf, int64_t t_us);
sf_status sf_get_nav(const sf_t *sf, sf_nav *out);
sf_status sf_get_flight(const sf_t *sf, sf_flight *out);
/* 1 while we're still on the pad (safe or armed) */
int sf_on_pad(const sf_t *sf);

/* logging and laptop stuff. these live in sf_log.c, so if titan never calls
 * them they don't take up any flash */
sf_status sf_get(const sf_t *sf, sf_output *out);
const char *sf_phase_name(sf_phase p);
const char *sf_event_name(sf_event_id id);

#endif
