/* sf_baro.c -- uses a gated updated, mach lockout, and turns baro readings into height
 */
#include <stddef.h>

#include "fx.h"
#include "sf.h"
#include "sf_core.h"

/* the gate turns down a baro reading that's too far
 * from where the filter thinks we are. it widens its own uncertainty to let the baro back
 * in after lockout. it also needs 3 readings at least, so it's never just one or two odd
 * ones on a slow loop. these are standard constants: */
#define GATE_REOPEN_US 2000000LL
#define GATE_REOPEN_MIN 3

#define P_MIN_PA 1000                  /* lowest pressure */
#define P_MAX_PA 200000

/* the atmosphere, as integers:
 *   R/g0 = 29.27124655 m/K          -> x1e8
 *   gamma R = 401.874018 m^2/s^2/K  -> per millikelvin, in (um/s)^2
 *   lapse 6.5 K/km = 65 mK per 10 m  */
#define R_OVER_G_E8 2927124655LL
#define GAMMA_R_UM2_PER_MK 401874018000LL
#define T_MIN_MK 150000LL

static sf_status baro_height(fx_err *e, int64_t *h_um, int64_t p_pa, int64_t p_ref_mpa,
                             int64_t t_ref_mk)
{
    SF_REQUIRE(p_pa > P_MIN_PA && p_ref_mpa > (int64_t)P_MIN_PA * 1000, SF_ERR_NUMERIC);
    SF_REQUIRE(t_ref_mk > T_MIN_MK && t_ref_mk < 350000, SF_ERR_ARG);
    const int64_t r = fx_md(e, p_pa * 1000, FX_Q30, p_ref_mpa);
    const int64_t rp = fx_pow_atm(e, r);
    /* T/L in um is T_mK * 1e6 / 6.5 = T_mK * 2e6 / 13 */
    *h_um = fx_md(e, t_ref_mk * 2000000, FX_Q30 - rp, 13 * FX_Q30);
    return (*e != 0) ? SF_ERR_NUMERIC : SF_OK;
}

static int64_t baro_sigma(fx_err *e, const sf_t *sf, int64_t p_pa)
{
    const int64_t nt = fx_mul(e, sf->cfg.baro_noise_mpa, sf->pad_temp_mk);
    /* mPa * mK * (R/g x1e8) / (Pa x1e8) = 1e6 * (noise T R / (g p)) = um */
    return fx_md(e, nt, R_OVER_G_E8, fx_mul(e, p_pa, 100000000LL));
}

/* Mach lockout. so near Mach 1 the shock waves mess with the static port and
 * the baro can read hundreds of metres wrong. we
 * use the filter's vertical speed for this, which is always under the real speed. on
 * the way up we're near vertical (potentially) so it's close, hence locking at 0.7. but in
 * coast the rocket arcs over and vertical speed drops way faster than
 * airspeed, so we only unlock once it's under 0.5 (different thresholds in
 * and out, aka hysteresis). speed of sound comes from the standard atmosphere
 * at our current height. compared as squares, so no square root:
 * v^2 > 0.49 c^2, with c^2 = gamma R T */
static int baro_locked_out(sf_t *sf)
{
    fx_err e = 0;
    if (!sf->started) {
        return 0;
    }
    int64_t t_mk = sf->pad_temp_mk - fx_md(&e, sf->vert.h, 65, 10000000);
    if (t_mk < T_MIN_MK) {
        t_mk = T_MIN_MK;
    }
    const int64_t c2 = fx_mul(&e, GAMMA_R_UM2_PER_MK, t_mk);
    const int64_t v2 = fx_mul(&e, sf->vert.v, sf->vert.v);
    if (e != 0 || v2 > fx_md(&e, c2, 49, 100)) {
        sf->baro_locked = 1; /* if the numbers blew up, the safe answer is to ignore it */
    } else if (v2 < fx_md(&e, c2, 25, 100)) {
        sf->baro_locked = 0;
    }
    return sf->baro_locked;
}

/* with a dead IMU nothing else moves the filter, so rely on baro */
static sf_status baro_only_predict(sf_t *sf, int64_t t_us)
{
    if (!sf->imu_dead || !sf->started || t_us <= sf->vert.t_us) {
        return SF_OK;
    }
    if (sf->events.phase >= SF_PHASE_DESCENT) {
        return sf_vert_predict(&sf->vert, t_us, 0, SF_VERT_DESCENT);
    }
    
    const int64_t a = (sf->events.phase == SF_PHASE_COAST) ? -FX_G0_UMS2 : 0;
    return sf_vert_predict(&sf->vert, t_us, a, SF_VERT_NOACCEL);
}

