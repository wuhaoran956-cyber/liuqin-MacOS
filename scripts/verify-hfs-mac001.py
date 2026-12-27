#!/usr/bin/env python3
"""Host-side structural checks for the mac001 HFS build (no device, no image readback)."""
import hashlib
import json
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parents[1]
CORE = HERE / 'core/UniXNU'
OUT = CORE / 'out/liuqin/macos-27.3-26C5035r/liuqin_macos27'
sys.path.insert(0, str(HERE / 'shim-tools'))
import adt  # noqa: E402

HFS_FIRST, HFS_LAST, LBA = 53343227, 61731834, 4096
RESERVE_BLOCKS = 1024 * 256            # 1 GiB default log reserve, even with log=0
DISK_BYTES = 14 * 1024**3              # 14 GiB Data seed
PAGES = DISK_BYTES // 4096
BITMAP_BLOCKS = (PAGES + 8 * 4096 - 1) // (8 * 4096)
STORE_BLOCKS = 1 + BITMAP_BLOCKS + PAGES


def check_root():
    report = json.loads((OUT / 'userdata/userdata-root.json').read_text())
    raw = OUT / 'userdata/userdata-root.img'
    assert report['partition'] == 'hfs', report.get('partition')
    assert report['partition_bytes'] == (HFS_LAST - HFS_FIRST + 1) * LBA
    command = report['flash_command'].split()
    assert command[:3] == ['fastboot', 'flash', 'hfs']
    assert raw.stat().st_size == report['image_bytes'] <= report['partition_bytes']
    with raw.open('rb') as handle:
        header = handle.read(4096)
    assert header[:8] == b'SHNGROOT'
    version, count, image_bytes = struct.unpack_from('<IIQ', header, 8)
    assert version == 1 and count == 3 and image_bytes == report['image_bytes']
    assert hashlib.sha256(header[:4064]).digest() == header[4064:4096]
    names = {'OS', 'SystemOS', 'App'}
    entries = {}
    for i in range(count):
        name, offset, size, block, flags, digest, _ = struct.unpack_from('<32sQQII32s40s', header, 24 + i * 128)
        name = name.split(b'\0', 1)[0].decode()
        assert block == 512 and flags == 1
        entries[name] = (offset, size, digest.hex())
    assert set(entries) == names
    for window in report['windows']:
        assert entries[window['name']] == (window['offset'], window['size'], window['sha256'])
    partition_blocks = HFS_LAST - HFS_FIRST + 1
    image_blocks = (report['image_bytes'] + 4095) // 4096
    first_store = HFS_LAST + 1 - RESERVE_BLOCKS - STORE_BLOCKS
    assert partition_blocks - STORE_BLOCKS - RESERVE_BLOCKS >= image_blocks + 1024
    assert first_store > HFS_FIRST + image_blocks
    print('root image: OK', report['image_bytes'], 'bytes; windows',
          {k: (hex(v[0]), v[1]) for k, v in entries.items()})
    print(f'data overlay window: LBA {first_store}..{HFS_LAST - RESERVE_BLOCKS} '
          f'({STORE_BLOCKS * 4096} bytes), after root image LBA {HFS_FIRST + image_blocks}')
    return report


