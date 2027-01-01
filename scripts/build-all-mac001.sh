#!/bin/bash
# Rebuild the complete liuqin macOS 27.3 mac001 image set from a prepared checkout.
# Full first-time preparation is documented in docs/BUILD-mac001.md.
# On this branch boot-only builds require MAC001_UPDATE_FROM (the run 73 ZIP or ordinary IMG).
# They build and verify only the persistent main variant; never use an installation seed.
# Usage: bash scripts/build-all-mac001.sh            (kernel + payloads + verify + release)
#        SKIP_METAL=1 bash scripts/build-all-mac001.sh  (reuse existing runtime-wifi addon/trust)
set -euo pipefail
source "$(dirname "$0")/../env.sh"
ROOT="$LIUQIN_MAC"
OUT="$CORE/out/liuqin/macos-27.3-26C5035r/liuqin_macos27"
TREE="$OUT/tree"
if [ -f "$ROOT/migration/build/mac001-wcn/bin/unixnu-wpa_supplicant" ] && [ -f "$ROOT/migration/build/vendor-qca6490/amss.bin" ]; then
    RUNTIME_ARGS=(--wireless)
    RUNTIME="$ROOT/migration/build/runtime-wifi"
else
    RUNTIME_ARGS=()
    RUNTIME="$ROOT/migration/build/runtime"
fi
variants=(main init)
if [ "${MAC001_UPDATE_FROM+x}" = x ] || [ "${SKIP_HFS_ROOT:-0}" = 1 ]; then
    : "${MAC001_UPDATE_FROM:?boot-only update requires the run 73 reference}"
    if [ "${SKIP_HFS_ROOT:-0}" != 1 ] || [ "${SKIP_METAL:-0}" != 0 ] || [ "${DATA_SEED+x}" = x ] ||
       [ -z "${LIUQIN_TURNIP_METAL:-}" ] || [ "$RUNTIME" != "$ROOT/migration/build/runtime-wifi" ]; then
        echo 'update requires SKIP_HFS_ROOT=1, fresh dual Metal, wireless, and no DATA_SEED override' >&2
        exit 1
    fi
    variants=(main)
    SEED="$ROOT/build/mac001/update73/seed.dbr"
    python3 "$ROOT/scripts/mac001-update.py" "$MAC001_UPDATE_FROM" --extract "$SEED"
else
    SEED="${DATA_SEED:-$CORE/build/ram-data-14g.dbr}"
fi
LOG_DIR="$ROOT/logs"
mkdir -p "$LOG_DIR"

if [ ! -f "$SEED" ]; then
    echo "missing Data seed: $SEED" >&2
    exit 1
fi

# The vendored AppleKeyStoreState driver rejects SecureToken selectors unless this patch is present.
# mac001 compiles core/UniXNU directly. That directory is not its own git checkout, so apply with patch(1).
AKS_DIR="$CORE/drivers/AppleKeyStoreState"
AKS_PATCH="$ROOT/patches/applekeystorestate/0001-securetoken.patch"
if [ -f "$AKS_PATCH" ]; then
    if patch -d "$AKS_DIR" -p1 --dry-run --forward --silent < "$AKS_PATCH" >/dev/null 2>&1; then
        patch -d "$AKS_DIR" -p1 --forward --silent < "$AKS_PATCH"
    elif ! grep -q NATIVE_AKS_SECURETOKEN "$AKS_DIR/NativeKeyStoreEvents.cpp" || [ ! -f "$AKS_DIR/NativeKeyStoreSecureToken.h" ]; then
        echo "error: AppleKeyStoreState SecureToken patch does not apply cleanly: $AKS_PATCH" >&2
        exit 1
    fi
fi

# First-time tree / IPSW extraction. Safe to repeat: unixnu reuses caches.
if [ ! -d "$TREE" ]; then
    ( cd "$CORE"
      ./unixnu defconfig liuqin_macos27_defconfig -D ../device
      ./unixnu fetch
      ./unixnu ipsw fetch
      ./unixnu tree )
fi

# First pass only: build the upstream runtime request/default addon, which the custom
# NativeMetal injection in native-runtime-mac001.py consumes.
if [ ! -f "$OUT/runtime/desktop-addon.bin" ] || [ ! -f "$OUT/runtime/request.json" ]; then
    echo "== first-pass kernel/runtime (generates runtime/request.json + desktop-addon.bin) =="
    ( cd "$CORE" && ./unixnu build kernel runtime -D ../device --data-ramdisk "$SEED" ) \
        > "$LOG_DIR/build-kernel-bootstrap.log" 2>&1 || { tail -80 "$LOG_DIR/build-kernel-bootstrap.log"; [ -f "$OUT/logs/runtime.log" ] && tail -80 "$OUT/logs/runtime.log"; exit 1; }
