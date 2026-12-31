/* SPDX-License-Identifier: MIT */
#include "GpuSpace.h"
#include <IOKit/IOLib.h>
#include <string.h>

namespace {
enum : uint64_t {PoolAlign=0x10000,Line=UINT64_C(1)<<32};
enum : unsigned {SyncBudget=262144};                   /* TLBSTATUS reads before the SMMU is given up */
constexpr uint64_t alignUp(uint64_t v,uint64_t a) {return (v+a-1)&~(a-1);}

struct RunCursor {const GpuSpan *span;};
int nextRun(void *cookie,uint64_t offset,uint64_t *physical,uint64_t *bytes)
{
    auto *c=static_cast<RunCursor *>(cookie);
    while(c->span->offset+c->span->bytes<=offset)++c->span;
    const uint64_t into=offset-c->span->offset;
    *physical=c->span->physical+into;*bytes=c->span->bytes-into;
    return 0;
}
int samePage(void *physical,uint64_t,uint64_t *run,uint64_t *bytes) {*run=*static_cast<uint64_t *>(physical);*bytes=GpuCpuPageSize;return 0;}
}

/* ---- table pages */

volatile uint64_t *GpuSpace::tableCpu(void *cookie,uint64_t physical)
{
    const auto *s=static_cast<const GpuSpace *>(cookie);
    for(size_t i=0;i<s->chunk_count_;++i) {
        const Chunk &c=s->chunks_[i];
        if(physical>=c.physical && physical-c.physical<c.bytes && !(physical%GpuPageSize))
            return reinterpret_cast<volatile uint64_t *>(c.cpu+(physical-c.physical));
    }
    return nullptr;
}
int GpuSpace::tableAllocate(void *cookie,uint64_t *physical,volatile uint64_t **cpu)
{
    auto *s=static_cast<GpuSpace *>(cookie);
    if(!s->free_pages_)return 1;
    *physical=s->free_head_;*cpu=tableCpu(cookie,s->free_head_);
    s->free_head_=(*cpu)[0];
    __atomic_store_n(&s->free_pages_,s->free_pages_-1,__ATOMIC_RELAXED);
    return 0;
}
void GpuSpace::tableRelease(void *cookie,uint64_t physical,volatile uint64_t *cpu)
{
    auto *s=static_cast<GpuSpace *>(cookie);
    if(!cpu)cpu=tableCpu(cookie,physical);
    cpu[0]=s->free_head_;
    s->free_head_=physical;
    __atomic_store_n(&s->free_pages_,s->free_pages_+1,__ATOMIC_RELAXED);
}
/* The walker snoops the CPU's caches (the SMMU is dma-coherent; the bring-up's V4 checks it): order is all a table write needs. */
int GpuSpace::tablePublish(void *,volatile uint64_t *,size_t)
{
#ifdef __aarch64__
    __asm__ volatile("dsb ishst" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_RELEASE);
#endif
    return 0;
}
IOReturn GpuSpace::addChunk(size_t bytes)
{
    if(chunk_count_==MaxChunks)return kIOReturnNoResources;
    Chunk &c=chunks_[chunk_count_];                    /* only growers get here, under grow_ */
    const IOReturn status=c.memory.allocate(bytes,config_.output_bits,true);
    if(status)return status;
    c.physical=c.memory.spans()[0].physical;c.cpu=static_cast<unsigned char *>(c.memory.mapping());c.bytes=bytes;
    GpuHeld held(lock_);
    ++chunk_count_;
    for(size_t at=bytes;at;at-=GpuPageSize)tableRelease(this,c.physical+at-GpuPageSize,nullptr);
    return kIOReturnSuccess;
}
/* Outside lock_, which every submission takes: contiguous memory can take long to find. */
IOReturn GpuSpace::grow(size_t pages)
{
    GpuHeld held(grow_);
    while(__atomic_load_n(&free_pages_,__ATOMIC_RELAXED)<pages) {
        IOReturn status=kIOReturnNoMemory;
        for(size_t bytes=chunk_count_?size_t(2)<<20:size_t(128)<<10;status && bytes>=size_t(128)<<10;bytes/=4)status=addChunk(bytes);
        if(status)return status;
    }
    return kIOReturnSuccess;
}

/* ---- bring-up */

