/* SPDX-License-Identifier: MIT */
#include "LiuqinGpuHandOver.h"

IOReturn LiuqinGpuHandOver::place(GpuRange *range,const LiuqinGpuBuffer &buffer,unsigned permissions)
{
    const IOReturn status=space_.reserveAt(range,buffer.iova,buffer.bytes);
    return status?status:space_.map(range,buffer.physical,{permissions,false});
}
IOReturn LiuqinGpuHandOver::prepare(const LiuqinGpuBoard &board)
{
    board_=board;
    IOReturn status=space_.prepare({board.input_bits,board.output_bits,GpuApertureBytes,GpuPoolStart,GpuApertureBytes},&root_);
    if(!status)status=zeros_.allocate(GpuCpuPageSize,board.output_bits,true);
    if(!status)status=space_.reserveAt(&null_,0,NullBytes);
    if(!status)status=space_.fill(&null_,zeros_,{ArmSmmu4KRead,false});
    if(!status)status=space_.reserveAt(&gmem_,board.gmem_base,board.gmem_bytes);
    /* Out of a program's reach, though it shares the space: the CP's own accesses are privileged (CP_APRIV_CNTL), a command buffer's are
     * not (Linux: MSM_BO_MAP_PRIV with hw_apriv). */
    if(!status)status=place(&microcode_,board.microcode,ArmSmmu4KRead|ArmSmmu4KExecute);
    if(!status)status=place(&ring_,board.ring_memory,ArmSmmu4KRead|ArmSmmu4KPrivileged);
    if(!status)status=place(&fences_,board.fences,ArmSmmu4KRead|ArmSmmu4KWrite|ArmSmmu4KPrivileged);
    if(!status)status=place(&power_up_,board.power_up,ArmSmmu4KRead|ArmSmmu4KWrite|ArmSmmu4KPrivileged);
    if(!status)status=place(&scratch_,board.scratch,ArmSmmu4KRead|ArmSmmu4KWrite|ArmSmmu4KPrivileged);
    if(!status)status=test_.allocate(GpuCpuPageSize,board.output_bits,true);
    if(!status)status=space_.reserve(&test_range_,test_.bytes());
    if(!status)status=space_.map(&test_range_,test_,{ArmSmmu4KRead|ArmSmmu4KWrite,true});
    return status;
}

IOReturn LiuqinGpuHandOver::run(const uint32_t *words,size_t count)
{
    uint32_t fence=0;
    const IOReturn status=board_.ring->submitFramed(words,count,&fence);
    return status?status:board_.wait(fence)?kIOReturnSuccess:kIOReturnTimeout;
}
/* A job as a program's: a command buffer in snooped memory that writes a word there. Then the clocks, which the CP writes itself. */
IOReturn LiuqinGpuHandOver::check(GpuClockPair *clocks)
{
    enum : uint32_t {MemWrite=0x3d,Word=0x4c51d703,At=2*GpuPageSize};
    const uint64_t ib=test_range_.iova,to=ib+At;
    auto *memory=static_cast<uint32_t *>(test_.mapping());
    uint32_t words[4]={0,uint32_t(ib),uint32_t(ib>>32),4};
    if(AdrenoPM4Type7(MemWrite,3,&memory[0])!=AdrenoPM4Success ||
       AdrenoPM4Type7(GpuPacketIndirectBuffer,3,&words[0])!=AdrenoPM4Success)return kIOReturnIOError;
    memory[1]=uint32_t(to);memory[2]=uint32_t(to>>32);memory[3]=Word;
    IOReturn status=run(words,4);
    const uint32_t seen=__atomic_load_n(&memory[At/4],__ATOMIC_ACQUIRE);
    if(!status)status=gpuPairClocks(*board_.ring,board_.clock_slot,board_.clock_iova,a830NsToAbs(10000000),a830Now,clocks);
    uint64_t address=0;
    const uint32_t fault=board_.fault(&address);
    board_.note("GPU shared space, first job",unsigned(status),uint64_t(seen)<<32|fault,address);
    if(!status && (fault || seen!=Word))status=kIOReturnIOError;
    return status;
}
IOReturn LiuqinGpuHandOver::take(GpuClockPair *clocks,bool *back)
{
    const ArmSmmu4KIo &io=*board_.smmu;
    ArmSmmu4KProgramResult result{};
    uint64_t address=0;
    *back=true;
    board_.fault(&address);
    if(io.read64(io.cookie,size_t(board_.context_offset+Ttbr0),&before_))return kIOReturnIOError;
    IOReturn status=ArmSmmu4KWriteContextTtbr0(&io,board_.context_offset,root_|uint64_t(Asid)<<48,&result)?kIOReturnIOError:kIOReturnSuccess;
    space_.attach({&io,board_.context_offset,Asid,board_.smmu->cookie,board_.cut});
    if(!status)status=check(clocks);
    if(!status && board_.rehearsal) {                  /* a recovery's reset too, while nothing is lost if it fails */
        if((status=board_.stop()) || (status=board_.start())) {*back=false;return status;}
        status=check(clocks);
    }
    if(!status) {
        space_.release(&test_range_);
        if(!space_.dead()) {test_.release();return kIOReturnSuccess;}
        status=kIOReturnIOError;
    }
    *back=giveBack();
    return status;
}
bool LiuqinGpuHandOver::giveBack()
{
    ArmSmmu4KProgramResult result{};
    return !space_.dead() && !board_.ring->poisoned() && *board_.fence==board_.ring->lastSubmitted() &&
        !ArmSmmu4KWriteContextTtbr0(board_.smmu,board_.context_offset,before_,&result) &&
        !ArmSmmu4KSyncContextTlb(board_.smmu,board_.context_offset,Asid,0,TlbPolls,&result);
}
