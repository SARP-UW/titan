/* fx.h -- the integer math for the flight build. no float or double anywhere.
 *
 * titan doesn't want floating point, so every number in here is a scaled
 * integer, basically decimals without the decimal point. so micrometres
 * instead of metres, parts per million instead of 0..1, Q30 for fractions
 * (the value times 2^30), and so on. this file helps with that
 *
 * fixed point can go wrong two ways, and two solutions for that.:
 *
 *   overflow: a number gets too big for its 64 bits and wraps around. so every multiply-then-divide goes
 *     through fx_md, which does the multiply in 128 bits (so the middle step
 *     can't wrap) and flags the answer if it doesn't fit.
 *   dividing by zero: on the M7 that either crashes the board or quietly
 *     gives 0, depending on a setting. so we never use the / or % operators
 *     at all. every division goes through fx_md, which won't take a 0.
 *     (tests/test_fx.c checks the source for stray / and %.)
 *
 * errors are "sticky". each function takes a pointer to an fx_err flag and
 * sets it instead of returning a status, so you can write a whole formula out
 * normally and check it once at the end, before anything gets saved. a
 * flagged answer is always 0.
 *
 * one more: no 64-bit division ever gets compiled
 * (that would need libgcc's __aeabi_ldivmod), and every shift is by a
 * constant. so this needs nothing from the C library or libgcc at all.
 */
#ifndef SF_FX_H
#define SF_FX_H

#include <stdint.h>

typedef int fx_err;   /* 0 means fine. anything else means something overflowed or divided by 0 */

#define FX_Q30 ((int64_t)1 << 30)
#define FX_PPM 1000000
#define FX_US_PER_S 1000000LL
#define FX_G0_UMS2 9806650LL   /* gravity, um/s^2 */

/* |a|, for numbers that already got checked to be way under the int64 limit */
static inline int64_t fx_iabs(int64_t a)
{
    return (a < 0) ? -a : a;
}

/* round(a * b / c), with the middle step in 128 bits. halves round away
 * from 0. sets *e (and gives back 0) if c is 0, any input is INT64_MIN, or
 * the answer doesn't fit in 64 bits. */
int64_t fx_md(fx_err *e, int64_t a, int64_t b, int64_t c);

int64_t fx_mul(fx_err *e, int64_t a, int64_t b);

int64_t fx_div(fx_err *e, int64_t a, int64_t c);

int64_t fx_add(fx_err *e, int64_t a, int64_t b);
int64_t fx_sub(fx_err *e, int64_t a, int64_t b);

int64_t fx_abs(fx_err *e, int64_t a);

/* clamp to a range, for numbers going out to titan as int32 */
int32_t fx_sat32(int64_t a);

int64_t fx_sqrt(fx_err *e, int64_t x);

int64_t fx_pow_atm(fx_err *e, int64_t r_q30);

int32_t fx_p_below_zero_ppm(fx_err *e, int64_t x, int64_t s);

int64_t fx_one_minus_cos_mdeg(fx_err *e, int32_t mdeg);

/* the generated tables (in fx_tables.c) */
#define FX_POW_SEGS 32
#define FX_POW_OCTAVES 9
#define FX_TAIL_STEP 32
#define FX_TAIL_N (7 * FX_TAIL_STEP + 1)
extern const int64_t fx_pow_y[FX_POW_SEGS + 1];
extern const int64_t fx_pow_d[FX_POW_SEGS + 1];
extern const int64_t fx_pow_octave[FX_POW_OCTAVES];
extern const int32_t fx_tail_ppb[FX_TAIL_N];

#endif
