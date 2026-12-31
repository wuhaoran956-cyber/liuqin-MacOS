// SPDX-License-Identifier: BSD-2-Clause-Patent
// Whether the GPU sees the CPU caches (IO coherence), tried on one buffer before the GPU is offered to anyone. Turnip has cached coherent
// memory only if the kernel reports it, and the metal2vulkan plugin refuses a GPU without: WindowServer then aborts after 30 s.
// Follows coherenceProbe() in UniXNU-sheng's package/GpuPowerProbe.cpp.
#include "PongAdrenoCp.h"
#include <IOKit/IOLib.h>
#include <kern/task.h>

extern "C" vm_offset_t ml_io_map_unmappable(vm_offset_t, vm_size_t, unsigned);
extern "C" void ml_io_unmap(vm_offset_t, vm_size_t);

namespace {
constexpr uint64_t Iova = 0x18000000;   // the kernel's own GPU address space, clear of the buffers in NativeAdrenoGpuContext.h
constexpr unsigned PageWords = 1024, PageBytes = 4096, Bytes = 4 * PageBytes, LineWords = 16;

void fill(volatile uint32_t *page, uint32_t first)
{
    for (unsigned i = 0; i < PageWords; ++i) page[i] = first | i;
}
unsigned holds(const volatile uint32_t *page, uint32_t first, unsigned step = 1)
{
    unsigned same = 0;
    for (unsigned i = 0; i < PageWords; i += step) same += page[i] == (first | i);
    return same;
}
// The same count read past the CPU caches, through a device mapping of the page.
unsigned memory_holds(uint64_t physical, uint32_t first, unsigned step = 1)
{
    const uint64_t offset = physical & (PAGE_SIZE - 1);
    const vm_offset_t page = ml_io_map_unmappable(vm_offset_t(physical - offset), PAGE_SIZE, 0x7 /* VM_WIMG_IO */);
    if (!page) return 0;
    const unsigned same = holds(reinterpret_cast<const volatile uint32_t *>(page + offset), first, step);
    ml_io_unmap(page, PAGE_SIZE);
    return same;
}
} // namespace

PongCoherence PongAdrenoTryCoherence(NativeAdrenoVm *vm, bool (*copy_page)(uint64_t from, uint64_t to))
{
    PongCoherence r{};
    const size_t bytes = Bytes < PAGE_SIZE ? size_t(PAGE_SIZE) : size_t(Bytes);
    auto *buffer = static_cast<uint8_t *>(IOMallocAligned(bytes, PAGE_SIZE));
    if (!buffer) return r;
    volatile uint32_t *page[4];
    for (unsigned i = 0; i < 4; ++i) page[i] = reinterpret_cast<volatile uint32_t *>(buffer + i * PageBytes);
    NativeAdrenoMemory memory;
    uint64_t handle = 0, physical[4] = {};
    IOReturn status = memory.importTask(kernel_task, uint64_t(uintptr_t(buffer)), Bytes, 40, Bytes);
    // Read and write, write-back, inner shareable: as Turnip's coherent memory is mapped later.
    if (!status) status = vm->map(&memory, 0, Iova, 3, 1, 3, &handle);
    for (size_t s = 0; !status && s < memory.spanCount(); ++s)
        for (uint64_t at = 0; at < memory.spans()[s].bytes; at += PageBytes)
            physical[(memory.spans()[s].offset + at) / PageBytes] = memory.spans()[s].physical + at;

    // Reading: page 0 has new words that only a CPU cache holds, memory still the old ones. The GPU's copy of it must be the new ones.
    // Lines can be written back at any moment, so this is set up again until memory is seen to be behind.
    while (!status && r.stale_lines < 48 && r.attempts < 8) {
        ++r.attempts;
        fill(page[0], 0x11110000);
        fill(page[1], 0);
        fill(page[2], 0x33330000);
        fill(page[3], 0x44440000);
        status = NativeAdrenoMaintainOwnedPages(buffer, Bytes, NativeAdrenoCleanInvalidate);
        fill(page[0], 0x22220000);
        __asm__ volatile("dsb sy" ::: "memory");
        r.stale_lines = status ? 0 : memory_holds(physical[0], 0x11110000, LineWords);
    }
    if (!status && r.stale_lines >= 48 && copy_page(Iova, Iova + PageBytes)) r.read = memory_holds(physical[1], 0x22220000);
    // Writing: a CPU cache holds page 3, clean. After the GPU has written it, plain loads must see what the GPU wrote.
    if (r.read == PageWords) {
        status = NativeAdrenoMaintainOwnedPages(buffer + 3 * PageBytes, PageBytes, NativeAdrenoClean);
        (void)holds(page[3], 0);
        __asm__ volatile("dsb sy" ::: "memory");
        if (!status && copy_page(Iova + 2 * PageBytes, Iova + 3 * PageBytes)) {
            r.written = holds(page[3], 0x33330000);
            r.written_memory = memory_holds(physical[3], 0x33330000);
        }
    }
    r.proven = r.read == PageWords && r.written == PageWords && r.written_memory == PageWords;
    r.status = status;
    if (handle && vm->unmap(handle)) return r;   // the GPU may still reach the pages: they are not given back
    // Nothing of them stays in a cache, whatever came out.
    (void)NativeAdrenoMaintainOwnedPages(buffer, Bytes, NativeAdrenoCleanInvalidate);
    if (!memory.release()) IOFreeAligned(buffer, bytes);
    return r;
}
