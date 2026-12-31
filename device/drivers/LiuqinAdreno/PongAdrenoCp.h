/* SPDX-License-Identifier: MIT */
#pragma once
#include "PongAdrenoGmu.h"
#include "NativeAdrenoUserClient.h"
#include "LiuqinGpuBoard.h"
struct PongCpOps {
    NativeAdrenoRingIo registers;
    ArmSmmu4KIo smmu;
    void (*record)(const char *,unsigned,uint64_t,uint64_t);
};
struct PongCpBackend {
    NativeAdrenoVm *vm;
    NativeAdrenoSubmit *submit;
    NativeAdrenoRing *ring;
    NativeAdrenoTimer *timer;
    NativeAdrenoStatus *status;
    NativeAdrenoRingClock clock;
    NativeAdrenoAbiDeviceInfo info;
    unsigned input_bits;
    unsigned output_bits;
    bool (*healthy)();
};
/* What the GPU and the CPU saw of each other's writes to one cached buffer (LiuqinAdrenoCoherence.cpp): of 64 lines those memory was
 * behind on before the GPU read them, then words of 1024. */
struct PongCoherence {
    unsigned attempts, stale_lines, read, written, written_memory;
    IOReturn status;
    bool proven;
};
PongCoherence PongAdrenoTryCoherence(NativeAdrenoVm *,bool (*copy_page)(uint64_t from,uint64_t to));
/* prepare is called while GX and the CM3 are still stopped; nothing published.
 * start requires the actual GMU power ACK, GX OOB and START ACK. */
IOReturn PongAdrenoCpPrepare(const PongCpOps *);
IOReturn PongAdrenoCpStart(PongGpuGmuDevice *);
bool PongAdrenoPublishClient(PongCpBackend *);
/* The driver of drivers/LiuqinGpu instead. back: whether the GPU can still be given to PongAdrenoPublishClient after a failure. */
IOReturn PongAdrenoPublishShared(const LiuqinGpuBoard *, bool *back);
