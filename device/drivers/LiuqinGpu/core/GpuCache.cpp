/* SPDX-License-Identifier: MIT */
#include "GpuMemory.h"
#include <kern/cpu_data.h>
#include <mach/vm_param.h>
#include <vm/vm_map.h>

bool GpuCpuPagesFit()
{
    uint64_t tcr;
    __asm__ volatile("mrs %0, tcr_el1" : "=r"(tcr));
    /* TG0 and TG1: 16 KiB. */
    return PAGE_SIZE==GpuCpuPageSize && vm_map_page_size(kernel_map)==int(GpuCpuPageSize) && ((tcr>>14)&3)==2 && ((tcr>>30)&3)==1;
}

IOReturn GpuCacheMaintain(void *mapping,size_t bytes,GpuCacheOperation op)
{
    const uintptr_t end=uintptr_t(mapping)+bytes;
    if(!mapping || !bytes || (uintptr_t(mapping)|bytes)%GpuPageSize)return kIOReturnBadArgument;
    /* 256 KiB at a time with the CPU pinned: the closing barrier completes the operations of the core that issued them, and preemption
     * stays off for a bounded time. */
    for(uintptr_t at=uintptr_t(mapping);at<end;) {
        disable_preemption();
        uint64_t ctr;
        __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
        const size_t line=size_t(4)<<((ctr>>16)&15);
        const uintptr_t stop=end-at>64*GpuPageSize?at+64*GpuPageSize:end;
        __asm__ volatile("dsb sy" ::: "memory");
        for(;at<stop;at+=line) {
            if(op==GpuCacheClean)__asm__ volatile("dc cvac, %0" :: "r"(at) : "memory");
            else if(op==GpuCacheCleanInvalidate)__asm__ volatile("dc civac, %0" :: "r"(at) : "memory");
            else __asm__ volatile("dc ivac, %0" :: "r"(at) : "memory");
        }
        __asm__ volatile("dsb sy" ::: "memory");
        enable_preemption();
    }
    return kIOReturnSuccess;
}
