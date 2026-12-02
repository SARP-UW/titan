#include "sf_vert.h"

#include <stddef.h>

#include "fx.h"

#define VN 3
#define HH 0
#define HV 1
#define HB 2
#define VV 4
#define VB 5
#define BB 8

#define DT_SUB_US 1000000LL      /* the covariance steps at most 1 s at a time (see predict) */
#define DT_SUBSTEPS_MAX 64       /* ...and at most this many. past 64 s the caps take over anyway */
/* a tilt error sticks around for about this long, so it counts for more
 * than white noise would */
#define TILT_CORR_S 1
/* under a parachute: swing and the chute opening, a third of a g, um/s^2 */
#define DESCENT_ACCEL 3268883LL
/* zero-velocity update noise: 0.02 m/s = 20 mm/s, as a variance in cov units */
#define ZUPT_R (20LL * 20LL * SF_COV_ONE)
/* the 99.9% chi-squared bound for 1 degree of freedom, x1000 */
#define GATE_MILLI 10828LL

/* caps on the variances (see the header). that's sigma_h ~22 km,
 * sigma_v ~1.6 km/s, sigma_b ~4.9 m/s^2 */
#define CAP_HH 2000000000000000000LL
#define CAP_VV 10000000000000000LL
#define CAP_BB 100000000000000000LL

/* P has to stay a valid covariance, so symmetric, with positive pivots in its
 * LDL^T factorization. (basically a Cholesky check, done with integers) */
static int cov_ok(const int64_t P[9])
{
    fx_err e = 0;
    if (P[HH] <= 0 || P[VV] <= 0 || P[BB] <= 0) {
        return 0;
    }
    if (P[1] != P[3] || P[2] != P[6] || P[5] != P[7]) {
        return 0;
    }
    const int64_t d2 = fx_sub(&e, P[VV], fx_md(&e, P[HV], P[HV], P[HH]));
    if (e != 0 || d2 <= 0) {
        return 0;
    }
    const int64_t c = fx_sub(&e, P[VB], fx_md(&e, P[HB], P[HV], P[HH]));
    int64_t d3 = fx_sub(&e, P[BB], fx_md(&e, P[HB], P[HB], P[HH]));
    d3 = fx_sub(&e, d3, fx_md(&e, c, c, d2));
    return e == 0 && d3 > 0;
}

sf_status sf_vert_init(sf_vert *vf, const sf_vert_config *cfg, int64_t t_us, int64_t h0_um,
                        int64_t g_pad)
{
    /* starting uncertainty: height to 2 m, still to 0.1 m/s, bias within
     * 0.5 m/s^2. the zero-velocity updates on the pad
     * shrink these super fast, so they barely matter */
    static const int64_t P0[9] = {
        4000000LL * SF_COV_ONE, 0, 0,
        0, 10000LL * SF_COV_ONE, 0,
        0, 0, 250000000000LL * SF_COV_ONE,
    };
    SF_REQUIRE(vf != NULL && cfg != NULL, SF_ERR_ARG);
    SF_REQUIRE(cfg->accel_noise > 0 && cfg->accel_noise < 100000000LL, SF_ERR_ARG);
    SF_REQUIRE(cfg->accel_bias_rw >= 0 && cfg->accel_bias_rw < 10000000LL, SF_ERR_ARG);
    SF_REQUIRE(cfg->tilt_frac_q30 >= 0 && cfg->tilt_frac_q30 < FX_Q30, SF_ERR_ARG);
    SF_REQUIRE(cfg->noaccel_noise > 0 && cfg->noaccel_noise < 2000000000LL, SF_ERR_ARG);
    vf->cfg = *cfg;
    for (int i = 0; i < 9; i++) {
        vf->P[i] = P0[i];
    }
    vf->h = h0_um;
    vf->v = 0;
    vf->b = 0;
    vf->a = 0;
    vf->g_pad = g_pad;
    vf->t_us = t_us;
    vf->last_baro.result = SF_ERR_ARG;
    vf->last_baro.nis_milli = -1;
    vf->last_baro.y = 0;
    vf->last_baro.sigma = -1;
    return SF_OK;
}

/* if variance i is over its cap, scale row and column i so it lands right on
 * the cap. so that's P -> D P D with D = diag(1, .., d, .., 1), which keeps P
 * a valid covariance and keeps every correlation the same. */
static void cap(fx_err *e, int64_t P[9], int i, int64_t cap_ii)
{
    const int ii = i * VN + i;
    if (P[ii] <= cap_ii) {
        return;
    }
    /* d = sqrt(cap / P_ii), Q30 */
    const int64_t d = fx_sqrt(e, fx_md(e, cap_ii, FX_Q30 * FX_Q30, P[ii]));
    for (int j = 0; j < VN; j++) {
        if (j != i) {
            P[i * VN + j] = fx_md(e, P[i * VN + j], d, FX_Q30);
            P[j * VN + i] = P[i * VN + j];
        }
    }
    P[ii] = cap_ii;
}

