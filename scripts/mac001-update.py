#!/usr/bin/env python3
"""Build an update for the mac001 installation initialized with run 73, never a new installation."""
import argparse
import hashlib
import json
import plistlib
from dataclasses import dataclass
from pathlib import Path
import runpy
import struct
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
CORE = ROOT / 'core/UniXNU'
sys.path.insert(0, str(ROOT / 'shim-tools'))
sys.path.insert(0, str(CORE / 'drivers/DarwinBoot/Test'))
import adt
import packed_ramdisk as packed

NORMAL = 'shim-boot-liuqin-mac001.img'
BASE_IMG = '86b4c30f3178535fa98b61adea22b3c0432cbbcc87609a77e9b61dd00817a98c'
BASE_ZIP = 'c691a0056fed108356f2f36f3ef1536b876acea70156d6d0a2011304cd48683c'


MARKERS = (b'gpu-turnip', b'TurnipMetal', b'keyboard-cover-attached',
           b'lqfix ip=', b'lqfix activity=', b'liuqin touch: recovery')


@dataclass(repr=False)
class Payload:
    seed: bytes
    identity: str
    board: tuple
    args: list
    addon: bytes
    trust: bytes
    markers: set


def require(ok, label):
    if not ok:
        raise ValueError(label)


def payload(image):
    require(4096 < len(image) <= 192 * 1024**2 and image[:8] == b'ANDROID!', 'mac001 boot image size/magic')
    kernel, _, size, _, second = struct.unpack_from('<5I', image, 8)
    require(struct.unpack_from('<II', image, 36) == (4096, 2), 'Android v2 page layout')
    recover, offset, header, dtb = struct.unpack_from('<IQII', image, 1632)
    require(kernel and dtb and not (second or recover or offset) and header == 1660, 'unexpected boot layout')
    require(image[64:576].rstrip(b'\0') == b'console=null' and not any(image[608:1632]), 'Android command line')
    start = 4096 + ((kernel + 4095) & ~4095)
    require(start + ((size + 4095) & ~4095) + ((dtb + 4095) & ~4095) == len(image), 'truncated or padded image')
    data = memoryview(image)[start:start + size]
    require(size >= 0x460, 'truncated ramdisk')
    (magic, version, count, virt, entry, tree, tree_size, kernel_end, phys, mem,
     boot, boot_size, used_end) = struct.unpack_from('<8sII10Q', data)
    require((magic, version) == (b'LIUQIN03', 3) and 0 < count < 470, 'shim layout')
    require((phys, mem) == (0x840000000, 0x13fe00000) and virt % 0x4000000 == 0, 'not liuqin 8 GiB')
    require(virt <= entry < kernel_end <= tree < boot and boot_size == 16384 and
            phys + boot - virt + boot_size == used_end <= phys + mem, 'invalid kernel or boot window')
    args, sep, padding = bytes(data[96:0x460]).partition(b'\0')
    require(sep and not any(padding) and len(args) <= 1000, 'invalid or long command line')
    tokens = args.decode('ascii').split()
    require(not any(t.startswith(('data-reset', 'ufsbench', 'vc-text=', 'setup=')) or t == '-v' or
                    'userdata' in t for t in tokens), 'not an ordinary update')
    require(len({t.partition('=')[0] for t in tokens}) == len(tokens), 'duplicate boot argument')
    required = {'ufsroot=hfs', 'data-persist=2', 'log=1', 'ethernet=1', 'wifi=1', 'bluetooth=1',
                'touch=4', 'touch-fw=1', 'touch-hid=1', 'backlight=1', 'gpu-metal=1', 'gpu-addon=1',
                'gpu-dcvs=1', 'vsync=120', 'vsync-fixed=1'}
    require(required.issubset(tokens), 'missing ordinary boot options')
    segments, ranges, markers = {}, [], set()
    cursor = 0x460 + 32 * count
    for i in range(count):
        va, vs, off, length = struct.unpack_from('<4Q', data, 0x460 + 32*i)
        require(virt <= va < va+vs <= boot and length <= vs and off == cursor and off+length <= size, 'bad segment')
        require(not any(va < hi and lo < va+vs for lo, hi in ranges), 'overlapping segments')
        ranges.append((va, va+vs))
        cursor = (off + length + 15) & ~15
        segments[va] = data[off:off+length]
        # A cmdline switch or an addon name is not proof of kernel support.
        if va+vs <= kernel_end:
            markers.update(tag for tag in MARKERS if image.find(tag, start+off, start+off+length) >= 0)
    require(cursor == size and tree in segments, 'invalid segment table')
    root, end = adt.parse(bytes(segments[tree]))
    require(end == tree_size == len(segments[tree]), 'ADT length')
    chosen, = [c for c in root.children if c.name == 'chosen']
    mapping, = [c for c in chosen.children if c.name == 'memory-map']
    require(chosen.prop('ephemeral-storage') is None and mapping.prop('RAMDisk') is None, 'unexpected storage layout')
    require(chosen.prop('darwinboot-memory-size') == struct.pack('<Q', mem) and
            chosen.prop('darwinboot-memory-outside') == struct.pack('<QQ', 0x800000000, 0x30000000) and
            chosen.prop('dram-base') == struct.pack('<Q', 0x80000000) and
            chosen.prop('dram-size') == struct.pack('<Q', 0xa00000000), 'incorrect 5886 MiB ADT')
    manifest = chosen.prop('boot-manifest-hash')
    require(manifest and len(manifest) == 48 and any(manifest), 'missing root policy identity')
    board = (chosen.prop('unique-chip-id'), root.prop('serial-number'), root.prop('mlb-serial-number'),
             chosen.prop('mlb-serial-number'))
    require(all(board) and len(board[0]) == 8 and int.from_bytes(board[0], 'little') > 1, 'missing board identity')

    components = {}
    for key in ('PackedRAMDisk', 'TrustCache', 'GpuAddon', 'RootPolicies'):
        props = [value for name, _, value in mapping.props if name == key]
        require(len(props) == 1 and len(props[0]) == 16, 'ambiguous ' + key)
        address, length = struct.unpack('<QQ', props[0])
        va = address - phys + virt
        require(va > tree and va in segments and len(segments[va]) == length and length, 'bad ' + key)
        components[key] = va
    require(len(set(components.values())) == 4, 'aliased components')
    seed = bytes(segments[components['PackedRAMDisk']])
    logical, extents = packed.regions(seed)
    require(logical == 200 * 1024**3, 'expected 200 GiB')
    return Payload(seed, packed.seed_identity(logical, extents), board, tokens,
                   bytes(segments[components['GpuAddon']]), bytes(segments[components['TrustCache']]), markers)


