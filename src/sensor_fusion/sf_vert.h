/* sf_vert.h -- the vertical filter
 * based on what kaiden wrote up for a vertical filter (until we get an mekf)
 *
 * three states (height, velocity, accel bias), a predict off the accel, a
 * gated baro update, and a zero-velocity update on the pad. */
#ifndef SF_SF_VERT_H
#define SF_SF_VERT_H

#include <stdint.h>

#include "sf_common.h"

#define SF_COV_ONE 4096

typedef enum {
    SF_VERT_BOOST = 0,
    SF_VERT_COAST,
    SF_VERT_DESCENT,
    SF_VERT_NOACCEL          
} sf_vert_mode;

typedef struct {
    int64_t accel_noise;      /* accel white noise in flight, um/s^2/sqrt(Hz) */
    int64_t accel_bias_rw;    /* how fast the accel bias drifts, um/s^2/sqrt(s) */
    int64_t tilt_frac_q30;    /* 1 - cos(max tilt), Q30 */
    int64_t noaccel_noise;    /* the accel noise we use in NOACCEL, um/s^2/sqrt(Hz) */
} sf_vert_config;

/* what happened to one measurement, kept for logging */
typedef struct {
    sf_status result;
    int64_t nis_milli;        /* normalized innovation squared, x1000 */
    int64_t y;                /* innovation (how far off the measurement was): um for baro, um/s for zupt */
    int64_t sigma;            /* how far off we expected it to be (1-sigma), same units */
} sf_innov;

typedef struct {
    sf_vert_config cfg;
    int64_t P[9];             /* covariance, row-major h v b (units up top) */
    int64_t h;                /* um */
    int64_t v;                /* um/s */
    int64_t b;                /* um/s^2 */
    int64_t a;                /* the vertical accel used in the latest predict, um/s^2 (0 under chutes) */
    int64_t g_pad;            /* what the nose axis read on the pad, um/s^2 */
    int64_t t_us;             /* time of the state */
    sf_innov last_baro;
} sf_vert;

sf_status sf_vert_init(sf_vert *vf, const sf_vert_config *cfg, int64_t t_us, int64_t h0_um,
                        int64_t g_pad);
sf_status sf_vert_predict(sf_vert *vf, int64_t t_us, int64_t f_axial, sf_vert_mode mode);
sf_status sf_vert_baro(sf_vert *vf, int64_t h_baro_um, int64_t sigma_um, int64_t lag_us);
sf_status sf_vert_zupt(sf_vert *vf);


sf_status sf_vert_reopen(sf_vert *vf, int64_t y_um, int64_t t_us);

/* 1-sigma of h (um) and v (um/s). -1 if P is somehow not valid */
int64_t sf_vert_sigma_h(const sf_vert *vf);
int64_t sf_vert_sigma_v(const sf_vert *vf);

#endif
