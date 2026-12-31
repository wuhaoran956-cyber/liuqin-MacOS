# Portable environment for the liuqin macOS 27.3 (mac001) workspace.
# Source this file from bash:  source ./env.sh
# It deliberately does NOT reference any iPadOS / speaker257 / speaker258 worktree.

if [ -n "${BASH_SOURCE:-}" ]; then
  _liuqin_env_src="${BASH_SOURCE[0]}"
elif [ -n "${ZSH_VERSION:-}" ]; then
  eval '_liuqin_env_src="${(%):-%x}"'
else
  _liuqin_env_src="$0"
fi
LIUQIN_MAC="$(cd "$(dirname "$_liuqin_env_src")" && pwd)"
export LIUQIN_MAC
export DEVICE="$LIUQIN_MAC/device"
export CORE="$LIUQIN_MAC/core/UniXNU"
unset _liuqin_env_src

# Xcode: use the selected developer dir, or /Applications/Xcode.app if present.
if [ -z "${DEVELOPER_DIR:-}" ]; then
  if [ -d /Applications/Xcode.app/Contents/Developer ]; then
    export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
  else
    export DEVELOPER_DIR="$(xcode-select -p 2>/dev/null || true)"
  fi
fi

# Avoid an inherited exported-toolchain SDKROOT (e.g. an old iPhoneOS SDK) forcing the wrong SDK.
unset XNU_SDKROOT PONG_IOS_SDK SDKROOT

# Real llvm-objcopy from rustup's llvm-tools component (the old liuqin-unixnu/bin shim only
# renamed symbols and is intentionally NOT used).
RUST_LLVM="${RUST_LLVM:-}"
if [ -z "$RUST_LLVM" ] && command -v rustc >/dev/null 2>&1; then
  _rust_sysroot="$(rustc --print sysroot 2>/dev/null || true)"
  _rust_host="$(rustc -vV 2>/dev/null | awk '/^host:/{print $2}')"
  if [ -n "$_rust_sysroot" ] && [ -n "$_rust_host" ] && [ -x "$_rust_sysroot/lib/rustlib/$_rust_host/bin/llvm-objcopy" ]; then
    RUST_LLVM="$_rust_sysroot/lib/rustlib/$_rust_host/bin"
  fi
  unset _rust_sysroot _rust_host
fi
if [ -z "$RUST_LLVM" ] && command -v rustup >/dev/null 2>&1; then
  for _tc in stable 1.98.0; do
    _rust_sysroot="$(rustup run "$_tc" rustc --print sysroot 2>/dev/null || true)"
    _rust_host="$(rustup run "$_tc" rustc -vV 2>/dev/null | awk '/^host:/{print $2}')"
    if [ -n "$_rust_sysroot" ] && [ -n "$_rust_host" ] && [ -x "$_rust_sysroot/lib/rustlib/$_rust_host/bin/llvm-objcopy" ]; then
      RUST_LLVM="$_rust_sysroot/lib/rustlib/$_rust_host/bin"
      break
    fi
  done
  unset _tc _rust_sysroot _rust_host
fi
if [ -z "$RUST_LLVM" ]; then
  for _cand in "$HOME"/.rustup/toolchains/*/lib/rustlib/*/bin; do
    if [ -x "$_cand/llvm-objcopy" ]; then
      RUST_LLVM="$_cand"
      break
    fi
  done
  unset _cand
fi
[ -n "$RUST_LLVM" ] && export RUST_LLVM

# Tool search path: repo helper tools, Rust LLVM tools, Cargo, Homebrew (Intel/Apple Silicon),
# Xcode toolchain, then system paths. Override individual tools via environment if needed.
# Optional host-specific extra tool directory (e.g. legacy non-Homebrew tools).
# Never set this to an iPadOS source tree; use it only for standalone host binaries.
_extra_bin="${LIUQIN_EXTRA_BIN:-}"
_ci_venv=""
[ -x "$HOME/.mac001-ci-venv/bin/python3" ] && _ci_venv="$HOME/.mac001-ci-venv/bin:"
# Homebrew rust is a real cargo/rustc and rejects `+1.98.0`. rustup proxies must come first.
# Homebrew rustup is keg-only, so its proxies live in opt/rustup/bin rather than the brew prefix.
export PATH="${_ci_venv}${_extra_bin:+$_extra_bin:}$LIUQIN_MAC/tools:${RUST_LLVM:+$RUST_LLVM:}$HOME/.cargo/bin:/opt/homebrew/opt/rustup/bin:/usr/local/opt/rustup/bin:/opt/homebrew/opt/bison/bin:/opt/homebrew/bin:/usr/local/opt/bison/bin:/usr/local/bin:${DEVELOPER_DIR:+$DEVELOPER_DIR/usr/bin:$DEVELOPER_DIR/Toolchains/XcodeDefault.xctoolchain/usr/bin:}/usr/bin:/bin:/usr/sbin:/sbin"
unset _ci_venv
export PATH="${PATH#:}"
unset _extra_bin

# ELF linker for the aarch64 shim (LLVM lld from Homebrew or a custom path).
if [ -z "${LLD:-}" ]; then
  for _c in "$(command -v ld.lld 2>/dev/null || true)" \
            /opt/homebrew/opt/llvm/bin/ld.lld /usr/local/opt/llvm/bin/ld.lld \
            /opt/homebrew/opt/lld/bin/ld.lld /usr/local/opt/lld/bin/ld.lld; do
    if [ -n "$_c" ] && [ -x "$_c" ]; then LLD="$_c"; break; fi
  done
  unset _c
fi
[ -n "${LLD:-}" ] && export LLD

export UNIXNU_IPSW_JOBS="${UNIXNU_IPSW_JOBS:-32}"
export UNIXNU_KERNELCACHE="${UNIXNU_KERNELCACHE:-$CORE/out/ipsw/26C5035r/kernelcache.decompressed}"
# Framework Python may have no bundled CA store; use the macOS system roots.
export SSL_CERT_FILE="${SSL_CERT_FILE:-/etc/ssl/cert.pem}"