def baseline(path):
    if path.suffix == '.zip':
        require(path.stat().st_size == 136327784 and hashlib.sha256(path.read_bytes()).hexdigest() == BASE_ZIP,
                'wrong run 73 artifact')
        with zipfile.ZipFile(path) as archive:
            require(archive.namelist().count(NORMAL) == 1 and archive.getinfo(NORMAL).file_size == 184107008, 'wrong artifact member')
            img = archive.read(NORMAL)
    else:
        require(path.stat().st_size == 184107008, 'wrong reference length')
        img = path.read_bytes()
    require(hashlib.sha256(img).hexdigest() == BASE_IMG, 'not the ordinary run 73 image')
    return payload(img)


def verify_addon(blob):
    require(len(blob) >= 24 and blob[:8] == b'NGPUADD2' and struct.unpack_from('<Q', blob, 16)[0] == len(blob),
            'invalid addon header')
    read = runpy.run_path(str(CORE / 'scripts/addon-add-dir.py'))['read']
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / 'gpu.bin'
        path.write_bytes(blob)
        records = read(path)
    files = {n: body for n, _, body in records}
    executable = {n for n, mode, _ in records if mode & 0o111}
    require(len(records) == len(files), 'duplicate addon entries')
    required = ['GPUBundles/NativeAdrenoMetal.bundle/Contents/MacOS/NativeAdrenoMetal',
                'GPUBundles/TurnipMetal.bundle/Contents/MacOS/TurnipMetal',
                'GPUBundles/TurnipMetal.bundle/Contents/Resources/libAdrenoCompiler.dylib',
                'GPUBundles/TurnipMetal.bundle/Contents/Info.plist',
                'Library/Input Methods/UnixNUTouchKeyboard.app/Contents/Info.plist',
                'bin/unixnu-osk', 'Library/LaunchAgents/org.unixnu.osk.plist',
                'Library/Input Methods/UnixNUTouchKeyboard.app/Contents/MacOS/UnixNUTouchKeyboard',
                'Library/LaunchDaemons/org.unixnu.finder-windows.plist',
                'bin/unixnu-wpa_supplicant', 'Library/LaunchDaemons/org.unixnu.wifi.supplicant.plist']
    for name in required:
        require(files.get(name), 'absent component: ' + name)
        if '/MacOS/' in name or name.startswith('bin/'):
            require(name in executable, 'not executable: ' + name)
    agent = plistlib.loads(files['Library/LaunchAgents/org.unixnu.osk.plist'])
    require(agent.get('RunAtLoad') is True and agent.get('Label') == 'org.unixnu.osk' and
            agent.get('ProgramArguments') == ['/private/var/ngpu/bin/unixnu-osk'], 'incorrect keyboard launch agent')
    info = plistlib.loads(files['Library/Input Methods/UnixNUTouchKeyboard.app/Contents/Info.plist'])
    require(info.get('CFBundleExecutable') == 'UnixNUTouchKeyboard', 'incorrect touch keyboard executable')
    for fw in ('amss.bin', 'amss20.bin', 'board-2.bin', 'm3.bin', 'regdb.bin', 'bdwlan.elf', 'bdwlang.elf'):
        require(len(files.get('firmware/ath11k/WCN6855/hw2.0/' + fw, b'')) > 4096, 'missing WCN6855 firmware: ' + fw)
    meta = json.loads(files['GPUBundles/NativeAdrenoMetal.bundle/Contents/Resources/gpu-build.json'])
    require(meta['driver'] == 'NativeAdrenoMetalV2', 'missing Native V2')


