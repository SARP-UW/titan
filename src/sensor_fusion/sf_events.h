/* sf_events.h -- flight stage detection
 *
 *   SAFE -> ARMED -> BOOST -> COAST -> DESCENT -> LANDED
 *
 * an event is a transition, which means it only happens once. like, velocity is zero
 * on the pad and after landing too, but apogee can only get called from COAST,
 * and COAST can only be reached from BOOST. every transition needs its
 * condition to hold for a while (persistence), apogee needs 2 of 3 votes, and
 * each step has a backstop so one dead sensor can't break the whole thing.
 *
 * each event saves two times:
 *   t_detect  when we were sure (what a deployment decision would use)
 *   t_est     when it actually started, looking back (what analysis uses)
 *
 * units: time in us, accelerations in um/s^2, heights in um, velocities in um/s.
 */
#ifndef SF_SF_EVENTS_H
#define SF_SF_EVENTS_H

#include <stdint.h>

#include "sf_common.h"

typedef enum {
    SF_PHASE_SAFE = 0,
    SF_PHASE_ARMED,
    SF_PHASE_BOOST,
    SF_PHASE_COAST,
    SF_PHASE_DESCENT,
    SF_PHASE_LANDED
} sf_phase;

typedef enum {
    SF_EV_LAUNCH = 0,
    SF_EV_BURNOUT,
    SF_EV_APOGEE,
    SF_EV_LANDING,
    SF_EV_COUNT
} sf_event_id;

/* why apogee got called (bit mask), any two of the three */
#define SF_APO_VOTE_FILTER 1u  /* the filter's confident v < 0 */
#define SF_APO_VOTE_BARO 2u    /* baro height dropped below its peak */
#define SF_APO_VOTE_TIMER 4u   /* we're past the latest apogee could possibly be */

typedef struct {
    int64_t launch_accel;        /* nose-axis accel above what it read on the pad, um/s^2 */
    int64_t launch_hold_us;      /* ...held this long */
    int64_t launch_height;       /* the baro has to confirm this much climb, um */
    int64_t launch_window_us;    /* ...within this long after the accel trigger */
    int64_t burnout_hold_us;     /* nose-axis accel <= 0, held this long */
    int64_t max_boost_us;        /* backstop: the longest the burn could possibly be */
    int64_t apogee_sigmas_milli; /* filter vote: v + k sigma_v < 0, k x1000 */
    int64_t apogee_hold_us;      /* ...held this long */
    int64_t apogee_drop;         /* baro vote: this far below the peak, um */
    int64_t apogee_timer_pad_us; /* timer vote: burnout + v/g + this */
    int64_t land_accel_tol;      /* | |f| - g | under this, um/s^2 */
    int64_t land_height_tol;     /* baro height steady within this, um */
    int64_t land_hold_us;        /* ...all of it held this long */
} sf_ev_config;

typedef struct {
    int64_t t_us;
    int64_t f_axial;     /* specific force along the nose, um/s^2 */
    int64_t f_norm;      /* its magnitude, um/s^2 */
    int64_t g_axial;     /* f_axial measured on the pad */
    int64_t g_norm;      /* f_norm measured on the pad */
    int64_t h;           /* estimated height above the pad, um */
    int64_t v;           /* estimated vertical velocity, um/s */
    int64_t sigma_v;     /* its 1-sigma, um/s */
    int64_t baro_h;      /* smoothed raw baro height, um (doesn't depend on the filter at all) */
    int baro_ok;         /* 0 while the baro's locked out or still refilling */
    int imu_ok;          /* 0 once the IMU's determined to be ded. then f_axial and f_norm mean nothing,
     * and launch, burnout and landing get by without them */
} sf_ev_input;

typedef struct {
    int occurred;
    int64_t t_detect_us;  /* when we were sure */
    int64_t t_est_us;     /* when it actually started, looking back */
    int64_t h;            /* estimated height at t_est, um */
    unsigned votes;       /* apogee only: which SF_APO_VOTE_* agreed */
    int by_timeout;       /* burnout only: called by the max-burn backstop */
} sf_event;

typedef struct {
    sf_ev_config cfg;
    sf_phase phase;
    sf_event ev[SF_EV_COUNT];
    int64_t run_start_us;
    int64_t trigger_us;
    int64_t phase_start_us;
    int64_t v_burnout;
    int64_t h_peak;
    int64_t t_peak_us;
    int64_t baro_peak;
    int has_baro_peak;    /* 0 until baro_peak has a real value (we can't start it at -infinity) */
    int64_t apo_run_us;
    int64_t land_ref_h;
    int imu_was_ok;
} sf_events;

void sf_ev_config_default(sf_ev_config *cfg);
sf_status sf_events_init(sf_events *e, const sf_ev_config *cfg);
sf_status sf_events_arm(sf_events *e, int64_t t_us);
sf_status sf_events_step(sf_events *e, const sf_ev_input *in);

#endif
