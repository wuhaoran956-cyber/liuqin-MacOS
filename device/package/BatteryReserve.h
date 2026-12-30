/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* The low battery as macOS acts on it: pure rules, shared by ShengBattery.cpp and scripts/check-battery-reserve.py. They are those of
 * yzddmr6/onepluspad-2pro-macos (drivers/soc/power/PowerValues.h, c5dee36).
 *
 * powerd warns at 10 % and at 2 %, and only while the battery's ExternalConnected is false. A computer's USB port gives this tablet less
 * than it uses (2026-12-26: 7.7 W in, 10.4 W used), so a tablet at the port runs its battery down without a word and goes out under the
 * programs that run. Like a Mac whose adapter cannot keep up it stays connected while the source is only weak; at the first warning it is
 * on the battery, until the source charges it or goes. The sleep at the critical level is the battery driver's to ask for: 2 %, because
 * a pack under load can give up before it reads 1 %. */
#ifndef LIUQIN_BATTERY_RESERVE_H
#define LIUQIN_BATTERY_RESERVE_H

#include <stdbool.h>
#include <stdint.h>

enum {
    BATTERY_WARN_PERCENT = 10,
    BATTERY_CRITICAL_PERCENT = 2,
    BATTERY_CRITICAL_MV = 3800,    /* a cell that stands above this is not empty, whatever the percentage says */
    BATTERY_SETTLE_MS = 30000,     /* longer than a charger's negotiation */
    BATTERY_UNKNOWN_MIN = 0xffff,  /* TimeRemaining's unknown */
};

struct battery_state {
    bool online, charging, full;   /* charging: the firmware's word */
    int percent, millivolts, milliamperes;   /* the current is negative while the battery gives */
    int to_empty_min, to_full_min;           /* below 0 unknown */
};
struct battery_reserve { bool draining, drawn; uint64_t since_ms; };
struct battery_view { bool external, charging, warn, critical; int remaining_min; };

/* The firmware says "charging" at every source that is there; charging is what the battery takes. */
static inline struct battery_view battery_reserve_next(struct battery_reserve *r, const struct battery_state *b, uint64_t now_ms)
{
    struct battery_view v;
    v.charging = b->online && b->charging && !b->full && b->milliamperes > 0;
    const bool draining = b->online && !v.charging && b->milliamperes < 0;
    if (draining && !r->draining) r->since_ms = now_ms;
    r->draining = draining;
    const bool settled = draining && now_ms - r->since_ms >= BATTERY_SETTLE_MS;
    if (!b->online || v.charging) r->drawn = false;
    else if (settled && b->percent <= BATTERY_WARN_PERCENT) r->drawn = true;
    v.external = b->online && !r->drawn;
    v.warn = !v.external && b->percent <= BATTERY_WARN_PERCENT;
    const bool empty = b->percent <= BATTERY_CRITICAL_PERCENT && b->millivolts > 0 && b->millivolts < BATTERY_CRITICAL_MV;
    v.critical = empty && (!b->online || settled);
    const int minutes = v.charging ? b->to_full_min : v.external ? -1 : b->to_empty_min;
    v.remaining_min = minutes >= 0 ? minutes : BATTERY_UNKNOWN_MIN;
    return v;
}

#endif /* LIUQIN_BATTERY_RESERVE_H */
