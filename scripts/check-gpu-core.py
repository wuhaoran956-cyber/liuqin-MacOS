#!/usr/bin/env python3
"""Host checks of drivers/LiuqinGpu: buffers, surfaces, queues, waits and recovery, and the change from the bring-up's page table, against a
model of the GPU, its page tables and 16 KiB kernel pages. The model runs the real ring and SMMU kit of the UniXNU core (--unixnu, else UNIXNU_ROOT, else the working directory)."""
import argparse
import os
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GPU = ROOT / 'device/drivers/LiuqinGpu'
HOST_HEADERS = ('IOKit/IOTypes.h', 'IOKit/IOReturn.h', 'IOKit/IOLib.h', 'IOKit/IOBufferMemoryDescriptor.h', 'libkern/c++/OSObject.h')

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--unixnu', type=Path, default=Path(os.environ.get('UNIXNU_ROOT') or ROOT / 'core/UniXNU'))
core = parser.parse_args().unixnu.resolve()
smmu, pm4, adreno = core / 'kits/ArmSmmu4K', core / 'kits/AdrenoPM4', core / 'drivers/Adreno740'
if not (adreno / 'NativeAdrenoRing.cpp').is_file():
    raise SystemExit(f'{core} is not the UniXNU core: give its path with --unixnu')

ours = [*(GPU / 'core' / f'Gpu{name}.cpp' for name in ('Device', 'Memory', 'Residency', 'Scheduler', 'Space', 'SurfaceCache')),
        GPU / 'LiuqinGpuHandOver.cpp', GPU / 'tests/A830HostSched.cpp']
tests = [GPU / 'tests/test_gpu_device.cpp', GPU / 'tests/test_hand_over.cpp']
theirs = [GPU / 'kit/ArmSmmu4KPaged.c', smmu / 'ArmSmmu4KContext.c', smmu / 'ArmSmmu4KProgram.c', pm4 / 'AdrenoPM4.c', adreno / 'NativeAdrenoRing.cpp']

with tempfile.TemporaryDirectory(prefix='liuqin-gpu-core-') as directory:
    out = Path(directory)
    for name in HOST_HEADERS:
        (out / 'host' / name).parent.mkdir(parents=True, exist_ok=True)
        (out / 'host' / name).write_text('#include "GpuHost.h"\n')
    flags = ['-O1', '-DADRENO830_HOST_TEST', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-isystem', str(out / 'host'),
             *(f'-I{path}' for path in (GPU, GPU / 'tests', GPU / 'core', GPU / 'kit', smmu, pm4, adreno))]
    cxx = os.environ.get('CXX', 'c++')

    def build(source):
        language = [os.environ.get('CC', 'cc'), '-std=c11'] if source.suffix == '.c' else [cxx, '-std=c++2b']
        strict = ['-Wall', '-Wextra', '-Werror'] if source in ours + tests else []
        subprocess.run([*language, *strict, *flags, '-c', str(source), '-o', str(out / f'{source.stem}.o')], check=True)
        return str(out / f'{source.stem}.o')

    with ThreadPoolExecutor(os.cpu_count()) as pool:
        objects = list(pool.map(build, tests + ours + theirs))
    for test in objects[:len(tests)]:
        program = test.removesuffix('.o')
        subprocess.run([cxx, *flags, test, *objects[len(tests):], '-pthread', '-o', program], check=True)
        subprocess.run([program], check=True, timeout=300, env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0:hard_rss_limit_mb=2048'})
