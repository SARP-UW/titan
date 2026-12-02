#include "fx.h"

#define U32_MASK 0xFFFFFFFFull
#define PI_Q30 3373259426LL          /* pi * 2^30 */

/* a 128-bit unsigned number, as two 64-bit halves, cuz the M7 doesn't have a
 * 128-bit type */
typedef struct {
    uint64_t hi;
    uint64_t lo;
} u128;

/* the full a * b, built from four 32x32 multiplies (the M7 does each one in
 * a single instruction) */
static u128 mul_u64(uint64_t a, uint64_t b)
{
    const uint64_t a0 = a & U32_MASK, a1 = a >> 32;
    const uint64_t b0 = b & U32_MASK, b1 = b >> 32;
    const uint64_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    const uint64_t mid = (p00 >> 32) + (p01 & U32_MASK) + (p10 & U32_MASK);
    u128 r;
    r.lo = (mid << 32) | (p00 & U32_MASK);
    r.hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
    return r;
}

/* n / d, with halves rounded up. it's long division, one bit at a time, so
 * it never divides, so no error possibility in that regard. flags d == 0 and answers that don't fit
 * in 64 bits. */
static uint64_t div_u128(fx_err *e, u128 n, uint64_t d)
{
    if (d == 0u || n.hi >= d) {
        *e = 1;
        return 0u;
    }
    uint64_t rem = n.hi;
    uint64_t lo = n.lo;
    uint64_t q = 0u;
    for (int i = 0; i < 64; i++) {
        const uint64_t carry = rem >> 63;
        rem = (rem << 1) | (lo >> 63);
        lo <<= 1;
        q <<= 1;
        if (carry != 0u || rem >= d) {
            rem -= d;
            q |= 1u;
        }
    }
    /* rounding: round up if the remainder is at least half of d */
    if (rem >= d - rem) {
        if (q == UINT64_MAX) {
            *e = 1;
            return 0u;
        }
        q++;
    }
    return q;
}

static uint64_t mag(int64_t a)
{
    return (a < 0) ? (uint64_t)0 - (uint64_t)a : (uint64_t)a;
}

int64_t fx_md(fx_err *e, int64_t a, int64_t b, int64_t c)
{
    if (a == INT64_MIN || b == INT64_MIN || c == INT64_MIN || c == 0) {
        *e = 1;
        return 0;
    }
    const int neg = (a < 0) != (b < 0) ? (c > 0) : (c < 0);
    fx_err local = 0;
    const uint64_t q = div_u128(&local, mul_u64(mag(a), mag(b)), mag(c));
    if (local != 0 || q > (uint64_t)INT64_MAX) {
        *e = 1;
        return 0;
    }
    return neg ? -(int64_t)q : (int64_t)q;
}

int64_t fx_mul(fx_err *e, int64_t a, int64_t b)
{
    if (a == INT64_MIN || b == INT64_MIN) {
        *e = 1;
        return 0;
    }
    const u128 p = mul_u64(mag(a), mag(b));
    if (p.hi != 0u || p.lo > (uint64_t)INT64_MAX) {
        *e = 1;
        return 0;
    }
    return ((a < 0) != (b < 0)) ? -(int64_t)p.lo : (int64_t)p.lo;
}

int64_t fx_div(fx_err *e, int64_t a, int64_t c)
{
    return fx_md(e, a, 1, c);
}

int64_t fx_add(fx_err *e, int64_t a, int64_t b)
{
    int64_t r = 0;
    if (__builtin_add_overflow(a, b, &r)) {
        *e = 1;
        return 0;
    }
    return r;
}

int64_t fx_sub(fx_err *e, int64_t a, int64_t b)
{
    int64_t r = 0;
    if (__builtin_sub_overflow(a, b, &r)) {
        *e = 1;
        return 0;
    }
    return r;
}

int64_t fx_abs(fx_err *e, int64_t a)
{
    if (a == INT64_MIN) {
        *e = 1;
        return 0;
    }
    return (a < 0) ? -a : a;
}

int32_t fx_sat32(int64_t a)
{
    if (a > INT32_MAX) {
        return INT32_MAX;
    }
    if (a < INT32_MIN) {
        return INT32_MIN;
    }
    return (int32_t)a;
}

/* square root, digit by digit (same idea as long division, just for roots).
 * 32 steps max, and only constant shifts. */