IOReturn GpuSpace::prepare(const GpuSpaceConfig &config,uint64_t *root)
{
    if(chunks_)return kIOReturnBusy;
    if(!lock_.init() || !grow_.init() || !(chunks_=new Chunk[MaxChunks]{}))return kIOReturnNoMemory;
    config_=config;hint_=config.pool_start;
    IOReturn status=grow(1);
    if(status)return status;
    const ArmSmmu4KPagedConfig kit={config.input_bits,config.output_bits,0,config.bytes};
    const ArmSmmu4KPagedPages pages={this,tableAllocate,tableRelease,tableCpu,tablePublish,nullptr};
    if(ArmSmmu4KPagedInit(&space_,&kit,&pages))return kIOReturnBadArgument;
    *root=space_.root_physical;
    return kIOReturnSuccess;
}
void GpuSpace::attach(const GpuSpaceBank &bank)
{
    GpuHeld held(lock_);
    bank_=bank;
    attached_=true;
}

/* ---- addresses */

/* The first range that ends past iova. */
size_t GpuSpace::after(uint64_t iova) const
{
    size_t low=0,high=count_;
    while(low<high) {
        const size_t mid=low+(high-low)/2;
        if(ranges_[mid]->iova+ranges_[mid]->bytes<=iova)low=mid+1;else high=mid;
    }
    return low;
}
IOReturn GpuSpace::insert(GpuRange *range,size_t at)
{
    if(count_==capacity_) {
        const size_t capacity=capacity_?2*capacity_:1024;
        GpuRange **wider=IONew(GpuRange *,capacity);
        if(!wider)return kIOReturnNoMemory;
        if(count_)memcpy(wider,ranges_,count_*sizeof *ranges_);
        if(ranges_)IODelete(ranges_,GpuRange *,capacity_);
        ranges_=wider;capacity_=capacity;
    }
    memmove(ranges_+at+1,ranges_+at,(count_-at)*sizeof *ranges_);
    ranges_[at]=range;++count_;
    return kIOReturnSuccess;
}
IOReturn GpuSpace::reserve(GpuRange *range,uint64_t bytes,uint64_t kept)
{
    if(range->bytes || !bytes || bytes%GpuPageSize || bytes>GpuMemoryMaxBytes)return kIOReturnBadArgument;
    GpuHeld held(lock_);
    if(taken_+bytes+kept>config_.pool_end-config_.pool_start)return kIOReturnNoResources;
    uint64_t iova=hint_;
    size_t at=after(iova);
    for(;;) {
        if((iova^(iova+bytes-1))>=Line) {iova=alignUp(iova+1,Line);at=after(iova);}
        if(iova>=config_.pool_end || bytes>config_.pool_end-iova)return kIOReturnNoResources;
        if(at==count_ || ranges_[at]->iova>=iova+bytes)break;
        const uint64_t end=alignUp(ranges_[at]->iova+ranges_[at]->bytes,PoolAlign);
        if(end>iova)iova=end;
        ++at;
    }
    const IOReturn status=insert(range,at);
    if(status)return status;
    range->iova=iova;range->bytes=bytes;taken_+=bytes;
    if(iova==hint_)hint_=alignUp(iova+bytes,PoolAlign);
    return kIOReturnSuccess;
}
IOReturn GpuSpace::reserveAt(GpuRange *range,uint64_t iova,uint64_t bytes)
{
    if(range->bytes || !bytes || (iova|bytes)%GpuPageSize || bytes>config_.bytes || iova>config_.bytes-bytes)
        return kIOReturnBadArgument;
    GpuHeld held(lock_);
    const size_t at=after(iova);
    if(at<count_ && ranges_[at]->iova<iova+bytes)return kIOReturnBusy;
    const IOReturn status=insert(range,at);
    if(!status) {range->iova=iova;range->bytes=bytes;taken_+=bytes;}
    return status;
}
void GpuSpace::release(GpuRange *range)
{
    if(!range->bytes)return;
    unmap(range);
    GpuHeld held(lock_);
    const size_t at=after(range->iova);
    memmove(ranges_+at,ranges_+at+1,(count_-at-1)*sizeof *ranges_);
    --count_;taken_-=range->bytes;
    if(range->iova>=config_.pool_start && range->iova<hint_)hint_=range->iova&~(PoolAlign-1);
    *range=GpuRange{};
}

/* ---- the tables */