/* P = F P F^T + Q over dt (DT_SUB_US max). sa2 is the accel noise density
 * squared, (um/s^2)^2/Hz. coupled = 0 drops the bias out of F, cuz under
 * chutes the accel isn't used so the bias doesn't move h or v. */
static void cov_step(fx_err *e, int64_t P[9], int64_t dt, int64_t sa2, int64_t rw, int coupled)
{
    int64_t A[9];
    int64_t N[9];
    const int64_t dt2 = dt * dt;  /* 1e12 at most, fits */
    /* A = F P. F = [1 T -cT^2/2; 0 1 -cT; 0 0 1] in cov units, and the
     * c = 1/1000 is there cuz b is in um/s^2 but h and v are in mm */
    for (int j = 0; j < VN; j++) {
        const int64_t ph = P[j], pv = P[VN + j], pb = P[2 * VN + j];
        int64_t ah = fx_add(e, ph, fx_md(e, pv, dt, FX_US_PER_S));
        int64_t av = pv;
        if (coupled) {
            ah = fx_sub(e, ah, fx_md(e, pb, dt2, 2000000000000000LL));
            av = fx_sub(e, av, fx_md(e, pb, dt, 1000000000LL));
        }
        A[j] = ah;
        A[VN + j] = av;
        A[2 * VN + j] = pb;
    }
    /* N = A F^T */
    for (int i = 0; i < VN; i++) {
        const int64_t ah = A[i * VN], av = A[i * VN + 1], ab = A[i * VN + 2];
        int64_t nh = fx_add(e, ah, fx_md(e, av, dt, FX_US_PER_S));
        int64_t nv = av;
        if (coupled) {
            nh = fx_sub(e, nh, fx_md(e, ab, dt2, 2000000000000000LL));
            nv = fx_sub(e, nv, fx_md(e, ab, dt, 1000000000LL));
        }
        N[i * VN] = nh;
        N[i * VN + 1] = nv;
        N[i * VN + 2] = ab;
    }
    /* process noise: white accel noise q in (mm/s^2)^2/Hz * 4096 gives us
     * q T^3/3, q T^2/2, q T, and the bias drifts by rw^2 T */
    const int64_t q = fx_md(e, sa2, SF_COV_ONE, FX_US_PER_S);
    const int64_t qvv = fx_md(e, q, dt, FX_US_PER_S);
    const int64_t qhv = fx_md(e, q, dt2, 2000000000000LL);
    const int64_t qhh = fx_md(e, fx_md(e, q, dt2, 1000000000000LL), dt, 3000000LL);
    const int64_t qbb = fx_md(e, fx_mul(e, fx_mul(e, rw, rw), SF_COV_ONE), dt, FX_US_PER_S);
    /* symmetrize (rounding can leave the two halves a hair apart), then add Q */
    for (int i = 0; i < VN; i++) {
        for (int j = i; j < VN; j++) {
            const int64_t s = fx_md(e, fx_add(e, N[i * VN + j], N[j * VN + i]), 1, 2);
            P[i * VN + j] = s;
            P[j * VN + i] = s;
        }
    }
    P[HH] = fx_add(e, P[HH], qhh);
    P[HV] = fx_add(e, P[HV], qhv);
    P[3] = P[HV];
    P[VV] = fx_add(e, P[VV], qvv);
    P[BB] = fx_add(e, P[BB], qbb);
    cap(e, P, 0, CAP_HH);
    cap(e, P, 1, CAP_VV);
    cap(e, P, 2, CAP_BB);
}

