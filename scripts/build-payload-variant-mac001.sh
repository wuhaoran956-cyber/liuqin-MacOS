#!/bin/bash
# Pack the mac001 HFS payload variant (main: persistent data; init: add data-reset=1) from the
# UniXNU FAT payload into a LIUQIN03 shim boot image.
set -euo pipefail
source "$(dirname "$0")/../env.sh"
VARIANT="${1:?usage: build-payload-variant-mac001.sh main|init}"
case "$VARIANT" in
    main) OUT="$LIUQIN_MAC/images/shim-boot-liuqin-mac001.img"; JSON="liuqin-mac001-payload.json" ;;
    init) OUT="$LIUQIN_MAC/images/shim-boot-liuqin-mac001-hfs-init.img"; JSON="liuqin-mac001-payload-hfs-init.json" ;;
    *) echo "unknown variant: $VARIANT" >&2; exit 2 ;;
esac
WORK="$LIUQIN_MAC/build/mac001/$VARIANT"
PAYLOAD_DIR="$CORE/out/liuqin/macos-27.3-26C5035r/liuqin_macos27/payload"
FAT="$PAYLOAD_DIR/payload.img"
[ -f "$FAT" ] || { echo "missing $FAT; build payload first" >&2; exit 1; }
rm -rf "$WORK/payload" "$WORK/raw"
mkdir -p "$WORK/raw" "$WORK/payload" "$LIUQIN_MAC/images"
# mtools on this host lists the FAT root but cannot descend into EFI; 7-Zip reads the same FAT32 image.
7z x -y -o"$WORK/raw" "$FAT" 'EFI/UniXNU/Payloads/*' >/dev/null
RAW="$WORK/raw/EFI/UniXNU/Payloads"
for f in kernel.macho kernel.macho.adt kernel.macho.trustcache kernel.macho.gpuaddon kernel.macho.vroot scratch-data.img; do
    if [ -f "$RAW/$f" ]; then
        cp -f "$RAW/$f" "$WORK/payload/$f"
    elif [ "$f" != kernel.macho.gpuaddon ] && [ "$f" != kernel.macho.vroot ]; then
        echo "payload is missing required component $f" >&2; exit 1
    fi
done
CMDLINE=$(python3 - "$PAYLOAD_DIR/payload.json" "$WORK/payload" <<'PY'
import json,os,sys
from pathlib import Path
args = json.load(open(sys.argv[1]))['kernel_args']
assert 'ethernet=1' in args.split(), 'missing TimeSync identity interface'
if 'log-bluetooth=2' in args.split() and (Path(os.environ['LIUQIN_MAC']) / 'migration/build/mac001-wcn/bin/unixnu-wpa_supplicant').is_file():
    import os, runpy
    from pathlib import Path
    root = Path(os.environ['LIUQIN_MAC'])
    addon = runpy.run_path(str(root/'core/UniXNU/scripts/addon-add-dir.py'))
    paths = {n for n, _, _ in addon['read'](Path(sys.argv[2])/'kernel.macho.gpuaddon')}
    expected = {'sbin/bluetoothd','sbin/BlueTool','lib/QcaBTType0.dylib','sbin/QcaBluetooth.runtime',
                'firmware/qca/hpbtfw21.tlv','firmware/qca/hpnv21.bin','firmware/qca/hpnv21g.bin'}
    if expected - paths:
        sys.exit(f'missing Bluetooth payload entries: {expected - paths}')
    if 'wifi=1' in args.split():
        expected = {'bin/unixnu-wpa_supplicant','bin/wpa_cli','etc/wifi/wpa_supplicant.conf',
                    'Library/LaunchDaemons/org.unixnu.wifi.supplicant.plist'}
        expected.update('firmware/ath11k/WCN6855/hw2.0/'+n for n in ('amss.bin','amss20.bin','board-2.bin','m3.bin','regdb.bin','bdwlan.elf','bdwlang.elf'))
        if expected - paths:
            sys.exit(f'missing Wi-Fi payload entries: {expected - paths}')
print(args)
PY
)
# XNU classifies physical addresses with the inclusive /chosen DRAM range
# [dram-base, dram-base + dram-size).  liuqin RAM is not contiguous from the
# kernel-owned high bank: the display/audio low-media window at 0xfc000000 and
# the high bank at 0x840000000 must both be inside that range.  The old
# high-bank-only range made kIOMapWriteCombineCache map low-media addresses as
# non-DRAM Device-GRE, and AudioProbe's first write-combined buffer clear hung
# the kernel.  Match upstream's verified SM8475 range (0x80000000..0x1080000000)
# without moving the owned phys_base/window used by the shim.
DRAM_ARGS=(--dram-base 0x80000000 --dram-size 0xa00000000 --liuqin-8g)
ARGS=("$WORK/payload/kernel.macho" "$WORK/payload/kernel.macho.adt" "$WORK/liuqin-mac001-payload.bin"
      --cmdline "$CMDLINE" --trustcache "$WORK/payload/kernel.macho.trustcache"
      --info "$WORK/$JSON" --development-manifest "${DRAM_ARGS[@]}")
[ -f "$WORK/payload/scratch-data.img" ] && ARGS+=(--data "$WORK/payload/scratch-data.img")
[ -f "$WORK/payload/kernel.macho.gpuaddon" ] && ARGS+=(--addon "$WORK/payload/kernel.macho.gpuaddon")
[ -f "$WORK/payload/kernel.macho.vroot" ] && ARGS+=(--root-policies "$WORK/payload/kernel.macho.vroot")
python3 "$LIUQIN_MAC/shim-tools/mkpayload_v3.py" "${ARGS[@]}"
"$LIUQIN_MAC/scripts/pack-shim-mac001.sh" "$WORK/liuqin-mac001-payload.bin" "$OUT"
