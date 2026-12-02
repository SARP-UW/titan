/* sf.c -- setting it up, the stuff the other sf_*.c files share, and the
 * stuff titan reads. the IMU side is in sf_imu.c and the baro side is in
 * sf_baro.c.
 */
#include "sf.h"

#include <stddef.h>

#include "fx.h"
#include "sf_core.h"

/* standard constants. shouldn't need changing unless we are trying to min-max accuracy later */
#define ZERO_C_MK 273150               /* 0 C in millikelvin */
#define PAD_IMU_MS 1000                /* how much still data we need before the filter starts */
#define PAD_BARO_MS 500
#define GAP_PERIODS 20                 /* an IMU gap this many samples long counts as a fault */
#define STAT_N_MAX 1000000000          /* stop adding to a pad mean after this many samples */

void sf_config_default(sf_config *cfg)
{
    if (cfg == NULL) {
        return;
    }
    /* placeholders rn, need vehicle sheet for this... */
    cfg->pad_temp_mc = 15000;
    cfg->liftoff_accel_mg = 4000;
    cfg->burn_time_ms = 15000;
    cfg->max_tilt_mdeg = 15000;
    cfg->imu_rate_mhz = 400000;
    cfg->accel_noise = 50000;
    cfg->accel_range_mg = 16000;
    cfg->accel_bias_rw = 1000;
    cfg->baro_rate_mhz = 50000;
    cfg->baro_noise_mpa = 2500;
    cfg->baro_lag_us = 0;
}

/* ceil(a / b) for positive a and b, without the / operator */
static int64_t ceil_div(fx_err *e, int64_t a, int64_t b)
{
    int64_t q = fx_div(e, a, b);
    if (fx_mul(e, q, b) < a) {
        q++;
    }
    return q;
}

/* work out every internal setting from the vehicle sheet */
static sf_status derive(sf_t *sf, const sf_config *c)
{
    fx_err e = 0;
    sf_ev_config ev;
    SF_REQUIRE(c->pad_temp_mc > -60000 && c->pad_temp_mc < 60000, SF_ERR_ARG);
    SF_REQUIRE(c->liftoff_accel_mg > 200 && c->liftoff_accel_mg < 100000, SF_ERR_ARG);
    SF_REQUIRE(c->burn_time_ms > 0 && c->burn_time_ms < 1000000, SF_ERR_ARG);
    SF_REQUIRE(c->max_tilt_mdeg >= 0 && c->max_tilt_mdeg < 80000, SF_ERR_ARG);
    SF_REQUIRE(c->imu_rate_mhz >= 1000 && c->imu_rate_mhz <= 100000000, SF_ERR_ARG);
    SF_REQUIRE(c->baro_rate_mhz >= 1000 && c->baro_rate_mhz <= 100000000, SF_ERR_ARG);
    SF_REQUIRE(c->accel_noise > 0 && c->accel_noise < 100000000, SF_ERR_ARG);
    SF_REQUIRE(c->accel_bias_rw >= 0 && c->accel_bias_rw < 10000000, SF_ERR_ARG);
    SF_REQUIRE(c->baro_noise_mpa > 0 && c->baro_noise_mpa < 10000000, SF_ERR_ARG);
    SF_REQUIRE(c->accel_range_mg > 1000 && c->accel_range_mg < 100000, SF_ERR_ARG);
    SF_REQUIRE(c->baro_lag_us >= 0 && c->baro_lag_us < 1000000, SF_ERR_ARG);
    sf->cfg = *c;
    sf->pad_temp_mk = (int64_t)c->pad_temp_mc + ZERO_C_MK;
    sf->vert_cfg.accel_noise = c->accel_noise;
    sf->vert_cfg.accel_bias_rw = c->accel_bias_rw;
    sf->vert_cfg.tilt_frac_q30 = fx_one_minus_cos_mdeg(&e, c->max_tilt_mdeg);
    /* with a dead IMU, velocity could be changing by anything up to what the
     * accel could have read, so that's the noise */
    sf->vert_cfg.noaccel_noise = fx_md(&e, c->accel_range_mg, FX_G0_UMS2, 1000);
    sf->min_pad_imu = (int32_t)ceil_div(&e, (int64_t)PAD_IMU_MS * c->imu_rate_mhz, 1000000);
    sf->min_pad_baro = (int32_t)ceil_div(&e, (int64_t)PAD_BARO_MS * c->baro_rate_mhz, 1000000);
    sf->max_imu_gap_us = fx_div(&e, GAP_PERIODS * FX_US_PER_S * 1000, c->imu_rate_mhz);
    /* 98% of full scale */
    sf->clip = fx_md(&e, c->accel_range_mg, FX_G0_UMS2 * 98, 100000);
    sf_ev_config_default(&ev);
    ev.launch_accel = fx_md(&e, c->liftoff_accel_mg, FX_G0_UMS2, 2000); /* half the liftoff accel */
    ev.max_boost_us = (int64_t)c->burn_time_ms * 1500;                 /* burn time plus some margin */
    SF_REQUIRE(e == 0, SF_ERR_ARG);
    return sf_events_init(&sf->events, &ev);
}