sf_status sf_vert_predict(sf_vert *vf, int64_t t_us, int64_t f_axial, sf_vert_mode mode)
{
    fx_err e = 0;
    int64_t P[9];
    SF_REQUIRE(vf != NULL, SF_ERR_ARG);
    SF_REQUIRE(t_us > vf->t_us, SF_ERR_ARG);
    SF_REQUIRE(f_axial > -2000000000LL && f_axial < 2000000000LL, SF_ERR_NUMERIC);
    const int64_t dt = fx_sub(&e, t_us, vf->t_us);
    SF_REQUIRE(e == 0, SF_ERR_ARG);

    /* state_prediction and jacobian */
    int64_t a = 0;
    int64_t sa2 = (mode == SF_VERT_NOACCEL) ? vf->cfg.noaccel_noise * vf->cfg.noaccel_noise
                                             : DESCENT_ACCEL * DESCENT_ACCEL;
    const int coupled = mode == SF_VERT_BOOST || mode == SF_VERT_COAST;
    if (mode == SF_VERT_NOACCEL) {
        /* with a dead IMU, f_axial isn't a reading, it's the vertical accel to
         * assume (sf_baro.c knows the phase: -g when coasting, 0 in boost) */
        a = f_axial;
    }
    if (coupled) {
        a = f_axial - vf->b - vf->g_pad;
        const int64_t frac = (mode == SF_VERT_BOOST) ? vf->cfg.tilt_frac_q30 : FX_Q30;
        const int64_t tilt = fx_md(&e, fx_abs(&e, f_axial), frac, FX_Q30);
        sa2 = fx_add(&e, fx_mul(&e, vf->cfg.accel_noise, vf->cfg.accel_noise),
                     fx_mul(&e, 2 * TILT_CORR_S, fx_mul(&e, tilt, tilt)));
    }

    /* propagation, a second at a time. */
    for (int i = 0; i < 9; i++) {
        P[i] = vf->P[i];
    }
    int64_t left = dt;
    for (int k = 0; k < DT_SUBSTEPS_MAX && left > 0; k++) {
        const int64_t step = (left > DT_SUB_US) ? DT_SUB_US : left;
        cov_step(&e, P, step, sa2, vf->cfg.accel_bias_rw, coupled);
        left -= step;
    }
    SF_REQUIRE(e == 0 && cov_ok(P), SF_ERR_NUMERIC);

    /* move the state: h += v dt + a dt^2/2, v += a dt */
    const int64_t h = fx_add(&e, fx_add(&e, vf->h, fx_md(&e, vf->v, dt, FX_US_PER_S)),
                             fx_md(&e, fx_md(&e, a, dt, FX_US_PER_S), dt, 2 * FX_US_PER_S));
    const int64_t v = fx_add(&e, vf->v, fx_md(&e, a, dt, FX_US_PER_S));
    SF_REQUIRE(e == 0, SF_ERR_NUMERIC);

    /* only save anything once it all worked */
    for (int i = 0; i < 9; i++) {
        vf->P[i] = P[i];
    }
    vf->h = h;
    vf->v = v;
    vf->a = a;
    vf->t_us = t_us;
    return SF_OK;
}

/* the scalar measurement update both of ours use. PHt = P H^T and
 * S = H P H^T + R get worked out by the caller (they depend on H). y is the
 * innovation in the state's fine units (um or um/s, whichever H picks out).
 *
 * gain and state:  dx = P H^T y / S
 * covariance:      P = P - (P H^T)(P H^T)^T / S
 * not the Joseph form. for one scalar measurement
 * they're the same thing, and with 128-bit products each entry here only
 * gets rounded once. cov_ok() checks P is still valid
 * after anyway. */
static sf_status scalar_update(sf_vert *vf, const int64_t PHt[3], int64_t S, int64_t y,
                               int64_t gate_milli, sf_innov *rec)
{
    fx_err e = 0;
    int64_t P[9];
    rec->result = SF_ERR_NUMERIC;
    rec->y = y;
    rec->nis_milli = -1;
    rec->sigma = -1;
    SF_REQUIRE(S > 0, SF_ERR_NUMERIC);
    /* S is in (mm or mm/s)^2 * 4096, so its sqrt is x64, and we want um */
    rec->sigma = fx_md(&e, fx_sqrt(&e, S), 1000, 64);
    /* NIS = y^2 / S with y in mm, kept x1e6 for the gate: y_um * (y_um * 4096) / S.
     * the gate uses all six decimals so a reading right on the line gets
     * judged as exactly as we can. (any rounding at all can still tip an
     * exact tie) */
    fx_err big = 0;
    const int64_t nis_micro = fx_md(&big, y, fx_mul(&big, y, SF_COV_ONE), S);
    rec->nis_milli = (big != 0) ? INT64_MAX : fx_div(&big, nis_micro, 1000);
    SF_REQUIRE(e == 0, SF_ERR_NUMERIC);

    /* gate: a correct model only gives an NIS this big 1 time in 1000 */
    if (gate_milli > 0 && (big != 0 || nis_micro > gate_milli * 1000)) {
        rec->result = SF_REJECTED;
        return SF_REJECTED;
    }

    /* gain and update state (b is in um/s^2 vs mm in P, hence the 1000) */
    const int64_t dh = fx_md(&e, PHt[0], y, S);
    const int64_t dv = fx_md(&e, PHt[1], y, S);
    const int64_t db = fx_div(&e, fx_md(&e, PHt[2], y, S), 1000);

    /* update covariance */
    for (int i = 0; i < VN; i++) {
        for (int j = i; j < VN; j++) {
            const int64_t p = fx_sub(&e, vf->P[i * VN + j], fx_md(&e, PHt[i], PHt[j], S));
            P[i * VN + j] = p;
            P[j * VN + i] = p;
        }
    }
    SF_REQUIRE(e == 0 && cov_ok(P), SF_ERR_NUMERIC);
    const int64_t h = fx_add(&e, vf->h, dh);
    const int64_t v = fx_add(&e, vf->v, dv);
    const int64_t b = fx_add(&e, vf->b, db);
    SF_REQUIRE(e == 0, SF_ERR_NUMERIC);

    for (int i = 0; i < 9; i++) {
        vf->P[i] = P[i];
    }
    vf->h = h;
    vf->v = v;
    vf->b = b;
    rec->result = SF_OK;
    return SF_OK;
}

