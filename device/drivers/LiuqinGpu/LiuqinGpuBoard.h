/* SPDX-License-Identifier: MIT */
#ifndef LIUQIN_GPU_BOARD_H
#define LIUQIN_GPU_BOARD_H
#include "ArmSmmu4KProgram.h"
#include "NativeAdrenoRing.h"
class IOService;

/* What LiuqinAdreno hands over: a CP that runs its ring with nothing on it, and the context bank its streams go through. No name here is
 * also one of NativeAdrenoGpuContext.h, which the hand-over's other side includes. */
struct LiuqinGpuBuffer {uint64_t physical,bytes,iova;};
struct LiuqinGpuBoard {
    NativeAdrenoRing *ring;
    const ArmSmmu4KIo *smmu;
    uint64_t context_offset;
    unsigned input_bits,output_bits;
    LiuqinGpuBuffer microcode,ring_memory,fences,power_up,scratch;
    const volatile uint32_t *fence;                    /* the CPU's view of fences + 4: the newest submission that is done */
    volatile uint64_t *clock_slot;                     /* and of eight bytes of scratch at clock_iova */
    uint64_t clock_iova;

    uint64_t gmem_base,uche_trap_base;
    uint32_t chip_id,gmem_bytes,highest_bank_bit,ubwc_swizzle,ubwc_version,macrotile_mode;
    bool rehearsal;                                    /* only see whether it would work: the GPU goes back to the table it had */

    bool (*wait)(uint32_t fence);                      /* true once that submission is done, false when it does not end */
    /* The translation fault the bank latched, then cleared: its status, 0 for none. */
    uint32_t (*fault)(uint64_t *address);
    IOReturn (*cut)(void *);                           /* from now on nothing the GPU asks for is translated */
    uint64_t (*progress)(void);                        /* differs when the CP got further in its ring or its command buffer */
    bool (*busy)(void);                                /* something behind the CP works */
    void (*stuck)(void);                               /* writes down where the GPU stands */
    /* For a hung GPU: stop() ends all it does and resets it, start() brings its CP up again, with an empty ring and the fence at the last
     * number issued. The bank and its table stay as they are. */
    IOReturn (*stop)(void);
    IOReturn (*start)(void);
    void (*note)(const char *what,unsigned status,uint64_t a,uint64_t b);
};

/* Puts the GPU on the one address space of all programs and offers it through the accelerator. After a failure, and after a rehearsal, which
 * ends with kIOReturnAborted when all went well, back tells whether the GPU is as it was before: idle, on the table it had. */
IOReturn LiuqinGpuStart(const LiuqinGpuBoard &,IOService *accelerator,bool *back);
/* It started: the interrupts are its own. */
bool LiuqinGpuStarted();
/* The GPU's interrupt: a submission's fence, or the CP stands still. */
void LiuqinGpuInterrupt(bool fence,bool hang);
#endif