void sf_stat_reset(sf_stat *s)
{
    s->n = 0;
    s->sum = 0;
}

void sf_stat_add(sf_stat *s, int64_t x)
{
    /* x is 1e9 max and n is 1e9 max, so the sum stays under 1e18 */
    if (s->n < STAT_N_MAX) {
        s->n++;
        s->sum += x;
    }
}

int64_t sf_stat_mean(fx_err *e, const sf_stat *s, int64_t scale)
{
    return (s->n > 0) ? fx_md(e, s->sum, scale, s->n) : 0;
}

sf_status sf_init(sf_t *sf, const sf_config *cfg)
{
    SF_REQUIRE(sf != NULL && cfg != NULL, SF_ERR_ARG);
    SF_TRY(derive(sf, cfg));
    sf->started = 0;
    sf->still = 0;
    sf->t_imu_us = INT64_MIN;
    sf_stat_reset(&sf->pad_f_axial);
    sf_stat_reset(&sf->pad_f_norm);
    sf_stat_reset(&sf->pad_pressure);
    for (int i = 0; i < SF_RING_N; i++) {
        sf->baro_ring[i] = 0;
    }
    sf->baro_idx = 0;
    sf->baro_fill = 0;
    sf->baro_clean = 0;
    sf->baro_locked = 0;
    sf->last_f_axial = 0;
    sf->last_f_norm = 0;
    sf->reject_since_us = -1;
    sf->reject_n = 0;
    sf->imu_dead = 0;
    sf->imu_run_us = -1;
    sf->imu_run_n = 0;
    sf->counts = (sf_counts){0, 0, 0, 0, 0, 0, 0, 0, -1, SF_OK, 0, -1, 0, 0};
    return SF_OK;
}

sf_status sf_arm(sf_t *sf, int64_t t_us)
{
    SF_REQUIRE(sf != NULL, SF_ERR_ARG);
    return sf_events_arm(&sf->events, t_us);
}

int sf_on_pad(const sf_t *sf)
{
    return sf->events.phase == SF_PHASE_SAFE || sf->events.phase == SF_PHASE_ARMED;
}

int64_t sf_baro_smoothed(const sf_t *sf)
{
    fx_err e = 0;
    int64_t s = 0;
    for (int i = 0; i < sf->baro_fill; i++) {
        s += sf->baro_ring[i]; /* each one is under 1e12 (see baro_height in sf_baro.c) */
    }
    const int64_t m = (sf->baro_fill > 0) ? fx_div(&e, s, sf->baro_fill) : 0;
    return (e != 0) ? 0 : m;
}

