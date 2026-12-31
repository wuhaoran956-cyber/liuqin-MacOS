// SPDX-License-Identifier: BSD-2-Clause-Patent
// NT36532 coordinate mode (not the THP matrix scan in TouchWake.h). No periodic idle reads.
#ifndef LIUQIN_TOUCH_RECOVERY_H
#define LIUQIN_TOUCH_RECOVERY_H
#include <stdint.h>
#ifndef __cplusplus
#include <stdbool.h>
#endif

enum touch_recovery_reason {
    TouchNormal, TouchDisplayWake, TouchReset, TouchWatchdog, TouchEmptyStream, TouchReadFailed
};
struct touch_recovery {
    unsigned watchdog, empty, failures;
    bool awaitingInput;
};

// A reload that failed, or a controller that immediately faults again, must not need an IRQ
// to recover. Cap the delay, not the number of attempts; a new display wake starts afresh.
static inline unsigned touch_retry_ms(struct touch_recovery *r)
{
    unsigned delay = 250u << r->failures;
    if (r->failures < 6) ++r->failures;
    return delay;
}

// The two reset signatures are not coordinates. The WDT signature must repeat four times.
// Count only an uninterrupted stream of empty interrupts after a wake, never elapsed idle
// time. A real finger or pen ends this check. See liuqin upstream 56abe11011 and c70d867823.
static inline enum touch_recovery_reason touch_frame_fault(struct touch_recovery *r,
                                                           const uint8_t *pkt, bool input, bool from_irq)
{
    bool reset = true, watchdog = true;
    for (unsigned i = 0; i < 6; ++i) {
        reset &= pkt[i] == 0x77;
        watchdog &= pkt[i] == 0xfd || pkt[i] == 0xfe;
    }
    r->watchdog = watchdog ? r->watchdog + 1 : 0;
    if (reset) return TouchReset;
    if (watchdog) {
        r->empty = 0;
        return r->watchdog >= 4 ? TouchWatchdog : TouchNormal;
    }
    if (input) {
        r->awaitingInput = false;
        r->empty = r->failures = 0;
    } else if (from_irq && r->awaitingInput && ++r->empty >= 420) {
        return TouchEmptyStream;
    }
    return TouchNormal;
}
#endif
