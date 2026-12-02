#include "sf_titan.h"

#include <stddef.h>

#include "fx.h"

/* todo: fill in when imu.c is ready
 * the range imu.c sets the ICM-42686 to, and which way each IMU sits on the
 * board compared to the rocket */
#define SF_TITAN_ACCEL_FS_G 0
#define SF_TITAN_GYRO_FS_MDPS 0
#define SF_TITAN_AXES_IMU1 {0, 0, 0}
#define SF_TITAN_AXES_IMU2 {0, 0, 0}

// unsure if this loop changes
#define TITAN_LOOP_MHZ 10000
#define TITAN_CPU_MHZ 480

#define COUNTS_FS 32768LL               /* 16-bit readings, so full scale is 32768 counts */
#define CLIP_COUNTS 32767               /* a reading this big is the end of the range */
#define URAD_PER_MDEG_E7 174532925LL    /* one thousandth of a degree is 17.4532925 urad */

// todo mbar to pa when/if fixed in titan
#define P_MBAR_MAX 1200U
#define P_MAX_PA 120000U

void sf_titan_config_default(sf_titan_config *cfg)
{
    static const int8_t axes[SF_TITAN_N_IMU][3] = {SF_TITAN_AXES_IMU1, SF_TITAN_AXES_IMU2};
    if (cfg == NULL) {
        return;
    }
    sf_config_default(&cfg->sf);
    cfg->sf.imu_rate_mhz = TITAN_LOOP_MHZ;
    cfg->sf.baro_rate_mhz = TITAN_LOOP_MHZ;
    cfg->accel_fs_g = SF_TITAN_ACCEL_FS_G;
    cfg->gyro_fs_mdps = SF_TITAN_GYRO_FS_MDPS;
    for (int i = 0; i < SF_TITAN_N_IMU; i++) {
        for (int j = 0; j < 3; j++) {
            cfg->axes[i][j] = axes[i][j];
        }
    }
    cfg->cpu_mhz = TITAN_CPU_MHZ;
}

static int accel_fs_ok(int32_t g)
{
    return g == 4 || g == 8 || g == 16 || g == 32;
}

static int gyro_fs_ok(int32_t mdps)
{
    static const int32_t ok[8] = {31250, 62500, 125000, 250000, 500000, 1000000, 2000000, 4000000};
    for (int i = 0; i < 8; i++) {
        if (mdps == ok[i]) {
            return 1;
        }
    }
    return 0;
}

/* each entry is +-1, +-2 or +-3, and each chip axis shows up one time */
static int axes_ok(const int8_t a[3])
{
    int seen = 0;
    for (int j = 0; j < 3; j++) {
        const int k = (a[j] < 0) ? -a[j] : a[j];
        if (k < 1 || k > 3) {
            return 0;
        }
        seen |= 1 << k;
    }
    return seen == 0xE;
}

sf_status sf_titan_init(sf_titan_t *t, const sf_titan_config *cfg, uint32_t cycles)
{
    static const sf_titan_counts zero;
    SF_REQUIRE(t != NULL && cfg != NULL, SF_ERR_ARG);
    t->ready = 0;
    SF_REQUIRE(accel_fs_ok(cfg->accel_fs_g) && gyro_fs_ok(cfg->gyro_fs_mdps), SF_ERR_ARG);
    for (int i = 0; i < SF_TITAN_N_IMU; i++) {
        SF_REQUIRE(axes_ok(cfg->axes[i]), SF_ERR_ARG);
    }
    SF_REQUIRE(cfg->cpu_mhz >= 1 && cfg->cpu_mhz <= 2000, SF_ERR_ARG);
    t->cfg = *cfg;
    t->cfg.sf.accel_range_mg = cfg->accel_fs_g * 1000; /* we know the range, so use it */
    SF_TRY(sf_init(&t->sf, &t->cfg.sf));
    t->last_cycles = cycles;
    t->cycles = 0;
    t->last_imu_us = 0;
    t->counts = zero;
    t->ready = 1;
    return SF_OK;
}