sf_status sf_try_start(sf_t *sf, int64_t t_us)
{
    fx_err e = 0;
    if (sf->started || sf->events.phase != SF_PHASE_ARMED) {
        return SF_OK;
    }
    if ((!sf->imu_dead && sf->pad_f_axial.n < sf->min_pad_imu) || sf->pad_pressure.n < sf->min_pad_baro) {
        return SF_OK;
    }
    /* g_pad isn't used once the IMU's dead, but it has to be something */
    const int64_t g_pad = (sf->pad_f_axial.n > 0) ? sf_stat_mean(&e, &sf->pad_f_axial, 1) : FX_G0_UMS2;
    SF_REQUIRE(e == 0, SF_ERR_NUMERIC);
    SF_TRY(sf_vert_init(&sf->vert, &sf->vert_cfg, t_us, sf_baro_smoothed(sf), g_pad));
    sf->started = 1;
    return SF_OK;
}

sf_status sf_run_events(sf_t *sf, int64_t t_us)
{
    fx_err e = 0;
    const sf_ev_input in = {
        .t_us = t_us,
        .f_axial = sf->last_f_axial,
        .f_norm = sf->last_f_norm,
        .g_axial = sf_stat_mean(&e, &sf->pad_f_axial, 1),
        .g_norm = (sf->pad_f_norm.n > 0) ? sf_stat_mean(&e, &sf->pad_f_norm, 1) : FX_G0_UMS2,
        .h = sf->vert.h,
        .v = sf->vert.v,
        .sigma_v = sf_vert_sigma_v(&sf->vert),
        .baro_h = sf_baro_smoothed(sf),
        .baro_ok = sf->baro_clean >= SF_RING_N,
        .imu_ok = !sf->imu_dead,
    };
    SF_REQUIRE(e == 0 && in.sigma_v >= 0, SF_ERR_NUMERIC);
    return sf_events_step(&sf->events, &in);
}

void sf_note_fault(sf_t *sf, int64_t t_us, sf_status st)
{
    sf->counts.faults++;
    sf->counts.last_fault_us = t_us;
    sf->counts.last_fault = (int32_t)st;
}

/* um to mm, rounded, and clamped into an int32 */
static int32_t to_mm(int64_t um)
{
    fx_err e = 0;
    const int64_t mm = fx_div(&e, um, 1000);
    return fx_sat32(mm);
}

int32_t sf_p_descending(const sf_t *sf)
{
    fx_err e = 0;
    const int32_t p = fx_p_below_zero_ppm(&e, sf->vert.v, sf_vert_sigma_v(&sf->vert));
    return (e != 0) ? -1 : p;
}

sf_status sf_get_nav(const sf_t *sf, sf_nav *out)
{
    SF_REQUIRE(sf != NULL && out != NULL, SF_ERR_ARG);
    const int ok = sf->started;
    out->t_us = sf->started ? sf->vert.t_us : sf->t_imu_us;
    out->valid = ok;
    out->h_mm = ok ? to_mm(sf->vert.h) : 0;
    out->sigma_h_mm = ok ? to_mm(sf_vert_sigma_h(&sf->vert)) : -1;
    out->v_mms = ok ? to_mm(sf->vert.v) : 0;
    out->sigma_v_mms = ok ? to_mm(sf_vert_sigma_v(&sf->vert)) : -1;
    out->a_mms2 = ok ? to_mm(sf->vert.a) : 0;
    out->p_descending_ppm = ok ? sf_p_descending(sf) : -1;
    out->baro_ok = sf->baro_clean >= SF_RING_N;
    out->imu_ok = !sf->imu_dead;
    return SF_OK;
}

sf_status sf_get_flight(const sf_t *sf, sf_flight *out)
{
    SF_REQUIRE(sf != NULL && out != NULL, SF_ERR_ARG);
    out->t_us = sf->started ? sf->vert.t_us : sf->t_imu_us;
    out->phase = sf->events.phase;
    out->descending = sf->events.phase == SF_PHASE_DESCENT;
    out->p_descending_ppm = sf->started ? sf_p_descending(sf) : -1;
    out->apogee_votes = sf->events.ev[SF_EV_APOGEE].votes;
    for (int i = 0; i < SF_EV_COUNT; i++) {
        out->events[i] = sf->events.ev[i];
    }
    return SF_OK;
}
