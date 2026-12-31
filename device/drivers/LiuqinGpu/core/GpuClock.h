/* SPDX-License-Identifier: MIT */
#ifndef GPU_CLOCK_H
#define GPU_CLOCK_H
#include "AdrenoPM4.h"
#include "GpuPlatform.h"
#include "NativeAdrenoRing.h"

/* The GPU's clock at an instant of the CPU's: the counter that jobs write, asked for as they do (CP_REG_TO_MEM of CP_ALWAYS_ON_COUNTER,
 * Turnip's vkCmdWriteTimestamp2). The CP has one for all its pipes. */
struct GpuClockPair {uint64_t gpu,cpu;};               /* in ticks of 19.2 MHz; as now() */
enum : unsigned {GpuClockTries=4};                     /* the one with the quickest answer counts */
/* CP_ALWAYS_ON_COUNTER (a6xx.xml, A6XX..A7XX), and how CP_REG_TO_MEM is told to read its two registers as one 64-bit value. */
enum : uint32_t {GpuClockRegister=0x0980,GpuClockRead=GpuClockRegister|2u<<18|1u<<30};

/* slot: 8 uncached bytes the CP writes at iova. now(): the CPU's clock, patience in its units. Nobody else uses the ring meanwhile. */
template<class Now>
IOReturn gpuPairClocks(NativeAdrenoRing &ring,volatile uint64_t *slot,uint64_t iova,uint64_t patience,Now now,GpuClockPair *out)
{
    uint32_t words[6];
    if(AdrenoPM4Type7(GpuPacketThreadControl,1,&words[0])!=AdrenoPM4Success ||
       AdrenoPM4Type7(GpuPacketRegToMem,3,&words[2])!=AdrenoPM4Success)return kIOReturnIOError;
    words[1]=1;                                        /* BR */
    words[3]=GpuClockRead;words[4]=uint32_t(iova);words[5]=uint32_t(iova>>32);
    uint64_t quickest=UINT64_MAX;
    for(unsigned i=0;i<GpuClockTries;++i) {
        __atomic_store_n(slot,UINT64_C(0),__ATOMIC_RELEASE);
        uint32_t fence;
        const uint64_t asked=now();
        const IOReturn status=ring.submit(words,6,&fence);
        if(status!=kIOReturnSuccess)return status;
        uint64_t gpu,took;
        do {gpu=__atomic_load_n(slot,__ATOMIC_ACQUIRE);took=now()-asked;} while(!gpu && took<patience);
        if(!gpu)return kIOReturnTimeout;
        if(took<quickest) {quickest=took;*out={gpu,asked+took/2};}
    }
    return kIOReturnSuccess;
}
#endif
