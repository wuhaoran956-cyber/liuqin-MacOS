"""Repack the desktop addon and generate trust from the final signed executables."""
import json
import os
from pathlib import Path
import runpy
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
core = root / 'core/UniXNU'
scripts = core / 'scripts'
runtime = core / 'out/liuqin/macos-27.3-26C5035r/liuqin_macos27/runtime'
import plistlib
wifi = sys.argv[1:] == ['--wireless']
with_bt = wifi or sys.argv[1:] == ['--bluetooth']
if sys.argv[1:] and not with_bt:
    raise SystemExit('usage: native-runtime-mac001.py [--bluetooth|--wireless]')
out = root / 'migration/build' / ('runtime-wifi' if wifi else 'runtime-bt' if with_bt else 'runtime')
out.mkdir(parents=True, exist_ok=True)
plugin = root / 'migration/build/native-metal-plugin-macos27'
request = json.loads((runtime / 'request.json').read_text())
if request['build'] != '26C5035r' or len(request['trust_modules']) != 3:
    raise ValueError('unexpected IPSW trust inputs')
addon = runpy.run_path(str(scripts / 'addon-add-dir.py'))
tools = runpy.run_path(str(scripts / 'build-boot-runtime.py'))
script = tools['script']
prefix = 'GPUBundles/NativeAdrenoMetal.bundle/'
with tempfile.TemporaryDirectory(dir=out) as tmp:
    work = Path(tmp)
    original = addon['read'](runtime / 'desktop-addon.bin')
    if not any(name.startswith(prefix) for name, _, _ in original):
        raise ValueError('missing original desktop GPU bundle')
    script(root / 'migration/scripts/make-gpu-addon.py', '--publish', '--no-daemon',
           '--allow-no-shader-cache', '--prefix', 'GPUBundles',
           work / 'plugin.bin', env=dict(os.environ, ADRENO_PLUGIN_DIR=str(plugin)))
    replacement = addon['read'](work / 'plugin.bin')
    names = {name for name, _, _ in replacement}
    if prefix + 'Contents/MacOS/NativeAdrenoMetal' not in names:
        raise ValueError('missing native plugin executable')
    legacy = (prefix, 'Applications/Shader Cache.app/', 'Library/LaunchDaemons/org.unixnu.shader-cache.install.plist',
              'GPUBundles/NativeAdrenoMetal.primelist')
    files = [item for item in original if not item[0].startswith(legacy) and item[0] not in names]
    candidate = work / 'desktop-addon.bin'
    addon['write'](candidate, files + replacement)
    # Optional TurnipMetal.bundle: keep NativeAdrenoMetal (m2v) as the fallback plugin.
    turnip = os.environ.get('LIUQIN_TURNIP_METAL', '').strip()
    if turnip:
        bundle = Path(turnip)
        executable = bundle / 'Contents/MacOS/TurnipMetal'
        compiler = bundle / 'Contents/Resources/libAdrenoCompiler.dylib'
        info = bundle / 'Contents/Info.plist'
        if not (bundle.is_dir() and executable.is_file() and compiler.is_file() and info.is_file()):
            raise ValueError('LIUQIN_TURNIP_METAL is not a valid TurnipMetal.bundle: ' + turnip)
        combined = work / 'combined-turnip.bin'
        script('addon-add-dir.py', candidate, combined, 'GPUBundles/TurnipMetal.bundle', bundle)
        packed = {name for name, _, _ in addon['read'](combined)}
        required = {
            'GPUBundles/TurnipMetal.bundle/Contents/MacOS/TurnipMetal',
            'GPUBundles/TurnipMetal.bundle/Contents/Resources/libAdrenoCompiler.dylib',
            'GPUBundles/TurnipMetal.bundle/Contents/Info.plist',
            prefix + 'Contents/MacOS/NativeAdrenoMetal',
        }
        if not required.issubset(packed):
            raise ValueError('TurnipMetal packaging missed ' + ', '.join(sorted(required.difference(packed))))
        combined.replace(candidate)
    if with_bt:
        bt = work / 'bluetooth'
        os_work = work / 'os'
        os_work.mkdir()
        component, = (core / 'out/feeds').glob('QcaBluetooth-*')
        with tools['os_mount'](request['os_image'], os_work) as mount:
            script(root / 'device/scripts/build-bluetooth-userspace.py', bt, 'macos27',
                   '--os-root', mount, '--component', component, '--firmware-source', out.parent / 'qca-cache')
        report = json.loads((bt / 'report.json').read_text())
        dirs = report['directories']
        if dirs != {'sbin':'userland/bin', 'lib':'userland/lib', 'firmware/qca':'firmware/qca'}:
            raise ValueError('unexpected Bluetooth layout')
        combined = work / 'combined.bin'
        script('addon-add-dir.py', candidate, combined, *(v for k,p in dirs.items() for v in (k,bt/p)))
        paths = [n for n,_,_ in addon['read'](combined)]
        required = {'sbin/bluetoothd','sbin/BlueTool','lib/QcaBTType0.dylib','sbin/QcaBluetooth.runtime',
                    'firmware/qca/hpbtfw21.tlv','firmware/qca/hpnv21.bin','firmware/qca/hpnv21g.bin'}
        if not required.issubset(paths) or len(paths) != len(set(paths)):
            raise ValueError(f'incomplete or duplicate Bluetooth addon: {required.difference(paths)}')
        combined.replace(candidate)
    if wifi:
        entries = addon['read'](candidate)
        label = 'org.unixnu.wifi.supplicant'
        job = dict(Label=label, RunAtLoad=True, KeepAlive=True, ThrottleInterval=5,
                   StandardOutPath='/tmp/wpa.log', StandardErrorPath='/tmp/wpa.log',
                   ProgramArguments=['/private/var/ngpu/bin/unixnu-wpa_supplicant','-Dsheng','-ien0',
                                     '-c/private/var/ngpu/etc/wifi/wpa_supplicant.conf'])
        entries.extend([('Library/LaunchDaemons/'+label+'.plist',0o644,plistlib.dumps(job)),
                        ('etc/wifi/wpa_supplicant.conf',0o600,b'ctrl_interface=/private/var/ngpu\nap_scan=1\n')])
        for name in ('unixnu-wpa_supplicant','wpa_cli'):
            entries.append(('bin/'+name,0o755,(out.parent/'mac001-wcn/bin'/name).read_bytes()))
        firmware = {
            'amss.bin': 'vendor-qca6490/amss.bin',
            'amss20.bin': 'vendor-qca6490/amss20.bin',
            'board-2.bin': 'board-2.bin',
            'm3.bin': 'vendor-qca6490/m3.bin',
            'regdb.bin': 'vendor-qca6490/regdb.bin',
            'bdwlan.elf': 'vendor-qca6490/bdwlan.elf',
            'bdwlang.elf': 'vendor-qca6490/bd_m81gf.elf',
        }
        for name, source in firmware.items():
            data = (out.parent/source).read_bytes()
            if len(data)<4096 or data.startswith(b'<'):
                raise ValueError('invalid firmware: '+name)
            entries.append(('firmware/ath11k/WCN6855/hw2.0/'+name,0o644,data))
        if len({e[0] for e in entries}) != len(entries):
            raise ValueError('duplicate wireless entry')
        addon['write'](candidate, entries)
    # macOS CoreAudio HAL: build the signed driver bundle and stage it in the addon's /Library/Audio/Plug-Ins/HAL.
    audio = work / 'audio'
    script(root / 'device/scripts/build-sheng-audio-hal.py', audio, 'arm64e-apple-macos27.0')
    bundle = audio / 'ShengAudio.driver'
    if not (bundle / 'Contents/MacOS/ShengAudio').is_file() or not (bundle / 'Contents/Info.plist').is_file():
        raise ValueError('missing macOS audio HAL bundle')
    combined = work / 'combined-audio.bin'
    script('addon-add-dir.py', candidate, combined,
           'Library/Audio/Plug-Ins/HAL/ShengAudio.driver', bundle)
    combined.replace(candidate)
    # Finder reopens its old windows after a restart unless this preference is set once.
    finder = work / 'finder'
    finder.mkdir()
    finder_job = {
        'Label': 'org.unixnu.finder-windows',
        'ProgramArguments': ['/bin/sh', '-c',
            '/usr/bin/defaults read "/Library/Preferences/com.apple.finder ApplePersistenceIgnoreState" >/dev/null 2>&1 || '
            '/usr/bin/defaults write "/Library/Preferences/com.apple.finder ApplePersistenceIgnoreState" -bool true'],
        'RunAtLoad': True,
        'UserName': 'root',
    }
    (finder / 'org.unixnu.finder-windows.plist').write_bytes(plistlib.dumps(finder_job))
    combined = work / 'combined-finder.bin'
    script('addon-add-dir.py', candidate, combined, 'Library/LaunchDaemons', finder)
    combined.replace(candidate)
    # On-screen keyboard: the login agent and the touch keyboard input method.
    osk = work / 'osk'
    osk_bin = osk / 'bin'
    osk_lib = osk / 'Library'
    osk_bin.mkdir(parents=True)
    osk_lib.mkdir()
    sys.path.insert(0, str(root / 'scripts'))
    import liuqin_osk
    liuqin_osk.stage(osk, osk_bin, osk_lib, 16384)
    combined = work / 'combined-osk.bin'
    script('addon-add-dir.py', candidate, combined, 'bin', osk_bin, 'Library', osk_lib)
    packed = {name for name, _, _ in addon['read'](combined)}
    required = {
        'bin/unixnu-osk',
        'Library/LaunchAgents/org.unixnu.osk.plist',
        'Library/Input Methods/UnixNUTouchKeyboard.app/Contents/MacOS/UnixNUTouchKeyboard',
        'Library/LaunchDaemons/org.unixnu.finder-windows.plist',
    }
    if not required.issubset(packed):
        raise ValueError('on-screen keyboard packaging missed ' + ', '.join(sorted(required.difference(packed))))
    combined.replace(candidate)
    hashes = tools['addon_hashes'](candidate, work / 'signed')
    script('bundle-ipsw-trust.py', work / 'apple.bundle', *request['trust_modules'])
    script('trust-append-module.py', work / 'apple.bundle', work / 'owner-trust.bundle', *hashes)
    for name in ('desktop-addon.bin', 'owner-trust.bundle'):
        (work / name).replace(out / name)
