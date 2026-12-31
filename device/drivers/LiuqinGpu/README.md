# LiuqinGpu

The kernel side of a Metal driver that compiles Metal straight to Adreno instructions (the OnePlus Pad 2 Pro port's TurnipMetal), for `liuqin`'s Adreno 730.

**It has drawn the desktop since start 21** (2026-12-27, `reports/ram-starts.md`), and the installer's image has it on: `scripts/build-mac.sh` adds `gpu-turnip=1` to every image it packs with TurnipMetal. Without that argument the `m2v` backend, which `board.toml` still builds, gets the GPU. The user-space half is `userland/metal`; with that argument and an image packed without it, nothing draws.

- `core/`: buffers, surfaces, queues, events and recovery behind the calls of `gpu_abi.h`, from `drivers/soc/gpu/Sm8750Gpu/core` of [yzddmr6/onepluspad-2pro-macos](https://github.com/yzddmr6/onepluspad-2pro-macos) first at `c5dee36` (0.15.0), MIT. File names are kept, so a later version can be compared. From 0.17.0 (`8ba1bacd`): the windows OpenGL draws in (`GpuWindows.cpp`), and a hang that costs the program only the queue it was on. Not taken: two hardware rings with a switch between them, and each program's share of the GPU's time, which are written for the Adreno 830's command processor.
- `kit/`: its page tables that take a table page when a map first needs one (`ArmSmmu4KPaged`), MIT.
- `LiuqinGpuHandOver`, `LiuqinGpuStart`: how the GPU gets here (below).
- `tests/`: its host tests, and those of the hand-over, run by `scripts/check-gpu-core.py --unixnu <UniXNU core>`.

## How the GPU gets here

`drivers/LiuqinAdreno` starts the GMU, the CP and the ring as always. With `gpu-turnip=1`, `PongAdrenoCpStart()` then

1. asks for coherent memory to be proven, and for a write of the CP to a page only privileged accesses reach: the ring and the fences are kept from programs that way;
2. fills the shared space: the ring, the microcode and the fences at the addresses they have, zeros at address 0;
3. writes that table into the context bank and runs a job there as a program would, a command buffer in snooped memory;
4. registers `AGXAccelerator` with `TurnipMetal` as its plug-in, and with `IOGLBundleName`, by which macOS draws OpenGL and OpenCL with it too (the `m2v` driver goes without: the renderer ends programs on a vendor it does not know). Its connections come here (`patches/unixnu/0010`).

When 1 or 2 fails, or 3 with a CP that still answers, the bank gets its table back and the `m2v` driver has the GPU as without the argument. The IOSurface functions the core calls are not exported to the kernel; `scripts/iosurface-26C5035r.json` has their places in the one kernel collection this port boots.

`gpu-turnip=2` is a rehearsal: 1 to 3, a reset as after a hang and the job once more, then the first table again and the `m2v` driver. The kernel log has each step's result (`LIUQIN ADRENO`: "CP privileged write", "GPU shared space filled", "GPU shared space, first job", and "GPU on the shared space", which is `kIOReturnAborted`, 0xe00002eb, with 1 after it when all went well).

## Frames for the panel

The panel shows one place in memory, so somebody has to turn and copy each frame of the compositor. With `fb-gpu=1` the display driver hands them out (`NativeGOPPresenter`); the `m2v` plug-in took them through the accelerator's old calls. Here WindowServer, and nobody else, has three calls more than the source: `GpuMethodScreen` (the panel's shape), `GpuMethodFrameWait` (the next frame) and `GpuMethodFrameDone` (shown or not), and two more kinds of buffer: the frame's surface, by the frame's number, and the panel's memory. `patches/gopframebuffer/0002` lets the display driver hand a frame to a driver that takes its surface itself. Frames that are refused, or whose taker goes away, are copied by the display driver.

## What the log says

With the kernel log on the cable (`usb=4`), lines that begin with `LIUQIN GPU`: who opened the GPU, what is unfinished, and what the jobs of each queue took of the GPU, every minute; `NAME[PID] says:` what the Metal driver refused, once for each reason and 16 lines at most for each connection (`GpuMethodNote`); the panel's shape when WindowServer asks for it; the first frame the GPU put there, and the 1st, 10th, 100th it did not.

## Hangs

The GPU says so itself when it stands still; a job that stopped halfway with nothing at work behind the CP for half a second counts as hung too, and one whose shader runs for 10 s (`LiuqinGpuHang.h`). Then

1. no job goes on the ring; the CP's microcode is halted, the bus emptied and the GX blocks reset (`RBBM_SW_RESET_CMD`);
2. the program whose job the GPU stood in loses what that job's queue has, and is told; its other queues go on; the third time within a minute each it gets no more of the GPU, WindowServer excepted;
3. registers, ring and CP are set up as at the start, the clocks compared again, and everybody else's jobs go back on the ring.

GX stays powered all the while: the source and Linux turn it off with the GMU. The reset beneath the running GMU is the one of UniXNU's sheng (Adreno 740), which allows it with IFPC and ACD off, as they are here. If the bus does not get empty or the CP does not come back, every program's waits end, and only a restart helps. `gpu-turnip=2` tries the reset, with no job lost, between two runs of its test job ("GPU reset" with result 0 and step 7); start 20 passed it. In start 23 jobs really hung, 59 times in 51 s, at a packet the Adreno 730 does not know: each time the GPU was back within 1 ms, only the queue at fault lost its job and WindowServer went on. The packet is gone, and no hang was logged in starts 24 to 30.

What differs from the source:

| | OnePlus Pad 2 Pro | here |
|---|---|---|
| Kernel page | 4 KiB | 16 KiB: buffers come and go in whole kernel pages, while the SMMU maps 4 KiB granules, so imported memory and surfaces keep 4 KiB offsets and lengths |
| Ring | its own, Gen8 | `NativeAdrenoRing` of the UniXNU core, Gen7, the one the tablet runs; the fence page is handed to the scheduler, a full ring waits for its next completion |
| SMMU | its own programmer | `GpuSpaceBank`: the bank UniXNU's bring-up programmed. The space can be filled before the bank walks it |
| GPU clock | `CP_ALWAYS_ON_COUNTER` 0x8e7 | 0x980 |
| Write-combined kernel buffers | made here | left out: the bring-up owns them |
| Frame trace | `erhai_trace_gpu` | left out |

All programs share one GPU address space, as in the source: the kernel lets a program submit only command buffers of its own, but does not keep a shader from another program's addresses. The `m2v` backend has a table for each process. This has to be settled before the backend changes.
