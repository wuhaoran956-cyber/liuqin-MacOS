/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* The temperature of liuqin's USB-C connector, which the charger firmware does not measure itself: Xiaomi's system reads it and writes
 * it to the firmware (ShengChargeAuth.c), whose protection of the connector works on that value.
 *
 * The sensor is a 100 kohm thermistor (NTCG104EF104) on AMUX_THM4 of the PM8350B (SID 3), pulled up by 100 kohm and read as a ratio of
 * the ADC's range by the converter of the PMK8350 (SID 0, peripheral 0x31): channel 0x47, 200 us to settle, no averaging, decimation
 * 1360. Device tree, register layout and scaling: Xiaomi's kernel source of this tablet (liuqin.dtsi conn_therm, qcom-spmi-adc5.c
 * adc7_configure, qcom-vadc-common.c). The PMIC arbiter is BootResetCore.h's; only the converter's own registers are written, and only
 * when its write channel belongs to this side. Pure register code: scripts/check-charge-auth.py runs it against a model. */
#ifndef LIUQIN_CONNECTOR_TEMP_H
#define LIUQIN_CONNECTOR_TEMP_H
#include "BoardClock.h"

enum {
    CT_PPID = 0x031, CT_STATUS = 0x08, CT_SID_SELECT = 0x40, CT_PARAMETERS = 0x42, CT_REQUEST = 0x47, CT_DATA = 0x50,
    CT_SID = 3, CT_CHANNEL = 0x47, CT_SETTLE_200US = 2, CT_RATIO = 1 << 4 | 2 << 2 /* ratiometric calibration, decimation 1360 */,
    CT_FULL_SCALE = 0x4000, CT_PULL_UP = 100000
};
/* Results; 1 and 2 are the arbiter's own failures (br_wait). */
enum {CT_OK = 0, CT_BUSY = 3, CT_FAULT = 4, CT_OPEN = 5, CT_SHORT = 6, CT_NOT_OWNER = 7, CT_NO_ARBITER = 8};

struct ct_adc {
    struct br_arbiter arbiter;
    volatile uint32_t *obs;       /* the observer base */
    volatile uint32_t *channel;   /* the converter's own write channel */
    int apid;
};

/* Four registers in one transfer, the first in the low byte; bytes: how many of them. */
static inline int ct_write(const struct ct_adc *c, uint8_t reg, unsigned bytes, uint32_t value)
{
    c->channel[BR_WDATA0 / 4] = value;
    BC_COMMAND(c->channel, br_cmd(BR_OP_EXT_WRITEL, reg, (uint8_t)(bytes - 1)));
    return br_wait(c->channel);
}

/* Asks for one conversion. It is done some 15 ms later; ct_read tells. */
static inline int ct_start(const struct ct_adc *c)
{
    uint32_t sid = 0, parameters = 0;
    int rc = bc_read(c->obs, &c->arbiter, c->apid, CT_SID_SELECT, 1, &sid);
    if (!rc) rc = ct_write(c, CT_SID_SELECT, 1, (sid & 0xf0u) | CT_SID);
    if (!rc) rc = bc_read(c->obs, &c->arbiter, c->apid, CT_PARAMETERS, 4, &parameters);
    if (rc) return rc;
    /* calibration and decimation; average of 1; the channel; the time to settle */
    parameters = (parameters & 0xf000f883u) | CT_RATIO | (uint32_t)CT_CHANNEL << 16 | (uint32_t)CT_SETTLE_200US << 24;
    rc = ct_write(c, CT_PARAMETERS, 4, parameters);
    return rc ? rc : ct_write(c, CT_REQUEST, 1, 0x80);
}

/* The thermistor's temperature in thousandths of a degree for a converter reading: its curve at every fourth degree, straight lines
 * between, which reads at most 0.1 degree high. A missing or shorted sensor is no temperature. */
static inline int ct_millidegrees(uint32_t code, int *temperature)
{
    static const uint32_t ohms[] = {
        4250657, 3217867, 2454218, 1885232, 1458147, 1135290, 889550, 701271, 556100, 443480, 355598, 286630, 232209, 189040, 154622,
        127046, 104848, 86897, 72316, 60423, 50681, 42670, 36057, 30577, 26020, 22216, 19031, 16355, 14099, 12192, 10574, 9197, 8023, 7017,
        6155, 5412, 4771, 4217, 3736, 3317, 2952, 2633
    };
    if (code >= CT_FULL_SCALE) return CT_OPEN;
    const uint32_t r = (uint32_t)((uint64_t)code * CT_PULL_UP / (CT_FULL_SCALE - code));
    const unsigned last = sizeof ohms / sizeof *ohms - 1;
    if (r >= ohms[0]) return CT_OPEN;
    if (r <= ohms[last]) return CT_SHORT;
    unsigned i = 1;
    while (r < ohms[i]) ++i;
    *temperature = -40960 + 4096 * (int)i - (int)((uint64_t)4096 * (r - ohms[i]) / (ohms[i - 1] - ohms[i]));
    return CT_OK;
}

static inline int ct_read(const struct ct_adc *c, int *temperature)
{
    uint32_t status = 0, code = 0;
    int rc = bc_read(c->obs, &c->arbiter, c->apid, CT_STATUS, 1, &status);
    if (rc) return rc;
    if ((status & 3u) != 1u) return CT_BUSY;    /* bit 1: requested, bit 0: done */
    if (status & 0x80u) return CT_FAULT;
    rc = bc_read(c->obs, &c->arbiter, c->apid, CT_DATA, 2, &code);
    return rc ? rc : ct_millidegrees(code, temperature);
}
#endif
