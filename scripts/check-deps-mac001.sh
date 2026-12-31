#!/bin/bash
# Check host dependencies for the liuqin macOS 27.3 (mac001) build.
# Usage: bash scripts/check-deps-mac001.sh
set -u
source "$(dirname "$0")/../env.sh"
fail=0

have() { command -v "$1" >/dev/null 2>&1; }
check() {
    local name="$1"; shift
    if have "$name"; then
        printf '  OK   %-18s %s\n' "$name" "$(command -v "$name")"
    else
        printf '  MISS %-18s %s\n' "$name" "$*"
        fail=1
    fi
}

echo "== Xcode / SDK =="
if [ -n "${DEVELOPER_DIR:-}" ] && [ -d "$DEVELOPER_DIR" ]; then
    echo "  DEVELOPER_DIR=$DEVELOPER_DIR"
else
    echo "  MISS DEVELOPER_DIR (install Xcode 26.x and run xcode-select)"; fail=1
fi
for sdk in macosx iphoneos; do
    if p="$(xcrun --sdk "$sdk" --show-sdk-path 2>/dev/null)"; then echo "  SDK $sdk: $p"; else echo "  MISS SDK $sdk"; fail=1; fi
done
for t in clang clang++ xcrun xcodebuild; do check "$t" "Xcode command line tools"; done

echo "== Host tools =="
for t in python3 git make cmake ninja dtc mtools 7z glslangValidator ipsw spirv-val unifdef; do
    check "$t" "install via Homebrew (see docs/EXTERNAL-DEPS.md)"
done
if have bison; then
    v=$(bison --version | head -1)
    bv=$(printf '%s\n' "$v" | sed -nE 's/.* ([0-9]+)\.([0-9]+).*/\1 \2/p' | head -1)
    if [ -n "$bv" ] && [ "$(printf '%s\n' "$bv" | awk '{print ($1>3 || ($1==3 && $2>=7)) ? 1 : 0}')" = 1 ]; then
        echo "  OK   bison              $v"
    else
        echo "  MISS bison >= 3.7 ($v; brew install bison; /opt/homebrew/opt/bison/bin must be on PATH)"; fail=1
    fi
else
    echo "  MISS bison >= 3.7 (brew install bison; /opt/homebrew/opt/bison/bin must be on PATH)"; fail=1
fi
for t in llvm-objcopy ld.lld rustc cargo; do check "$t" "Rust llvm-tools / Homebrew llvm"; done
if have cargo && have rustc; then
    if cargo +1.98.0 --version >/dev/null 2>&1 && rustc +1.98.0 --version >/dev/null 2>&1; then
        echo "  OK   rustup +1.98.0     $(command -v cargo)"
    else
        echo "  MISS rustup cargo/rustc proxy (Homebrew rust rejects +1.98.0; put rustup proxies first on PATH)"
        fail=1
    fi
fi
if [ -n "${LLD:-}" ] && [ -x "$LLD" ]; then echo "  OK   LLD=$LLD"; else echo "  MISS ld.lld (set LLD=/path/to/ld.lld)"; fail=1; fi

echo "== Repo-local inputs =="
[ -f "$LIUQIN_MAC/firmware/liuqin-abl.dtb" ] && echo "  OK   firmware/liuqin-abl.dtb" || { echo "  MISS firmware/liuqin-abl.dtb"; fail=1; }
[ -d "$CORE" ] && echo "  OK   core/UniXNU" || { echo "  MISS core/UniXNU"; fail=1; }
[ -d "$LIUQIN_MAC/migration/drivers/NativeMetal" ] && echo "  OK   migration/drivers/NativeMetal" || { echo "  MISS NativeMetal source"; fail=1; }

echo "== Generated inputs (created by first build; not in Git) =="
[ -f "$CORE/out/ipsw/26C5035r/kernelcache.decompressed" ] && echo "  OK   IPSW kernelcache extracted" || echo "  NEED ./unixnu ipsw fetch (or place IPSW manually; see BUILD-mac001.md)"
[ -f "$CORE/build/ram-data-14g.dbr" ] && echo "  OK   14 GiB Data seed" || echo "  NEED Data seed build (see docs/BUILD-mac001.md)"

if [ "$fail" -ne 0 ]; then
    echo "Some dependencies are missing (see docs/EXTERNAL-DEPS.md)."
    exit 1
fi
echo "Host dependency check passed."
