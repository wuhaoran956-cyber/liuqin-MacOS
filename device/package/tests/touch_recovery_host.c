// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../TouchRecovery.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>

int main(void)
{
    const uint8_t empty[6] = {0}, finger[6] = {9, 1, 2, 3, 4, 5};
    const uint8_t reset[6] = {0x77, 0x77, 0x77, 0x77, 0x77, 0x77};
    const uint8_t wdt[6] = {0xfd, 0xfe, 0xfe, 0xfd, 0xfe, 0xfd};
    struct touch_recovery r = {0};
    const unsigned waits[] = {250, 500, 1000, 2000, 4000, 8000, 16000, 16000};
    for (unsigned i = 0; i < sizeof waits / sizeof waits[0]; ++i) assert(touch_retry_ms(&r) == waits[i]);
    for (unsigned i = 0; i < 1000; ++i) assert(touch_retry_ms(&r) == 16000);
    assert(touch_frame_fault(&r, finger, true, true) == TouchNormal);
    assert(touch_retry_ms(&r) == 250);

    // Neither healthy idle nor forced reads and lift deadlines count as an IRQ storm.
    for (int i = 0; i < 10000; ++i) assert(touch_frame_fault(&r, empty, false, true) == TouchNormal);
    r.awaitingInput = true;
    for (int i = 0; i < 10000; ++i) assert(touch_frame_fault(&r, empty, false, false) == TouchNormal);
    for (int i = 0; i < 419; ++i) assert(touch_frame_fault(&r, empty, false, true) == TouchNormal);
    assert(touch_frame_fault(&r, empty, false, true) == TouchEmptyStream);
    // A pen can be present without any finger coordinates.
    assert(touch_frame_fault(&r, empty, true, true) == TouchNormal && !r.awaitingInput);
    for (int i = 0; i < 1000; ++i) assert(touch_frame_fault(&r, empty, false, true) == TouchNormal);

    for (int i = 0; i < 3; ++i) assert(touch_frame_fault(&r, wdt, false, true) == TouchNormal);
    assert(touch_frame_fault(&r, finger, true, true) == TouchNormal && !r.watchdog);
    for (int i = 0; i < 3; ++i) assert(touch_frame_fault(&r, wdt, false, true) == TouchNormal);
    assert(touch_frame_fault(&r, wdt, false, true) == TouchWatchdog);
    assert(touch_frame_fault(&r, reset, false, true) == TouchReset);
    puts("NT36532 recovery policy: passed");
    return 0;
}
