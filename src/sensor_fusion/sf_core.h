/* sf_core.h -- the bits sf.c, sf_imu.c, sf_baro.c and sf_log.c share with each
 * other.
 */
#ifndef SF_SF_CORE_H
#define SF_SF_CORE_H

#include <stdint.h>

#include "fx.h"
#include "sf.h"

/* the pad calibration's running means */
void sf_stat_reset(sf_stat *s);
void sf_stat_add(sf_stat *s, int64_t x);
/* the mean, times `scale` (so the pressure mean can keep its fractions) */
int64_t sf_stat_mean(fx_err *e, const sf_stat *s, int64_t scale);

/* the last few baro heights averaged, um. the event votes use this, so it
 * doesn't depend on the filter at all */
int64_t sf_baro_smoothed(const sf_t *sf);

/* start the filter once we're armed and the pad calibration has enough data */
sf_status sf_try_start(sf_t *sf, int64_t t_us);

/* run the flight phase machine one step with what we know right now */
sf_status sf_run_events(sf_t *sf, int64_t t_us);

/* count a step that failed, and remember when and why */
void sf_note_fault(sf_t *sf, int64_t t_us, sf_status st);

/* P(v < 0) in ppm, or -1 if the math didn't work out */
int32_t sf_p_descending(const sf_t *sf);

#endif
