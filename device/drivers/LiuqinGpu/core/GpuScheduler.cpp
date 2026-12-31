/* SPDX-License-Identifier: MIT */
#include "GpuScheduler.h"
#include "AdrenoPM4.h"

static bool passed(uint32_t fence,uint32_t seq) {return int32_t(fence-seq)>=0;}

bool GpuScheduler::init(NativeAdrenoRing *ring,const volatile uint32_t *fence)
{
    ring_=ring;fence_=fence;
    return completion_.init();
}

bool GpuScheduler::runnable(GpuJob *job)
{
    const GpuTimeline &queue=*job->queue;
    if(__atomic_load_n(&job->marking,__ATOMIC_ACQUIRE) || (job->cold && !job->skipped) || job->value!=queue.promised+1 || __atomic_load_n(&queue.on_ring,__ATOMIC_RELAXED)>=RingDepth)return false;
    for(unsigned i=0;i<job->waitCount();++i) {
        const GpuMoment &moment=job->wait()[i];
        if(moment.timeline && moment.timeline->promised<moment.value && moment.timeline->reached()<moment.value)return false;
    }
    return true;
}

IOReturn GpuScheduler::emit(GpuJob *job)
{
    size_t count=0;
    for(unsigned i=0;!job->skipped && i<job->ibs;++i) {
        const GpuIb &ib=job->ib()[i];
        AdrenoPM4Type7(GpuPacketIndirectBuffer,3,&words_[count++]);
        words_[count++]=uint32_t(ib.iova);words_[count++]=uint32_t(ib.iova>>32);words_[count++]=ib.dwords;
    }
    if(!count) {AdrenoPM4Type7(GpuPacketNop,1,&words_[count++]);words_[count++]=0;}
    ring_->useContext(job->context);
    const IOReturn status=ring_->submitFramed(words_,count,&job->seq);
    if(status)return status==kIOReturnNoResources?kIOReturnBusy:status;   /* no room in the ring */
    job->queue->promised=job->value;
    for(unsigned i=0;i<job->signals;++i) {
        const GpuMoment &moment=job->signal()[i];
        if(moment.value>moment.timeline->promised)moment.timeline->promised=moment.value;
    }
    __atomic_fetch_add(&job->queue->on_ring,1,__ATOMIC_RELAXED);
    {
        GpuHeld held(completion_);
        if(!running_.first)busy_since_=a830Now();
        running_.add(job);
    }
    return kIOReturnSuccess;
}

IOReturn GpuScheduler::place(bool *placed)
{
    *placed=false;
    if(halted_)return kIOReturnSuccess;
    IOReturn status=kIOReturnSuccess;
    for(bool again=true;again;) {
        again=false;                                   /* a job placed can be what an earlier one waits for */
        for(GpuJob **at=&pending_.first;*at;) {
            GpuJob *job=*at;
            if(!runnable(job)) {at=&job->next;continue;}
            GpuJob *const next=job->next;
            if((status=emit(job))) {again=false;break;}
            *at=next;
            if(!next)pending_.last=at;
            again=*placed=true;
        }
    }
    complete();                                        /* a short one may have passed before it was on running_ */
    return status==kIOReturnBusy?kIOReturnSuccess:status;   /* a full ring: its next completion places more */
}

/* Under completion_. */
void GpuScheduler::finish(GpuJob *job)
{
    GpuTimeline &queue=*job->queue;
    if(job->skipped && queue.faults.slots)queue.faults.slots->store(queue.faults.slot,job->value);
    const uint64_t now=a830Now();
    queue.run={job->seq,busy_since_,now};
    queue.spent.add(now-(done_at_>busy_since_?done_at_:busy_since_));
    done_at_=now;
    queue.advance(job->value);
    for(unsigned i=0;i<job->signals;++i)job->signal()[i].timeline->advance(job->signal()[i].value);
    __atomic_fetch_sub(&queue.on_ring,1,__ATOMIC_RELAXED);
    done_.add(job);
}

bool GpuScheduler::complete()
{
    GpuHeld held(completion_);
    const uint32_t fence=__atomic_load_n(fence_,__ATOMIC_ACQUIRE);
    bool any=false;
    for(;running_.first && passed(fence,running_.first->seq);any=true)finish(running_.pop());
    return any;
}

bool GpuScheduler::ran(const GpuMoment &moment,GpuRun *run)
{
    GpuHeld held(completion_);
    if(moment.timeline->value!=moment.value)return false;
    *run=moment.timeline->run;
    return true;
}

GpuJob *GpuScheduler::takeDone()
{
    GpuHeld held(completion_);
    return done_.take();
}

GpuJob *GpuScheduler::rewind(bool blame,Replay &replay)
{
    complete();
    GpuJob *skipped=nullptr,*rest;
    {
        GpuHeld held(completion_);
        rest=running_.take();
        if(rest && (blame || rest->stood)) {
            skipped=rest;rest=rest->next;
            skipped->skipped=true;
            finish(skipped);
        } else if(rest)rest->stood=true;
    }
    if(skipped)for(unsigned i=0;i<skipped->signals;++i) {
        GpuTimeline &t=*skipped->signal()[i].timeline;
        t.promised=t.reached();
    }
    GpuJob **last=&rest;
    for(GpuJob *job=rest;job;job=job->next) {
        if(!skipped || job->owner!=skipped->owner)++replay.others;
        else if(job->queue!=skipped->queue)++replay.siblings;
        last=&job->next;
        job->queue->promised=job->queue->reached();
        __atomic_store_n(&job->queue->on_ring,0,__ATOMIC_RELAXED);
        for(unsigned i=0;i<job->signals;++i) {
            GpuTimeline &t=*job->signal()[i].timeline;
            t.promised=t.reached();
        }
    }
    if(rest) {
        *last=pending_.first;
        if(!pending_.first)pending_.last=last;
        pending_.first=rest;
    }
    return skipped;
}