fi

if [ "${SKIP_METAL:-0}" != 1 ]; then
    echo "== NativeMetal plugin =="
    python3 "$ROOT/migration/scripts/build-native-metal-plugin.py" \
        --source "$ROOT/migration/drivers/NativeMetal" --target macos27 \
        --work "$ROOT/migration/build/native-metal-v2-work" --no-seed-cache \
        --mesa-arm64e "$ROOT/migration/build/mesa-tu-macos27" \
        --mesa-src "$ROOT/migration/.cache/mesa-work" \
        --mesa-host "$ROOT/migration/build/mesa-compiler-host" \
        > "$LOG_DIR/build-native-metal.log" 2>&1
    if [ -n "${LIUQIN_TURNIP_METAL:-}" ]; then
        echo "== TurnipMetal bundle ($LIUQIN_TURNIP_METAL) =="
        if [ ! -f "$LIUQIN_TURNIP_METAL/Contents/MacOS/TurnipMetal" ] || \
           [ ! -f "$LIUQIN_TURNIP_METAL/Contents/Resources/libAdrenoCompiler.dylib" ]; then
            echo "LIUQIN_TURNIP_METAL is not a valid TurnipMetal.bundle: $LIUQIN_TURNIP_METAL" >&2
            exit 1
        fi
    else
        echo "== TurnipMetal bundle not set; packing m2v NativeAdrenoMetal only =="
    fi
    echo "== runtime addon + owner trust (${RUNTIME_ARGS[*]:-base}) =="
    python3 "$ROOT/scripts/native-runtime-mac001.py" ${RUNTIME_ARGS[@]+"${RUNTIME_ARGS[@]}"} \
        > "$LOG_DIR/runtime-wifi.log" 2>&1
fi

if [ ! -f "$RUNTIME/desktop-addon.bin" ] || [ ! -f "$RUNTIME/owner-trust.bundle" ]; then
    echo "missing $RUNTIME inputs (run without SKIP_METAL=1 first)" >&2
    exit 1
fi

echo "== kernel =="
( cd "$CORE"
  ./unixnu build kernel -D ../device \
    --data-ramdisk "$SEED" \
    --owner-trust-cache "$RUNTIME/owner-trust.bundle" \
    --gpu-addon "$RUNTIME/desktop-addon.bin" ) \
    > "$LOG_DIR/build-kernel.log" 2>&1 || { tail -40 "$LOG_DIR/build-kernel.log"; exit 1; }

# Root image is only needed if missing; it is generated from the IPSW OS volume.
if [ "${SKIP_HFS_ROOT:-0}" != 1 ] && [ ! -f "$OUT/userdata/userdata-root.img" ]; then
    echo "== root image (SHNGROOT) =="
    ( cd "$CORE" && ./unixnu build userdata -D ../device ) > "$LOG_DIR/build-userdata.log" 2>&1
    python3 "$ROOT/scripts/make-hfs-simg-mac001.py" > "$LOG_DIR/make-hfs-simg.log" 2>&1
fi

echo "== payloads (${variants[*]}) =="
for variant in "${variants[@]}"; do
    extra=()
    [ "$variant" = init ] && extra=(--kernel-arg data-reset=1)
    ( cd "$CORE" && ./unixnu build payload -D ../device \
        --data-ramdisk "$SEED" \
        --owner-trust-cache "$RUNTIME/owner-trust.bundle" \
        --gpu-addon "$RUNTIME/desktop-addon.bin" \
        --unique-chip-id "${MAC001_UCID:-0x4c51000000000001}" ${extra[@]+"${extra[@]}"} ) \
        > "$LOG_DIR/payload-$variant.log" 2>&1 || { tail -30 "$LOG_DIR/payload-$variant.log"; exit 1; }
    bash "$ROOT/scripts/build-payload-variant-mac001.sh" "$variant" >> "$LOG_DIR/payload-$variant.log" 2>&1
done

if [ "${SKIP_HFS_ROOT:-0}" = 1 ]; then
    normal="$ROOT/images/shim-boot-liuqin-mac001.img"
    python3 "$ROOT/scripts/mac001-update.py" "$MAC001_UPDATE_FROM" --check "$normal" \
        --build-inputs "$RUNTIME" "$OUT/.config" "$SEED"
    echo "verified update: $normal"
    exit 0
fi

echo "== verify + release =="
python3 "$ROOT/scripts/verify-hfs-mac001.py"
python3 "$ROOT/scripts/make-release-mac001.py"
echo "done: $ROOT/images/shim-boot-liuqin-mac001*.img"
