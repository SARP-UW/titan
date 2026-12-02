/* sf_log.c -- the full readout and the names, for logging and the laptop tools.
 *
 * titan doesn't call this rn. it's in its own file on purpose: titan
 * links with --gc-sections, so as long as nothing calls these, this file doesnt compile with it. once we log our numbers to
 * flash, this is what the log record gets filled from.
 */
#include <stddef.h>

#include "sf.h"
#include "sf_core.h"

sf_status sf_get(const sf_t *sf, sf_output *out)
{
    SF_REQUIRE(sf != NULL && out != NULL, SF_ERR_ARG);
    const int ok = sf->started;
    out->t_us = sf->started ? sf->vert.t_us : sf->t_imu_us;
    out->phase = sf->events.phase;
    out->valid = ok;
    out->h_um = ok ? sf->vert.h : 0;
    out->v_ums = ok ? sf->vert.v : 0;
    out->bias_ums2 = ok ? sf->vert.b : 0;
    out->a_ums2 = ok ? sf->vert.a : 0;
    out->sigma_h_um = ok ? sf_vert_sigma_h(&sf->vert) : -1;
    out->sigma_v_ums = ok ? sf_vert_sigma_v(&sf->vert) : -1;
    out->p_descending_ppm = ok ? sf_p_descending(sf) : -1;
    out->baro_h_um = sf_baro_smoothed(sf);
    out->baro_ok = sf->baro_clean >= SF_RING_N;
    out->last_nis_milli = ok ? sf->vert.last_baro.nis_milli : -1;
    for (int i = 0; i < SF_EV_COUNT; i++) {
        out->events[i] = sf->events.ev[i];
    }
    out->counts = sf->counts;
    return SF_OK;
}

const char *sf_phase_name(sf_phase p)
{
    switch (p) {
    case SF_PHASE_SAFE: return "SAFE";
    case SF_PHASE_ARMED: return "ARMED";
    case SF_PHASE_BOOST: return "BOOST";
    case SF_PHASE_COAST: return "COAST";
    case SF_PHASE_DESCENT: return "DESCENT";
    case SF_PHASE_LANDED: return "LANDED";
    default: return "UNKNOWN";
    }
}

const char *sf_event_name(sf_event_id id)
{
    switch (id) {
    case SF_EV_LAUNCH: return "launch";
    case SF_EV_BURNOUT: return "burnout";
    case SF_EV_APOGEE: return "apogee";
    case SF_EV_LANDING: return "landing";
    default: return "unknown";
    }
}
