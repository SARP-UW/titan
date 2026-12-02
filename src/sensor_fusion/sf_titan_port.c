/* sf_titan_port.c -- the on-board part of the glue
 *
 * using the Cortex-M7's cycle counter (DWT_CYCCNT) as a clock. unsure if this is best practice
 * it doesn't touch anything titan uses. it's just a counter that runs on
 * its own, no interrupts, and we read it to get a better timestamp
 *
 * on the laptop for testing there's no counter like that, so there it's just a plain
 * variable the tests set (sf_titan_fake_cycles).
 */
#include <stddef.h>

#include "sf_titan.h"

#if defined(__arm__)

/* the registers, from the ARMv7-M architecture manual */
#define SF_DEMCR (*(volatile uint32_t *)0xE000EDFCu)      /* debug exception and monitor control */
#define SF_DWT_CTRL (*(volatile uint32_t *)0xE0001000u)
#define SF_DWT_CYCCNT (*(volatile uint32_t *)0xE0001004u)
#define SF_DWT_LAR (*(volatile uint32_t *)0xE0001FB0u)    /* lock access, the M7 needs this unlocked */
#define SF_DEMCR_TRCENA (1u << 24)                         /* turns the DWT block on */
#define SF_DWT_CYCCNTENA 1u                                /* starts the counter */
#define SF_DWT_UNLOCK 0xC5ACCE55u

static uint32_t read_cycles(void)
{
    return SF_DWT_CYCCNT;
}

/* turn it on, then check it's actually counting. if it isn't (some other
 * chip, or it got locked), doesn't boot */
static sf_status start_counter(void)
{
    SF_DEMCR |= SF_DEMCR_TRCENA;
    SF_DWT_LAR = SF_DWT_UNLOCK;
    SF_DWT_CTRL |= SF_DWT_CYCCNTENA;
    const uint32_t a = read_cycles();
    for (volatile int i = 0; i < 100; i++) {
    }
    const uint32_t b = read_cycles();
    return (a != b) ? SF_OK : SF_ERR_NUMERIC;
}

#else

uint32_t sf_titan_fake_cycles;

static uint32_t read_cycles(void)
{
    return sf_titan_fake_cycles;
}

static sf_status start_counter(void)
{
    return SF_OK;
}

#endif

static sf_titan_t g_titan;

sf_status sf_titan_boot(void)
{
    sf_titan_config cfg;
    g_titan.ready = 0;
    sf_titan_config_default(&cfg);
    SF_TRY(start_counter());
    return sf_titan_init(&g_titan, &cfg, read_cycles());
}

sf_status sf_titan_arm(void)
{
    return sf_titan_arm_at(&g_titan, read_cycles());
}

sf_status sf_titan_step_raw(const sf_titan_imu_raw imu[SF_TITAN_N_IMU],
                             const sf_titan_baro_raw baro[SF_TITAN_N_BARO])
{
    return sf_titan_step_at(&g_titan, read_cycles(), imu, baro);
}

/* before boot works these just say "not valid" instead of failing, so titan
 * can always read them */
sf_status sf_titan_get_nav(sf_nav *out)
{
    SF_REQUIRE(out != NULL, SF_ERR_ARG);
    if (!g_titan.ready) {
        out->t_us = -1;
        out->valid = 0;
        out->h_mm = 0;
        out->sigma_h_mm = -1;
        out->v_mms = 0;
        out->sigma_v_mms = -1;
        out->a_mms2 = 0;
        out->p_descending_ppm = -1;
        out->baro_ok = 0;
        out->imu_ok = 0;
        return SF_ERR_ARG;
    }
    return sf_get_nav(&g_titan.sf, out);
}

sf_status sf_titan_get_flight(sf_flight *out)
{
    SF_REQUIRE(out != NULL, SF_ERR_ARG);
    if (!g_titan.ready) {
        out->t_us = -1;
        out->phase = SF_PHASE_SAFE;
        out->descending = 0;
        out->p_descending_ppm = -1;
        out->apogee_votes = 0u;
        for (int i = 0; i < SF_EV_COUNT; i++) {
            out->events[i] = (sf_event){0, -1, -1, 0, 0u, 0};
        }
        return SF_ERR_ARG;
    }
    return sf_get_flight(&g_titan.sf, out);
}

const sf_titan_t *sf_titan_state(void)
{
    return &g_titan;
}