sf_status sf_vert_baro(sf_vert *vf, int64_t h_baro_um, int64_t sigma_um, int64_t lag_us)
{
    fx_err e = 0;
    int64_t PHt[3];
    SF_REQUIRE(vf != NULL, SF_ERR_ARG);
    SF_REQUIRE(sigma_um > 0 && sigma_um < 1000000000LL, SF_ERR_NUMERIC);
    SF_REQUIRE(lag_us >= 0 && lag_us < FX_US_PER_S, SF_ERR_ARG);
    /* the baro's a little behind, it reads where we were lag ago, which is
     * about h - lag v. so H = [1, -lag, 0] */
    for (int i = 0; i < VN; i++) {
        PHt[i] = fx_sub(&e, vf->P[i * VN], fx_md(&e, vf->P[i * VN + 1], lag_us, FX_US_PER_S));
    }
    const int64_t R = fx_md(&e, sigma_um, sigma_um * SF_COV_ONE, FX_US_PER_S);
    const int64_t S = fx_add(&e, fx_sub(&e, PHt[0], fx_md(&e, PHt[1], lag_us, FX_US_PER_S)), R);
    const int64_t predicted = fx_sub(&e, vf->h, fx_md(&e, vf->v, lag_us, FX_US_PER_S));
    const int64_t y = fx_sub(&e, h_baro_um, predicted);
    if (e != 0) {
        vf->last_baro.result = SF_ERR_NUMERIC;
        return SF_ERR_NUMERIC;
    }

    return scalar_update(vf, PHt, S, y, GATE_MILLI, &vf->last_baro);
}

sf_status sf_vert_reopen(sf_vert *vf, int64_t y_um, int64_t t_us)
{
    fx_err e = 0;
    int64_t P[9];
    SF_REQUIRE(vf != NULL, SF_ERR_ARG);
    SF_REQUIRE(t_us > 0, SF_ERR_ARG);
    /* if height's off by y = a t^2 / 2, then velocity's off by 2 y / t. P is
     * in mm, so that's y_um^2 * 4096 / 1e6, and dv in mm/s is
     * 2 y_um * 1000 / t_us */
    for (int i = 0; i < 9; i++) {
        P[i] = vf->P[i];
    }
    const int64_t dv_mm = fx_md(&e, fx_mul(&e, 2, y_um), 1000, t_us);
    P[HH] = fx_add(&e, P[HH], fx_md(&e, y_um, fx_mul(&e, y_um, SF_COV_ONE), FX_US_PER_S));
    P[VV] = fx_add(&e, P[VV], fx_mul(&e, dv_mm, fx_mul(&e, dv_mm, SF_COV_ONE)));
    cap(&e, P, 0, CAP_HH);
    cap(&e, P, 1, CAP_VV);
    SF_REQUIRE(e == 0 && cov_ok(P), SF_ERR_NUMERIC);
    for (int i = 0; i < 9; i++) {
        vf->P[i] = P[i];
    }
    return SF_OK;
}

sf_status sf_vert_zupt(sf_vert *vf)
{
    fx_err e = 0;
    sf_innov rec;
    SF_REQUIRE(vf != NULL, SF_ERR_ARG);
    /* H = [0, 1, 0], cuz we know v is 0 */
    const int64_t PHt[3] = {vf->P[HV], vf->P[VV], vf->P[VB]};
    const int64_t S = fx_add(&e, vf->P[VV], ZUPT_R);
    const int64_t y = -vf->v;
    SF_REQUIRE(e == 0, SF_ERR_NUMERIC);
    return scalar_update(vf, PHt, S, y, 0, &rec);
}

/* P is in mm^2 * 4096, so the sqrt is mm * 64, and we want um */
static int64_t sigma_of(const sf_vert *vf, int ii)
{
    fx_err e = 0;
    if (vf == NULL || vf->P[ii] <= 0) {
        return -1;
    }
    const int64_t s = fx_md(&e, fx_sqrt(&e, vf->P[ii]), 1000, 64);
    return (e != 0) ? -1 : s;
}

int64_t sf_vert_sigma_h(const sf_vert *vf)
{
    return sigma_of(vf, HH);
}

int64_t sf_vert_sigma_v(const sf_vert *vf)
{
    return sigma_of(vf, VV);
}
