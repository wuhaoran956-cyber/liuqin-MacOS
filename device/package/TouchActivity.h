// SPDX-License-Identifier: BSD-2-Clause-Patent
// The PM root can report a display-only wake without a system or brightness edge.
#ifndef LIUQIN_TOUCH_ACTIVITY_H
#define LIUQIN_TOUCH_ACTIVITY_H
static inline bool mac001_touch_active(unsigned *inactive, int active, bool sleeping) {
    if (sleeping) { __atomic_store_n(inactive,0u,__ATOMIC_RELEASE); return false; }
    if (active<0) return false;  // absent or unexpected property type
    return __atomic_exchange_n(inactive,active ? 0u : 1u,__ATOMIC_ACQ_REL) && active;
}
#endif