/* the counter is 32 bits at 480 MHz, so it wraps every 8.9 s. adding up the
 * differences (which wrap the right way in unsigned math) gives a 64-bit
 * count that never wraps, as long as its called at least once per wrap.
 * the loop runs 10 times a second, so that's 89 loops of margin */
static void clock_update(sf_titan_t *t, uint32_t cycles)
{
    const uint32_t delta = cycles - t->last_cycles;
    t->cycles += (int64_t)delta;
    t->last_cycles = cycles;
}

int64_t sf_titan_time_us(const sf_titan_t *t)
{
    fx_err e = 0;
    if (t == NULL || !t->ready) {
        return -1;
    }
    const int64_t us = fx_div(&e, t->cycles, t->cfg.cpu_mhz);
    return (e != 0) ? -1 : us;
}

sf_status sf_titan_arm_at(sf_titan_t *t, uint32_t cycles)
{
    SF_REQUIRE(t != NULL && t->ready, SF_ERR_ARG);
    clock_update(t, cycles);
    return sf_arm(&t->sf, sf_titan_time_us(t));
}

/* one IMU's counts to the rocket's axes in um/s^2 and urad/s */
static void imu_convert(fx_err *e, const sf_titan_t *t, int i, const sf_titan_imu_raw *r,
                        int64_t acc[3], int64_t gyr[3])
{
    const int64_t a_scale = (int64_t)t->cfg.accel_fs_g * FX_G0_UMS2;
    for (int j = 0; j < 3; j++) {
        const int8_t ax = t->cfg.axes[i][j];
        const int k = ((ax < 0) ? -ax : ax) - 1;
        const int64_t sign = (ax < 0) ? -1 : 1;
        acc[j] = sign * fx_md(e, r->accel[k], a_scale, COUNTS_FS);
        gyr[j] = sign * fx_md(e, (int64_t)r->gyro[k] * t->cfg.gyro_fs_mdps, URAD_PER_MDEG_E7,
                              COUNTS_FS * 10000000LL);
    }
}

sf_status sf_titan_convert(const sf_titan_t *t, int i, const sf_titan_imu_raw *r, int64_t acc[3],
                            int64_t gyr[3])
{
    fx_err e = 0;
    SF_REQUIRE(t != NULL && r != NULL && acc != NULL && gyr != NULL, SF_ERR_ARG);
    SF_REQUIRE(t->ready && i >= 0 && i < SF_TITAN_N_IMU, SF_ERR_ARG);
    imu_convert(&e, t, i, r, acc, gyr);
    return (e != 0) ? SF_ERR_NUMERIC : SF_OK;
}

static int clipped(const sf_titan_imu_raw *r)
{
    for (int j = 0; j < 3; j++) {
        if (r->accel[j] >= CLIP_COUNTS || r->accel[j] <= -CLIP_COUNTS) {
            return 1;
        }
    }
    return 0;
}

static int too_low(const int64_t acc[3])
{
    const int64_t n2 = acc[0] * acc[0] + acc[1] * acc[1] + acc[2] * acc[2];
    return n2 < SF_IMU_DEAD_UMS2 * SF_IMU_DEAD_UMS2;
}

// averaging imus
static int pick_imus(const sf_titan_imu_raw imu[SF_TITAN_N_IMU], const int ok[SF_TITAN_N_IMU],
                     const int good[SF_TITAN_N_IMU], int use[SF_TITAN_N_IMU])
{
    int any_good = 0;
    int n = 0;
    for (int i = 0; i < SF_TITAN_N_IMU; i++) {
        any_good |= good[i];
    }
    for (int i = 0; i < SF_TITAN_N_IMU; i++) {
        use[i] = any_good ? good[i] : ok[i];
    }
    for (int i = 0; i < SF_TITAN_N_IMU; i++) {
        if (use[i] && clipped(&imu[i])) {
            for (int k = 0; k < SF_TITAN_N_IMU; k++) {
                use[k] = (k == i);
            }
            break;
        }
    }
    for (int i = 0; i < SF_TITAN_N_IMU; i++) {
        n += use[i];
    }
    return n;
}