/* The tables or the TLB are in an unknown state: the streams fault from now on, so no page is reached any more. */
void GpuSpace::fail()
{
    dead_=true;
    if(attached_)bank_.fault(bank_.context);
}
IOReturn GpuSpace::map(GpuRange *range,const GpuMemory &memory,GpuAccess access)
{
    if(!memory.wired() || memory.bytes()!=range->bytes)return kIOReturnBadArgument;
    if(memory.readOnly())access.permissions&=~unsigned(ArmSmmu4KWrite);
    RunCursor cursor={memory.spans()};
    return mapRuns(range,{&cursor,nextRun},access);
}
IOReturn GpuSpace::map(GpuRange *range,uint64_t physical,GpuAccess access)
{
    const GpuSpan run={0,physical,range->bytes};
    if(!run.bytes || physical%GpuPageSize || physical>>config_.output_bits || (physical+run.bytes-1)>>config_.output_bits)
        return kIOReturnBadArgument;
    RunCursor cursor={&run};
    return mapRuns(range,{&cursor,nextRun},access);
}
IOReturn GpuSpace::fill(GpuRange *range,const GpuMemory &page,GpuAccess access)
{
    if(!page.wired() || page.bytes()!=GpuCpuPageSize)return kIOReturnBadArgument;
    uint64_t physical=page.spans()[0].physical;
    return mapRuns(range,{&physical,samePage},access);
}
/* A refused try reads no run. */
IOReturn GpuSpace::mapRuns(GpuRange *range,const ArmSmmu4KPagedRuns &runs,GpuAccess access)
{
    if(!range->bytes || range->mapped)return kIOReturnBadArgument;
    for(;;) {
        size_t need=0;
        {
            GpuHeld held(lock_);
            if(!space_.prepared || dead_)return kIOReturnNotReady;
            if(ArmSmmu4KPagedNeed(&space_,range->iova,range->bytes,&need)) {fail();return kIOReturnIOError;}
            ArmSmmu4KPagedReservation tables{};
            if(need<=free_pages_ && !ArmSmmu4KPagedReserve(&space_,need,&tables)) {
                range->attrs={access.permissions,access.cached?1u:0u,access.cached?3u:2u};   /* inner or outer shareable */
                ArmSmmu4KPagedPlan plan;
                const ArmSmmu4KStatus status=ArmSmmu4KPagedMap(&space_,&tables,range->iova,range->bytes,&runs,&range->attrs,&plan);
                ArmSmmu4KPagedCancel(&space_,&tables);
                if(status) {fail();return kIOReturnIOError;}
                range->mapped=true;
                return kIOReturnSuccess;
            }
        }
        const IOReturn status=grow(need);
        if(status)return status;
    }
}
/* range null: everything of the context. */
void GpuSpace::invalidate(const GpuRange *range)
{
    ArmSmmu4KProgramResult unused{};
    ArmSmmu4KRange pages{};
    if(range) {pages.iova=range->iova;pages.bytes=range->bytes;}
    const ArmSmmu4KStatus status=range && range->bytes<=size_t(ArmSmmu4KTlbPageLimit)*GpuPageSize?
        ArmSmmu4KSyncContextTlbPages(bank_.io,bank_.context_offset,bank_.asid,&pages,1,SyncBudget,&unused):
        ArmSmmu4KSyncContextTlb(bank_.io,bank_.context_offset,bank_.asid,0,SyncBudget,&unused);
    if(status)fail();
}
/* Under lock_. False: left to settle(). */
bool GpuSpace::flush(const GpuRange *range)
{
    if(!attached_)return true;
    if(power_.begin && !power_.begin(power_.context)) {stale_=true;return false;}
    invalidate(range);
    if(power_.end)power_.end(power_.context);
    return true;
}
void GpuSpace::unmap(GpuRange *range)
{
    if(!range->mapped)return;
    bool flushed;
    {
        GpuHeld held(lock_);
        range->mapped=false;
        if(dead_)return;
        ArmSmmu4KPagedPlan plan;
        if(ArmSmmu4KPagedUnmap(&space_,range->iova,range->bytes,&range->attrs,nullptr,0,&plan)) {fail();return;}
        flushed=flush(range);
    }
    while(!flushed && !power_.still(power_.context)) {
        GpuHeld held(lock_);
        flushed=dead_ || flush(range);
    }
}
void GpuSpace::settle()
{
    GpuHeld held(lock_);
    if(!stale_ || dead_)return;
    stale_=false;
    invalidate(nullptr);
}

bool GpuSpace::readable(uint32_t owner,uint64_t iova,uint64_t bytes)
{
    GpuHeld held(lock_);
    const size_t at=after(iova);
    if(at==count_)return false;
    const GpuRange &r=*ranges_[at];
    return r.mapped && r.owner==owner && iova>=r.iova && bytes<=r.bytes && iova-r.iova<=r.bytes-bytes;
}
uint32_t GpuSpace::ownerAt(uint64_t iova)
{
    GpuHeld held(lock_);
    const size_t at=after(iova);
    return at<count_ && ranges_[at]->iova<=iova?ranges_[at]->owner:0;
}
