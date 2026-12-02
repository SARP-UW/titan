#include "sf_events.h"

#include <stddef.h>

#include "fx.h"

void sf_ev_config_default(sf_ev_config *cfg)
{
    if (cfg == NULL) {
        return;
    }
    cfg->launch_accel = 24525000LL;        /* 2.5 x 9.81 m/s^2 */
    cfg->launch_hold_us = 100000;
    cfg->launch_height = 10000000LL;       /* 10 m */
    cfg->launch_window_us = 2000000;
    cfg->burnout_hold_us = 50000;
    cfg->max_boost_us = 30000000;
    cfg->apogee_sigmas_milli = 2000;
    cfg->apogee_hold_us = 100000;
    cfg->apogee_drop = 3000000LL;          /* 3 m */
    cfg->apogee_timer_pad_us = 2000000;
    cfg->land_accel_tol = 500000LL;        /* 0.5 m/s^2 */
    cfg->land_height_tol = 2000000LL;      /* 2 m */
    cfg->land_hold_us = 5000000;
}

sf_status sf_events_init(sf_events *e, const sf_ev_config *cfg)
{
    SF_REQUIRE(e != NULL && cfg != NULL, SF_ERR_ARG);
    SF_REQUIRE(cfg->launch_hold_us >= 0 && cfg->burnout_hold_us >= 0, SF_ERR_ARG);
    SF_REQUIRE(cfg->apogee_hold_us >= 0 && cfg->land_hold_us >= 0, SF_ERR_ARG);
    SF_REQUIRE(cfg->apogee_sigmas_milli >= 0 && cfg->apogee_sigmas_milli < 100000, SF_ERR_ARG);
    e->cfg = *cfg;
    e->phase = SF_PHASE_SAFE;
    for (int i = 0; i < SF_EV_COUNT; i++) {
        e->ev[i].occurred = 0;
        e->ev[i].t_detect_us = -1;
        e->ev[i].t_est_us = -1;
        e->ev[i].h = 0;
        e->ev[i].votes = 0u;
        e->ev[i].by_timeout = 0;
    }
    e->run_start_us = -1;
    e->trigger_us = -1;
    e->phase_start_us = -1;
    e->v_burnout = 0;
    e->h_peak = INT64_MIN;
    e->t_peak_us = -1;
    e->baro_peak = 0;
    e->has_baro_peak = 0;
    e->apo_run_us = -1;
    e->land_ref_h = 0;
    e->imu_was_ok = 1;
    return SF_OK;
}

sf_status sf_events_arm(sf_events *e, int64_t t_us)
{
    SF_REQUIRE(e != NULL, SF_ERR_ARG);
    SF_REQUIRE(e->phase == SF_PHASE_SAFE, SF_ERR_ARG);
    e->phase = SF_PHASE_ARMED;
    e->phase_start_us = t_us;
    return SF_OK;
}

/* keeps track of how long `cond` has held. gives back when the run started, or -1 */
static int64_t persist(int64_t *run_start, int cond, int64_t t_us)
{
    if (!cond) {
        *run_start = -1;
        return -1;
    }
    if (*run_start < 0) {
        *run_start = t_us;
    }
    return *run_start;
}

static void record(sf_events *e, sf_event_id id, int64_t t_detect, int64_t t_est, int64_t h)
{
    e->ev[id].occurred = 1;
    e->ev[id].t_detect_us = t_detect;
    e->ev[id].t_est_us = t_est;
    e->ev[id].h = h;
}

static void enter(sf_events *e, sf_phase p, int64_t t_us)
{
    e->phase = p;
    e->phase_start_us = t_us;
    e->run_start_us = -1;
}

