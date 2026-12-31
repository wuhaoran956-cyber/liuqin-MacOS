/* SPDX-License-Identifier: MIT */
#ifndef GPU_PLATFORM_H
#define GPU_PLATFORM_H
#include "A830Sched.h"
#include <stdint.h>

/* What the core puts on the ring itself (adreno_pm4.xml), the same on every generation it was written for. */
enum : uint32_t {GpuPacketNop=0x10,GpuPacketThreadControl=0x17,GpuPacketRegToMem=0x3e,GpuPacketIndirectBuffer=0x3f};

/* The two locks of the core. GpuMutex may be held across a sleep; GpuSpin is what the fence interrupt takes. init() allocates them:
 * the driver's objects are static and the kernel has no allocator when their constructors run. */
#ifdef ADRENO830_HOST_TEST
#include <mutex>
#include <stdio.h>
class GpuMutex {
    std::mutex m_;
public:
    bool init() {return true;}
    void lock() {m_.lock();}
    void unlock() {m_.unlock();}
};
using GpuSpin=GpuMutex;
#else
#include <IOKit/IOLocks.h>
#include <libkern/libkern.h>
#include <machine/machine_routines.h>
class GpuMutex {
    IOLock *lock_=nullptr;
public:
    bool init() {return lock_ || (lock_=IOLockAlloc());}
    void lock() {IOLockLock(lock_);}
    void unlock() {IOLockUnlock(lock_);}
};
class GpuSpin {
    IOSimpleLock *lock_=nullptr;
    IOInterruptState interrupts_=0;                    /* the holder's */
public:
    bool init() {return lock_ || (lock_=IOSimpleLockAlloc());}
    void lock() {const IOInterruptState before=IOSimpleLockLockDisableInterrupt(lock_);interrupts_=before;}
    void unlock() {IOSimpleLockUnlockEnableInterrupt(lock_,interrupts_);}
};
#endif

template<class Lock> class GpuHeld {
    Lock &lock_;
public:
    explicit GpuHeld(Lock &lock):lock_(lock) {lock_.lock();}
    ~GpuHeld() {lock_.unlock();}
    GpuHeld(const GpuHeld &)=delete;
    GpuHeld &operator=(const GpuHeld &)=delete;
};
#endif