int64_t fx_sqrt(fx_err *e, int64_t x)
{
    if (x < 0) {
        *e = 1;
        return 0;
    }
    uint64_t n = (uint64_t)x;
    uint64_t res = 0u;
    uint64_t bit = (uint64_t)1 << 62;
    for (int i = 0; i < 32 && bit > n; i++) {
        bit >>= 2;
    }
    for (int i = 0; i < 32 && bit != 0u; i++) {
        if (n >= res + bit) {
            n -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    /* n is x - res^2 at this point. round up if x is past (res + 1/2)^2 */
    if (n > res) {
        res++;
    }
    return (int64_t)res;
}

/* r^e. so write r = m * 2^-k with m in [1, 2), then r^e = m^e * 2^(-k e).
 * the 2^(-k e) part is just one table entry per octave. m^e comes from a
 * 33-point table with cubic (Hermite) interpolation between the points,
 * which uses the slope at both ends, so it's way more accurate than drawing
 * straight lines between them. */
int64_t fx_pow_atm(fx_err *e, int64_t r_q30)
{
    if (r_q30 <= 0 || r_q30 >= 2 * FX_Q30) {
        *e = 1;
        return 0;
    }
    int64_t m = r_q30;
    int k = 0;
    for (int i = 0; i < FX_POW_OCTAVES - 1 && m < FX_Q30; i++) {
        m <<= 1;
        k++;
    }
    if (m < FX_Q30) {
        *e = 1; /* under 1/256 isn't a pressure a rocket is ever gonna see */
        return 0;
    }
    /* which segment we're in, and how far into it (t in [0, 1), Q30). the
     * segments are 2^25 wide in Q30 (so 1/32 each), which means this is just
     * slicing off bits */
    const int64_t off = m - FX_Q30;
    const int idx = (int)(off >> 25);
    const int64_t t = (off & (((int64_t)1 << 25) - 1)) << 5;
    const int64_t t2 = fx_md(e, t, t, FX_Q30);
    const int64_t t3 = fx_md(e, t2, t, FX_Q30);
    /* the Hermite basis */
    const int64_t h00 = 2 * t3 - 3 * t2 + FX_Q30;
    const int64_t h10 = t3 - 2 * t2 + t;
    const int64_t h01 = -2 * t3 + 3 * t2;
    const int64_t h11 = t3 - t2;
    int64_t p = fx_md(e, h00, fx_pow_y[idx], FX_Q30);
    p = fx_add(e, p, fx_md(e, h10, fx_pow_d[idx], FX_Q30));
    p = fx_add(e, p, fx_md(e, h01, fx_pow_y[idx + 1], FX_Q30));
    p = fx_add(e, p, fx_md(e, h11, fx_pow_d[idx + 1], FX_Q30));
    return fx_md(e, p, fx_pow_octave[k], FX_Q30);
}

/* the chance a normal estimate is really below zero. that's the area of the
 * bell curve left of 0, which is Q(z) (the upper tail) at z = x / s when
 * x > 0, and 1 - Q(|z|) when x < 0. Q comes from a table in 1/32 steps of z
 * with straight lines in between, which is good to about 30 ppm. */
int32_t fx_p_below_zero_ppm(fx_err *e, int64_t x, int64_t s)
{
    if (s <= 0) {
        return (x < 0) ? FX_PPM : 0;
    }
    const int64_t ax = fx_abs(e, x);
    /* past 7 sigma the tail is under 2 parts per billion, so just call it 0.
     * (this also stops z below from overflowing when s is tiny) */
    if (ax >= fx_mul(e, s, 8)) {
        return (*e != 0) ? 0 : ((x < 0) ? FX_PPM : 0);
    }
    /* z * 32 in Q20. the integer part picks the table entry, and the rest is
     * how far we are to the next one */
    const int64_t z = fx_md(e, ax, (int64_t)FX_TAIL_STEP << 20, s);
    const int64_t idx = z >> 20;
    int64_t tail_ppb = 0;
    if (idx < FX_TAIL_N - 1) {
        const int64_t frac = z & (((int64_t)1 << 20) - 1);
        const int64_t a = fx_tail_ppb[idx];
        const int64_t b = fx_tail_ppb[idx + 1];
        tail_ppb = a + fx_md(e, b - a, frac, (int64_t)1 << 20);
    }
    const int64_t tail_ppm = fx_div(e, tail_ppb, 1000);
    const int64_t p = (x < 0) ? FX_PPM - tail_ppm : tail_ppm;
    return (*e != 0) ? 0 : (int32_t)p;
}

/* 1 - cos x = x^2/2! - x^4/4! + x^6/6! - ..., which converges pretty fast
 * all the way up to 90 degrees (the 11th term is under 1e-9) */
int64_t fx_one_minus_cos_mdeg(fx_err *e, int32_t mdeg)
{
    if (mdeg < 0 || mdeg > 90000) {
        *e = 1;
        return 0;
    }
    const int64_t x = fx_md(e, mdeg, PI_Q30, 180000);
    const int64_t x2 = fx_md(e, x, x, FX_Q30);
    int64_t term = fx_div(e, x2, 2);
    int64_t sum = term;
    for (int k = 1; k < 12; k++) {
        term = -fx_md(e, term, x2, FX_Q30 * (2 * k + 1) * (2 * k + 2));
        sum = fx_add(e, sum, term);
    }
    return sum;
}