/* ARMED: accel along the nose, and then the baro has to see a climb too */
static void step_armed(sf_events *e, const sf_ev_input *in)
{
    if (!in->imu_ok) {
        /* no accel to trigger on, so the baro climb alone has to do it. it's
         * held just like the accel trigger, so one noisy reading wont trigger launch */
        const int up = in->baro_ok && in->baro_h > e->cfg.launch_height;
        const int64_t r = persist(&e->run_start_us, up, in->t_us);
        if (r >= 0 && in->t_us - r >= e->cfg.launch_hold_us) {
            record(e, SF_EV_LAUNCH, in->t_us, r, 0);
            enter(e, SF_PHASE_BOOST, r);
        }
        return;
    }
    const int hot = (in->f_axial - in->g_axial) > e->cfg.launch_accel;
    const int64_t run = persist(&e->run_start_us, hot, in->t_us);
    if (run >= 0 && e->trigger_us < 0 && in->t_us - run >= e->cfg.launch_hold_us) {
        e->trigger_us = run;
    }
    if (e->trigger_us < 0) {
        return;
    }
    if (in->baro_h > e->cfg.launch_height) {
        record(e, SF_EV_LAUNCH, in->t_us, e->trigger_us, 0);
        enter(e, SF_PHASE_BOOST, e->trigger_us);
        e->trigger_us = -1;
    } else if (in->t_us - e->trigger_us > e->cfg.launch_window_us) {
        e->trigger_us = -1; /* just a bump on the pad, not a launch */
    }
}

/* BOOST: thrust ends when drag takes over, so the nose-axis force goes from
 * positive to negative. it can still be big (drag at speed is big g),
 * which is why we look at the sign and not |f| */
static void step_boost(sf_events *e, const sf_ev_input *in)
{

    const int64_t run = persist(&e->run_start_us, in->imu_ok && in->f_axial <= 0, in->t_us);
    const int held = run >= 0 && in->t_us - run >= e->cfg.burnout_hold_us;
    const int timeout = in->t_us - e->ev[SF_EV_LAUNCH].t_est_us > e->cfg.max_boost_us;
    if (!held && !timeout) {
        return;
    }
    const int64_t t_est = held ? run : in->t_us;
    record(e, SF_EV_BURNOUT, in->t_us, t_est, in->h);
    e->ev[SF_EV_BURNOUT].by_timeout = !held;
    e->v_burnout = in->v;
    enter(e, SF_PHASE_COAST, t_est);
    e->h_peak = in->h;
    e->t_peak_us = in->t_us;
    e->baro_peak = in->baro_h;
    e->has_baro_peak = in->baro_ok;
    e->apo_run_us = -1;
}

/* COAST: apogee when two of three independent signs agree */
static void step_coast(sf_events *e, const sf_ev_input *in)
{
    fx_err err = 0;
    unsigned votes = 0u;
    if (in->h > e->h_peak) {
        e->h_peak = in->h;
        e->t_peak_us = in->t_us;
    }
    /* only track the baro peak while the baro's trustworthy. otherwise a
     * transonic spike sets a fake peak, the baro vote is stuck "on" for the
     * rest of coast, and apogee really only needs 1 vote */
    if (in->baro_ok && (!e->has_baro_peak || in->baro_h > e->baro_peak)) {
        e->baro_peak = in->baro_h;
        e->has_baro_peak = 1;
    }
    const int64_t margin = fx_md(&err, in->sigma_v, e->cfg.apogee_sigmas_milli, 1000);
    const int falling = err == 0 && in->v + margin < 0;
    const int64_t run = persist(&e->apo_run_us, falling, in->t_us);
    if (run >= 0 && in->t_us - run >= e->cfg.apogee_hold_us) {
        votes |= SF_APO_VOTE_FILTER;
    }
    if (in->baro_ok && e->has_baro_peak && e->baro_peak - in->baro_h >= e->cfg.apogee_drop) {
        votes |= SF_APO_VOTE_BARO;
    }
    /* with no drag, v/g is the time to apogee, and drag only makes it shorter */
    const int64_t vb = (e->v_burnout > 0) ? e->v_burnout : 0;
    const int64_t t_max_us = fx_md(&err, vb, FX_US_PER_S, in->g_norm) + e->cfg.apogee_timer_pad_us;
    if (err == 0 && in->t_us - e->ev[SF_EV_BURNOUT].t_detect_us > t_max_us) {
        votes |= SF_APO_VOTE_TIMER;
    }
    const int count = (int)(votes & 1u) + (int)((votes >> 1) & 1u) + (int)((votes >> 2) & 1u);
    if (count >= 2) {
        record(e, SF_EV_APOGEE, in->t_us, e->t_peak_us, e->h_peak);
        e->ev[SF_EV_APOGEE].votes = votes;
        enter(e, SF_PHASE_DESCENT, in->t_us);
    }
}

