#!/usr/bin/env python3
"""Offline regression for mac001-update.py. Pass the original run 73 ordinary IMG or ZIP."""
from dataclasses import replace
from pathlib import Path
import runpy
import struct
import sys
import unittest
import tempfile
from unittest.mock import patch
import zipfile

update = runpy.run_path(str(Path(__file__).with_name('mac001-update.py')))
check = update['check']
parse = update['payload']


class UpdateTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.base = update['baseline'](source)
        if source.suffix == '.zip':
            with zipfile.ZipFile(source) as archive:
                cls.image = bytearray(archive.read(update['NORMAL']))
        else:
            cls.image = bytearray(source.read_bytes())
        kernel = struct.unpack_from('<I', cls.image, 8)[0]
        cls.start = 4096 + ((kernel + 4095) & ~4095)
        cls.args = cls.start + 96
        # Exercise policy as a structure only. Never create an altered boot file.
        args = [t for t in cls.base.args if t not in ('gpu-dcvs-min=1', 'charge-auth=1')]
        args += ['gpu-turnip=0', 'mem-speed=1', 'gpu-dcvs-min=5']
        cls.model = replace(cls.base, args=args, markers=set(update['MARKERS']))

    def reject_bytes(self, offset, value, message):
        old = self.image[offset:offset+len(value)]
        try:
            self.image[offset:offset+len(value)] = value
            with self.assertRaisesRegex(ValueError, message):
                parse(self.image)
        finally:
            self.image[offset:offset+len(value)] = old

    def test_not_an_update(self):
        with self.assertRaisesRegex(ValueError, 'update arguments'):
            check(self.base, self.base)
        with self.assertRaisesRegex(ValueError, 'absent component'):
            update['verify_addon'](self.base.addon)

    def test_boot_options(self):
        for arg in (b'data-reset=1', b'data-reset=2', b'data-reset=0', b'setup=1', b'ufsbench=1', b'-v'):
            with self.subTest(arg=arg):
                self.reject_bytes(self.args, arg+b' ', 'not an ordinary')
        self.reject_bytes(self.args, b'ufsroot=hfs ', 'duplicate')
        self.reject_bytes(self.args, b'x'*1001, 'command line')
        self.reject_bytes(64, b'data-reset=1', 'Android command line')
        self.reject_bytes(self.start + 0x45f, b'1', 'command line')

    def test_layout(self):
        self.reject_bytes(self.start + 0x40, bytes(8), '8 GiB')
        self.reject_bytes(self.start + 0x470, bytes(8), 'bad segment')
        self.reject_bytes(self.start + 0x58, bytes(8), 'boot window')
        self.reject_bytes(1648, bytes(4), 'boot layout')
        with self.assertRaisesRegex(ValueError, 'truncated'):
            parse(self.image[:-4096])

    def test_identity(self):
        with self.assertRaisesRegex(ValueError, 'Data seed'):
            check(self.base, replace(self.model, seed=self.model.seed[:-1]+bytes([self.model.seed[-1] ^ 1])))
        with self.assertRaisesRegex(ValueError, 'Data seed'):
            check(self.base, replace(self.model, identity='different'))
        with self.assertRaisesRegex(ValueError, 'board identity'):
            check(self.base, replace(self.model, board=self.base.board[:1]))

    def test_runtime_pair_and_apfs_config(self):
        config = update['ROOT'] / 'device/configs/liuqin_macos27_defconfig'
        verify = update['verify_inputs']
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            seed = root / 'seed.dbr'
            seed.write_bytes(self.base.seed)
            (root / 'desktop-addon.bin').write_bytes(self.base.addon)
            (root / 'owner-trust.bundle').write_bytes(self.base.trust)
            verify(self.base, root, config, seed)
            for key in ('addon', 'trust'):
                with self.assertRaisesRegex(ValueError, 'stale runtime'):
                    verify(replace(self.base, **{key: b'wrong'}), root, config, seed)
            bad = root / 'wrong-config'
            bad.write_text('CONFIG_XNU_OWNER_DATA_MOUNT=y\nCONFIG_XNU_OWNER_DATA_VOLUME_UUID="wrong"\n')
            with self.assertRaisesRegex(ValueError, 'APFS volume'):
                verify(self.base, root, bad, seed)

    def test_selection_and_markers(self):
        for opt in ('gpu-turnip=1', 'gpu-turnip=0', 'data-reset=1', 'unknown=1'):
            with self.assertRaisesRegex(ValueError, 'update arguments'):
                check(self.base, replace(self.model, args=self.model.args + [opt]))
        for marker in self.model.markers:
            with self.assertRaisesRegex(ValueError, 'missing kernel marker'):
                check(self.base, replace(self.model, markers=self.model.markers - {marker}))
        with patch.dict(check.__globals__, verify_addon=lambda blob: self.assertIs(blob, self.model.addon)):
            check(self.base, self.model)


if __name__ == '__main__':
    source = Path(sys.argv.pop(1))
    unittest.main()
