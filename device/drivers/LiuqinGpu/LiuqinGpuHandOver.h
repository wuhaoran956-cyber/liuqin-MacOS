/* SPDX-License-Identifier: MIT */
#ifndef LIUQIN_GPU_HAND_OVER_H
#define LIUQIN_GPU_HAND_OVER_H
#include "GpuClock.h"
#include "GpuSpace.h"
#include "LiuqinGpuBoard.h"

/* From the table the CP was started on to the space of LiuqinGpu's core. */
class LiuqinGpuHandOver final {
public:
    /* Fills the space: the CP finds its ring, its microcode and its fences where they were. Touches no register. */
    IOReturn prepare(const LiuqinGpuBoard &);
    /* The bank walks the space from here on, and jobs were seen to run there. After a failure back is false when the CP did not come back
     * from one of them. */
    IOReturn take(GpuClockPair *,bool *back);
    /* The table the bank had, for a GPU that is idle: whether it has it again. */
    bool giveBack();
    GpuSpace &space() {return space_;}

private:
    enum : unsigned {Asid=3,TlbPolls=200000};          /* the bring-up has 1 for the GMU's table and 2 for the CP's */
    enum : uint64_t {NullBytes=0x10000,Ttbr0=0x20};    /* zeros at address 0, as the CP's first table has them */
    LiuqinGpuBoard board_{};
    GpuSpace space_;
    uint64_t root_=0,before_=0;
    GpuMemory zeros_,test_;
    GpuRange null_,gmem_,microcode_,ring_,fences_,power_up_,scratch_,test_range_;
    IOReturn place(GpuRange *,const LiuqinGpuBuffer &,unsigned permissions);
    IOReturn run(const uint32_t *words,size_t count);
    IOReturn check(GpuClockPair *);
};
#endif