def check_boot(name, expect_reset):
    image = HERE / 'images' / name
    data = image.read_bytes()
    page = struct.unpack_from('<I', data, 36)[0]
    ksize, rsize = struct.unpack_from('<I', data, 8)[0], struct.unpack_from('<I', data, 16)[0]
    rstart = page + (ksize + page - 1) // page * page
    payload = data[rstart:rstart + rsize]
    assert payload[:8] == b'LIUQIN03'
    magic, version, nsegs = struct.unpack_from('<8sII', payload, 0)
    assert magic == b'LIUQIN03' and version == 3
    (virt_base, entry, adt_va, adt_size, kernel_end, phys_base, mem_size,
     boot_args_va, boot_args_size, used_end_pa) = struct.unpack_from('<10Q', payload, 0x10)
    cmdline = payload[0x60:0x460].split(b'\0', 1)[0].decode('ascii')
    args = set(cmdline.split())
    assert '-v' not in args and 'vc-text=1' not in args
    assert {a for a in args if a.startswith('touch-fw=')} == {'touch-fw=1'}
    assert 'ufsroot=hfs' in args and 'data-persist=2' in args
    assert 'log=1' in args and 'ethernet=1' in args
    assert ('data-reset=1' in args) == expect_reset
    assert 'data-reset=2' not in args
    segs = [struct.unpack_from('<4Q', payload, 0x460 + 32 * i) for i in range(nsegs)]
    adt_blob = next(payload[off:off + fs] for vm, vs, off, fs in segs if vm == adt_va)
    root, end = adt.parse(adt_blob)
    assert end == adt_size
    chosen = [c for c in root.children if c.name == 'chosen'][0]
    assert chosen.prop('ephemeral-storage') is None
    identity = chosen.prop('boot-manifest-hash')
    assert identity and len(identity) == 48 and any(identity), 'missing development boot identity'
    assert struct.unpack('<Q', chosen.prop('darwinboot-memory-size'))[0] == mem_size == 0x13fe00000
    # start.s bootstraps V=P and KVA with 32 MiB L2 blocks that mask the physical base.
    assert virt_base & (0x4000000 - 1) == 0, f'virt_base {virt_base:#x} not 64 MiB aligned'
    assert (virt_base - phys_base) % 0x2000000 == 0, 'virt/phys bases not congruent modulo 32 MiB'
    assert phys_base == 0x840000000, f'unexpected phys_base {phys_base:#x}'
    a, n = struct.unpack('<2Q', chosen.prop('darwinboot-memory-outside'))
    assert (a, a+n) == (0x800000000, 0x830000000)
    assert mem_size+n == 5886 << 20 and 'memory-outside=0' not in args
    print(f'{name}: outside={n>>20} MiB, potential total=5886 MiB')
    dram_base = struct.unpack('<Q', chosen.prop('dram-base'))[0]
    dram_size = struct.unpack('<Q', chosen.prop('dram-size'))[0]
    assert dram_base <= phys_base and phys_base + mem_size <= dram_base + dram_size
    # kIOMapWriteCombineCache needs normal-DRAM classification for both the
    # kernel-owned high bank and the low-media window used by AudioProbe.
    assert dram_base <= 0xfc000000 and 0xfc000000 + 0x10000 <= dram_base + dram_size, \
        f'low-media window outside DRAM range {dram_base:#x}..{dram_base + dram_size:#x}'
    assert dram_base == 0x80000000 and dram_size == 0xa00000000, \
        f'unexpected liuqin DRAM range {dram_base:#x}+{dram_size:#x}'
    mmap = [c for c in chosen.children if c.name == 'memory-map'][0]
    for entry_name in ('PackedRAMDisk', 'TrustCache', 'GpuAddon', 'RootPolicies'):
        prop = mmap.prop(entry_name)
        assert prop is not None and len(prop) == 16
        pa, size = struct.unpack('<QQ', prop)
        assert pa and size
    pa = lambda va: phys_base + (va - virt_base)
    assert pa(boot_args_va) + boot_args_size == used_end_pa
    assert phys_base + mem_size <= 0x97ff00000
    print(f'{name}: owned={mem_size >> 20} MiB end={phys_base + mem_size:#x} touch=Tianma')
    print(f'{name}: OK payload={rsize} kernel={ksize} cmdline={len(cmdline)} '
          f'virt_base={virt_base:#x} phys_base={phys_base:#x} '
          f'ufsroot=hfs data-persist=2 data-reset={expect_reset} pa={pa(boot_args_va):#x}')


if __name__ == '__main__':
    check_root()
    check_boot('shim-boot-liuqin-mac001.img', False)
    check_boot('shim-boot-liuqin-mac001-hfs-init.img', True)
    sparse = HERE / 'images/hfs-root-liuqin-mac001.simg'
    with sparse.open('rb') as handle:
        head = handle.read(28)
    magic, major, minor, fhs, chs, bsz, tblks, tchunks, csum = struct.unpack('<IHHHHIIII', head)
    assert magic == 0xED26FF3A and major == 1 and fhs == 28 and chs == 12 and bsz == 4096
    assert csum == 0 and tchunks > 0
    print(f'hfs sparse image: OK logical blocks={tblks} logical bytes={tblks * 4096} chunks={tchunks} file={sparse.stat().st_size}')
    print('ALL HOST CHECKS PASS')