def check(reference, candidate):
    require(candidate.seed == reference.seed and candidate.identity == reference.identity,
            'Data seed differs from installation')
    require(candidate.board == reference.board, 'board identity differs from installation')
    # Match the original A configuration. On #68 fast-charge authentication is already on by default.
    expected = set(reference.args) - {'charge-auth=1', 'gpu-dcvs-min=1'}
    expected.update(('gpu-turnip=0', 'gpu-dcvs-min=5', 'mem-speed=1'))
    require(sorted(candidate.args) == sorted(expected), 'unexpected update arguments')
    for marker in MARKERS:
        require(marker in candidate.markers, 'missing kernel marker: ' + marker.decode())
    verify_addon(candidate.addon)


def verify_inputs(candidate, runtime_dir, config_path, seed):
    # Native-runtime stages the keyboard last, then collects trust entries for the final addon.
    # Check those exact outputs reached the ADT, not a stale first-pass runtime from another build.
    require(candidate.addon == (runtime_dir / 'desktop-addon.bin').read_bytes(), 'stale runtime addon')
    require(candidate.trust == (runtime_dir / 'owner-trust.bundle').read_bytes(), 'stale runtime trust bundle')
    sys.path.insert(0, str(CORE / 'scripts'))
    from unixnu import config, runtime
    settings = config.parse_config(config_path.read_text(encoding='utf8'))
    require(settings.get('XNU_OWNER_DATA_MOUNT') is True and
            settings.get('XNU_OWNER_DATA_VOLUME_UUID') == runtime.seed_uuid(CORE, seed),
            'compiled configuration does not match the APFS volume')
    require(seed.read_bytes() == candidate.seed, 'seed changed during build')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', type=Path, help='run 73 artifact ZIP or its exact ordinary IMG')
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument('--extract', type=Path, help='write only the original packed seed, exclusively')
    action.add_argument('--check', type=Path, help='check an update against the original before publishing')
    parser.add_argument('--build-inputs', nargs=3, type=Path, metavar=('RUNTIME', 'CONFIG', 'SEED'),
                        help='also match the final runtime, kernel configuration and seed from this build')
    args = parser.parse_args()
    if args.build_inputs and not args.check:
        parser.error('--build-inputs requires --check')
    reference = baseline(args.reference)
    if args.extract:
        args.extract.parent.mkdir(parents=True, exist_ok=True)
        with args.extract.open('xb') as stream:
            stream.write(reference.seed)
        print('Using original 200 GiB packed seed; no new Data created.')
    else:
        require(0 < args.check.stat().st_size <= 192 * 1024**2, 'boot partition capacity')
        candidate = payload(args.check.read_bytes())
        check(reference, candidate)
        if args.build_inputs:
            verify_inputs(candidate, *args.build_inputs)
        print('Verified: matching Data, dual GPU with Native V2 selected, OSK, Wi-Fi and wake markers.')


if __name__ == '__main__':
    main()