/* DESCENT: landed when the accel reads a steady 1 g and the baro height
 * stops changing, for a while. steady height over 5 s already means we're not
 * moving, so there's no separate speed check. height near 0 isn't needed
 * either, cuz we can land above or below the pad. with a dead IMU the steady
 * baro has to be enough on its own */
static void step_descent(sf_events *e, const sf_ev_input *in)
{
    const int still = !in->imu_ok || fx_iabs(in->f_norm - in->g_norm) < e->cfg.land_accel_tol;
    if (still && e->run_start_us < 0) {
        e->land_ref_h = in->baro_h;
    }
    const int steady = fx_iabs(in->baro_h - e->land_ref_h) < e->cfg.land_height_tol;
    const int64_t run = persist(&e->run_start_us, still && steady, in->t_us);
    if (run >= 0 && in->t_us - run >= e->cfg.land_hold_us) {
        record(e, SF_EV_LANDING, in->t_us, run, in->h);
        enter(e, SF_PHASE_LANDED, run);
    }
}

/* everything gets checked to be in a sane range first, so the plain + and -
 * in the steps above can't overflow. these limits are way past anything
 * physical (1000 km, 100 km/s, 1000 g) */
#define LIM_POS 1000000000000LL     /* um */
#define LIM_VEL 100000000000LL      /* um/s */
#define LIM_ACC 10000000000LL       /* um/s^2 */
#define LIM_T   ((int64_t)1 << 60)

static int within(int64_t x, int64_t lim)
{
    return x > -lim && x < lim;
}

sf_status sf_events_step(sf_events *e, const sf_ev_input *in)
{
    SF_REQUIRE(e != NULL && in != NULL, SF_ERR_ARG);
    SF_REQUIRE(in->t_us >= 0 && in->t_us < LIM_T, SF_ERR_ARG);
    SF_REQUIRE(within(in->f_axial, LIM_ACC) && within(in->f_norm, LIM_ACC), SF_ERR_NUMERIC);
    SF_REQUIRE(within(in->g_axial, LIM_ACC) && in->g_norm > 1000000 && in->g_norm < LIM_ACC,
               SF_ERR_NUMERIC);
    SF_REQUIRE(within(in->h, LIM_POS) && within(in->baro_h, LIM_POS), SF_ERR_NUMERIC);
    SF_REQUIRE(within(in->v, LIM_VEL) && in->sigma_v >= 0 && in->sigma_v < LIM_VEL, SF_ERR_NUMERIC);
    if (!in->imu_ok && e->imu_was_ok) {
        e->run_start_us = -1;
        e->trigger_us = -1;
    }
    e->imu_was_ok = in->imu_ok;
    switch (e->phase) {
    case SF_PHASE_ARMED: step_armed(e, in); break;
    case SF_PHASE_BOOST: step_boost(e, in); break;
    case SF_PHASE_COAST: step_coast(e, in); break;
    case SF_PHASE_DESCENT: step_descent(e, in); break;
    case SF_PHASE_SAFE:
    case SF_PHASE_LANDED:
    default: break;
    }
    return SF_OK;
}