static sf_status step_imu(sf_titan_t *t, int64_t now, const sf_titan_imu_raw imu[SF_TITAN_N_IMU])
{
    fx_err e = 0;
    int64_t acc[SF_TITAN_N_IMU][3] = {{0}};
    int64_t gyr[SF_TITAN_N_IMU][3] = {{0}};
    int ok[SF_TITAN_N_IMU] = {0};
    int good[SF_TITAN_N_IMU] = {0};
    int use[SF_TITAN_N_IMU] = {0};
    const int pad = sf_on_pad(&t->sf);
    for (int i = 0; i < SF_TITAN_N_IMU; i++) {
        if (!imu[i].ok) {
            t->counts.imu_read_errors[i]++;
            continue;
        }
        imu_convert(&e, t, i, &imu[i], acc[i], gyr[i]);
        ok[i] = 1;
        good[i] = !(pad && too_low(acc[i]));
        t->counts.imu_impossible[i] += !good[i];
    }
    SF_REQUIRE(e == 0, SF_ERR_NUMERIC);
    const int n = pick_imus(imu, ok, good, use);
    if (n == 0) {
        /* nothing to give it. if that keeps going, the IMU's dead */
        t->counts.no_imu++;
        return (now - t->last_imu_us >= SF_IMU_DEAD_HOLD_US) ? sf_imu_dead(&t->sf, now) : SF_OK;
    }
    sf_imu_sample s;
    s.t_us = now;
    for (int j = 0; j < 3; j++) {
        int64_t sa = 0, sg = 0;
        for (int i = 0; i < SF_TITAN_N_IMU; i++) {
            sa += use[i] ? acc[i][j] : 0;
            sg += use[i] ? gyr[i][j] : 0;
        }
        s.accel[j] = (int32_t)fx_div(&e, sa, n); /* each one's under 3.2e8, so it fits */
        s.gyro[j] = (int32_t)fx_div(&e, sg, n);
    }
    SF_REQUIRE(e == 0, SF_ERR_NUMERIC);
    for (int i = 0; i < SF_TITAN_N_IMU; i++) {
        t->counts.imu_used[i] += use[i];
    }
    t->last_imu_us = now;
    return sf_imu(&t->sf, &s);
}

static sf_status step_baro(sf_titan_t *t, int64_t now, const sf_titan_baro_raw baro[SF_TITAN_N_BARO])
{
    fx_err e = 0;
    int64_t sum = 0;
    int n = 0;
    for (int i = 0; i < SF_TITAN_N_BARO; i++) {
        const uint32_t p = baro[i].pressure_pa;
        if (!baro[i].ok) {
            t->counts.baro_read_errors[i]++;
        } else if (p <= P_MBAR_MAX) {
            t->counts.baro_mbar[i]++; /* still mbar, so the driver isn't fixed yet */
        } else if (p > P_MAX_PA) {
            t->counts.baro_out_of_range[i]++;
        } else {
            sum += (int64_t)p;
            n++;
            t->counts.baro_used[i]++;
        }
    }
    if (n == 0) {
        t->counts.no_baro++;
        return SF_OK;
    }
    const sf_baro_sample s = {now, (int32_t)fx_div(&e, sum, n)};
    SF_REQUIRE(e == 0, SF_ERR_NUMERIC);
    return sf_baro(&t->sf, &s);
}

sf_status sf_titan_step_at(sf_titan_t *t, uint32_t cycles,
                            const sf_titan_imu_raw imu[SF_TITAN_N_IMU],
                            const sf_titan_baro_raw baro[SF_TITAN_N_BARO])
{
    SF_REQUIRE(t != NULL && imu != NULL && baro != NULL, SF_ERR_ARG);
    SF_REQUIRE(t->ready, SF_ERR_ARG);
    t->counts.steps++;
    clock_update(t, cycles);
    const int64_t now = sf_titan_time_us(t);
    SF_REQUIRE(now >= 0, SF_ERR_NUMERIC);
    /* IMU first, then baro, both at the same time. a baro reading the gate
     * turns down isn't an error, so that one doesn't count */
    const sf_status si = step_imu(t, now, imu);
    const sf_status sb = step_baro(t, now, baro);
    const sf_status st = (si != SF_OK) ? si : sb;
    if (st != SF_OK && st != SF_REJECTED) {
        t->counts.step_errors++;
    }
    return st;
}
