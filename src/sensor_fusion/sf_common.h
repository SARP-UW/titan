/* sf_common.h -- the stuff every file shares: status codes, size limits, and
 * the check macros.
 *
 */
#ifndef SF_COMMON_H
#define SF_COMMON_H

typedef enum {
    SF_OK = 0,
    SF_ERR_ARG,      /* bad input: NULL, a size out of range, or two pointers to the same thing */
    SF_ERR_NUMERIC,  /* the math went bad: not finite, not positive-definite, or dividing by ~0 */
    SF_REJECTED      /* the measurement failed the chi-squared gate. not a fault, just turned down */
} sf_status;

/* if `cond` is false, return `err` from whatever function we're in. */
#define SF_REQUIRE(cond, err) \
    do {                      \
        if (!(cond)) {        \
            return (err);     \
        }                     \
    } while (0)

/* run something that returns an sf_status, and if it failed, pass that right
 * back up to whoever called sf. */
#define SF_TRY(expr)                     \
    do {                                 \
        const sf_status sf_try_ = (expr); \
        if (sf_try_ != SF_OK) {          \
            return sf_try_;              \
        }                                \
    } while (0)

#endif