/* ...and with a dead IMU the events run off the baro too */
static sf_status baro_only_events(sf_t *sf, int64_t t_us)
{
    if (!sf->imu_dead || !sf->started) {
        return SF_OK;
    }
    const sf_status st = sf_run_events(sf, t_us);
    if (st != SF_OK) {
        sf_note_fault(sf, t_us, st);
    }
    return st;
}

/* the gated update, plus the way out of a gate lockout (see GATE_REOPEN_US) */
static sf_status gated_baro(sf_t *sf, int64_t t_us, int64_t h, int64_t sigma)
{
    sf_status st = sf_vert_baro(&sf->vert, h, sigma, sf->cfg.baro_lag_us);
    if (st != SF_REJECTED) {
        sf->reject_since_us = -1;
        sf->reject_n = 0;
        return st;
    }
    if (sf->reject_since_us < 0) {
        sf->reject_since_us = t_us;
    }
    if (sf->reject_n < GATE_REOPEN_MIN) {
        sf->reject_n++;
    }
    const int64_t held = t_us - sf->reject_since_us;
    if (held < GATE_REOPEN_US || sf->reject_n < GATE_REOPEN_MIN) {
        return st;
    }
    sf->reject_since_us = -1;
    sf->reject_n = 0;
    sf->counts.gate_reopened++;
    SF_TRY(sf_vert_reopen(&sf->vert, sf->vert.last_baro.y, held));
    return sf_vert_baro(&sf->vert, h, sigma, sf->cfg.baro_lag_us);
}

sf_status sf_baro(sf_t *sf, const sf_baro_sample *s)
{
    fx_err e = 0;
    int64_t h = 0;
    SF_REQUIRE(sf != NULL && s != NULL, SF_ERR_ARG);
    SF_REQUIRE(s->pressure_pa > P_MIN_PA && s->pressure_pa < P_MAX_PA, SF_ERR_NUMERIC);
    /* with a dead IMU there's no telling if we're still, but on the pad we are */
    if (sf_on_pad(sf) && (sf->still || sf->imu_dead)) {
        sf_stat_add(&sf->pad_pressure, s->pressure_pa);
    }
    const int64_t p_ref_mpa = (sf->pad_pressure.n > 0) ? sf_stat_mean(&e, &sf->pad_pressure, 1000)
                                                       : (int64_t)s->pressure_pa * 1000;
    SF_REQUIRE(e == 0, SF_ERR_NUMERIC);
    SF_TRY(baro_height(&e, &h, s->pressure_pa, p_ref_mpa, sf->pad_temp_mk));
    sf->baro_ring[sf->baro_idx] = h;
    sf->baro_idx = (sf->baro_idx + 1 < SF_RING_N) ? sf->baro_idx + 1 : 0;
    if (sf->baro_fill < SF_RING_N) {
        sf->baro_fill++;
    }
    if (sf->imu_dead) {
        SF_TRY(sf_try_start(sf, s->t_us));
    }
    sf_status st = baro_only_predict(sf, s->t_us);
    if (st != SF_OK) {
        sf_note_fault(sf, s->t_us, st);
        return st;
    }
    if (baro_locked_out(sf)) {
        sf->baro_clean = 0;
        sf->reject_since_us = -1; /* the gate isn't judging anything right now */
        sf->reject_n = 0;
        sf->counts.baro_locked++;
        return baro_only_events(sf, s->t_us);
    }
    if (sf->baro_clean < SF_RING_N) {
        sf->baro_clean++;
    }
    if (!sf->started) {
        return SF_OK;
    }
    const int64_t sigma = baro_sigma(&e, sf, s->pressure_pa);
    SF_REQUIRE(e == 0, SF_ERR_NUMERIC);
    st = gated_baro(sf, s->t_us, h, sigma);
    if (st == SF_OK) {
        sf->counts.baro_accepted++;
    } else if (st == SF_REJECTED) {
        sf->counts.baro_rejected++;
    } else {
        sf_note_fault(sf, s->t_us, st);
        return st;
    }
    const sf_status ev = baro_only_events(sf, s->t_us);
    return (ev != SF_OK) ? ev : st;
}
