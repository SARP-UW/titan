/* sf_imu.c -- imu file
 */
#include <stddef.h>

#include "fx.h"
#include "sf.h"
#include "sf_core.h"

#define STILL_ACCEL_TOL 500000LL       /* "sitting still": | |f| - g | under 0.5 m/s^2 */
#define STILL_GYRO_TOL 100000LL        /* ...and rotating slower than 0.1 rad/s (urad/s) */
#define IMU_DEAD_MIN 3                 /* a dead/alive flip needs at least this many samples too */
#define SENSOR_LIM 1000000000          /* the biggest accel (um/s^2) or gyro (urad/s) we'll take */

static int imu_watch(sf_t *sf, int64_t t_us)
{
    const int pad = sf_on_pad(sf);
    const int low = pad && sf->last_f_norm < SF_IMU_DEAD_UMS2;

    const int flip = sf->imu_dead ? (pad && !low) : low;
    if (!flip) {
        sf->imu_run_us = -1;
        sf->imu_run_n = 0;
        return !sf->imu_dead;
    }
    if (sf->imu_run_us < 0) {
        sf->imu_run_us = t_us;
    }
    if (sf->imu_run_n < IMU_DEAD_MIN) {
        sf->imu_run_n++;
    }
    const int held = t_us - sf->imu_run_us >= SF_IMU_DEAD_HOLD_US && sf->imu_run_n >= IMU_DEAD_MIN;
    if (!held) {
        return 0;
    }
    if (!sf->imu_dead) {
        (void)sf_imu_dead(sf, t_us);
        return 0;
    }

    sf->imu_dead = 0;
    sf->imu_run_us = -1;
    sf->imu_run_n = 0;
    sf->counts.imu_revived++;
    sf_stat_reset(&sf->pad_f_axial);
    sf_stat_reset(&sf->pad_f_norm);
    return 1;
}

static void pad_imu(sf_t *sf, int64_t f_axial, int64_t f_norm, int64_t w_norm)
{
    fx_err e = 0;
    const int calibrated = sf->pad_f_norm.n >= 10;
    if (calibrated) {
        const int64_t d = f_norm - sf_stat_mean(&e, &sf->pad_f_norm, 1);
        sf->still = e == 0 && d > -STILL_ACCEL_TOL && d < STILL_ACCEL_TOL && w_norm < STILL_GYRO_TOL;
    } else {
        sf->still = 1;
    }
    if (sf->still) {
        sf_stat_add(&sf->pad_f_axial, f_axial);
        sf_stat_add(&sf->pad_f_norm, f_norm);
        if (sf->started) {
            sf->vert.g_pad = sf_stat_mean(&e, &sf->pad_f_axial, 1);
        }
    }
}

/* |x| for a 3-vector of int32s. each one's checked under 1e9 first, so the
 * sum of squares is under 3e18 and fits */
static int64_t norm3(fx_err *e, const int32_t x[3])
{
    const int64_t a = x[0], b = x[1], c = x[2];
    return fx_sqrt(e, a * a + b * b + c * c);
}

static int in_range(const int32_t x[3])
{
    for (int i = 0; i < 3; i++) {
        if (x[i] <= -SENSOR_LIM || x[i] >= SENSOR_LIM) {
            return 0;
        }
    }
    return 1;
}

sf_status sf_imu(sf_t *sf, const sf_imu_sample *s)
{
    fx_err e = 0;
    SF_REQUIRE(sf != NULL && s != NULL, SF_ERR_ARG);
    if (s->t_us <= sf->t_imu_us) {
        sf->counts.out_of_order++;
        return SF_ERR_ARG;
    }
    SF_REQUIRE(in_range(s->accel) && in_range(s->gyro), SF_ERR_NUMERIC);
    if (sf->t_imu_us != INT64_MIN && s->t_us - sf->t_imu_us > sf->max_imu_gap_us) {
        sf->counts.imu_gaps++;
    }
    sf->t_imu_us = s->t_us;
    sf->counts.imu++;
    sf->last_f_axial = s->accel[0];
    sf->last_f_norm = norm3(&e, s->accel);
    const int64_t w_norm = norm3(&e, s->gyro);
    SF_REQUIRE(e == 0, SF_ERR_NUMERIC);

    if (!imu_watch(sf, s->t_us)) {
        return SF_OK; /* counted, but not used: dead, or looking like it */
    }
    const int pad = sf_on_pad(sf);
    if (pad) {
        pad_imu(sf, s->accel[0], sf->last_f_norm, w_norm);
    }
    const int was_running = sf->started;
    SF_TRY(sf_try_start(sf, s->t_us));
    if (!was_running) {
        return SF_OK; /* not started yet, or it just started at this sample's time */
    }
    sf_vert_mode mode = SF_VERT_DESCENT;
    if (sf->events.phase <= SF_PHASE_BOOST) {
        mode = SF_VERT_BOOST; /* includes the pad, where we really are vertical (almost) */
    } else if (sf->events.phase == SF_PHASE_COAST) {
        mode = SF_VERT_COAST;
    }

    if (fx_iabs(s->accel[0]) >= sf->clip || fx_iabs(s->accel[1]) >= sf->clip ||
        fx_iabs(s->accel[2]) >= sf->clip) {
        sf->counts.imu_clipped++;
        if (mode == SF_VERT_BOOST) {
            mode = SF_VERT_COAST;
        }
    }
    sf_status st = sf_vert_predict(&sf->vert, s->t_us, s->accel[0], mode);
    if (st == SF_OK && pad && sf->still) {
        st = sf_vert_zupt(&sf->vert);
    }
    if (st == SF_OK) {
        st = sf_run_events(sf, s->t_us);
    }
    if (st != SF_OK) {
        sf_note_fault(sf, s->t_us, st);
    }
    return st;
}

sf_status sf_imu_dead(sf_t *sf, int64_t t_us)
{
    SF_REQUIRE(sf != NULL, SF_ERR_ARG);
    if (!sf->imu_dead) {
        sf->imu_dead = 1;
        sf->still = 0;
        sf->imu_run_us = -1;
        sf->imu_run_n = 0;
        sf->counts.imu_dead_us = t_us;
        sf->counts.imu_deaths++;
    }
    return SF_OK;
}
