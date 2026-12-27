#!/bin/bash
# Create the 14 GiB mac001 Data seed (core/UniXNU/build/ram-data-14g.dbr) from the 26C5035r IPSW OS image.
# Requires the IPSW to be fetched and `./unixnu tree` to have been run. Needs sudo (macOS template owners).
set -euo pipefail
source "$(dirname "$0")/../env.sh"
SEED="$CORE/build/ram-data-14g.dbr"
if [ -f "$SEED" ]; then
    echo "seed already exists: $SEED (delete it explicitly if you really want to regenerate)"
    exit 0
fi
UUID=$(grep -m1 '^CONFIG_XNU_OWNER_DATA_VOLUME_UUID=' "$DEVICE/configs/liuqin_macos27_defconfig" | cut -d'"' -f2)
if [ -z "$UUID" ]; then echo "cannot read CONFIG_XNU_OWNER_DATA_VOLUME_UUID" >&2; exit 1; fi
cd "$CORE"
DISK=$(python3 - <<'PY'
import sys
sys.path.insert(0, 'scripts')
from unixnu.cli import parser
from unixnu.config import Context
from unixnu.ipsw import Ipsw
ctx = Context(parser().parse_args(['build', 'payload', '-D', '../device']))
print(Ipsw(ctx).disk_image('OS'))
PY
)
# Ipsw.disk_image() logs progress (remote/extracting/download %) to stdout before
# printing the path, so $DISK is multi-line; the OS image path is the last line.
# Passing the whole blob made make-macos-data-seed.py fail with
# "error: not a macOS IPSW system volume" (exit 2).
DISK=$(printf '%s\n' "$DISK" | tail -n 1)
if [ ! -f "$DISK" ]; then echo "OS image not found: $DISK" >&2; exit 1; fi
echo "OS image: $DISK"
echo "UUID: $UUID"
mkdir -p "$(dirname "$SEED")"
sudo python3 scripts/make-macos-data-seed.py "$DISK" "$SEED" \
    --gib 14 --volume-uuid "$UUID" --skip-setup --auto-login \
    --user 'unixnu:liuqin-mac001-test'
echo "seed ready: $SEED"
