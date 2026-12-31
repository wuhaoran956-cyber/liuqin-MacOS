"""Build the on-screen keyboards' programs (userland/osk): what the tablet types with while neither the keyboard cover nor another keyboard
is there.

unixnu-osk decides which keyboard there is. After the login it is TouchKeyboard.m, an input method of the palette kind that the system tells
of every focus change: it comes up from the bottom when a text has the focus and goes away when none has. On the lock screen, where no input
method hears of a focus, a touch or a button in the corner raises it, in a window space above the lock screen's. At the login window, and
wherever the touch keyboard is not there, it is the system's own Accessibility Keyboard. The settings call for that one is private to the
system's accessibility code, hence the job's entitlements, which UniversalAccessControl.app has too: the first is asked for by the call that
starts the keyboard's program, the second is for writing com.apple.universalaccess. In start 14 the job had only the first; the program ran
and showed no keyboard.

The application goes to /Library/Input Methods, where the system looks for input methods. It types through a HID keyboard that it creates.
Its first entitlement is IOHIDFamily's condition for that. The second is the consent to post events, which macOS asks for too when the
application opens the driver; the system's own keyboard gets it by the same entitlement. In start 16 the application had only the first: the
driver could not be opened (0xe00002e2, "kTCCServicePostEvent would require prompt"), and the system's keyboard stayed."""
from pathlib import Path
import plistlib
import shutil
import subprocess

SOURCE = Path(__file__).resolve().parents[1] / 'userland/osk'
LABEL = 'org.unixnu.osk'
# The system takes only an identifier with .inputmethod. in it for an input method's.
KEYBOARD_ID = 'org.unixnu.inputmethod.touchkeyboard'
KEYBOARD = 'UnixNUTouchKeyboard'
JOB_RIGHTS = {'com.apple.private.accessibility.visuals': True, 'com.apple.private.security.storage.universalaccess': True}
KEYBOARD_RIGHTS = {'com.apple.developer.hid.virtual.device': True, 'com.apple.private.tcc.allow': ['kTCCServicePostEvent']}
APPLICATION = f'Input Methods/{KEYBOARD}.app'   # below /Library
TITLE = {'en': 'On-Screen Keyboard', 'zh-Hans': '屏幕键盘'}
VERSION = '1.0'


def compile_program(source, target, binary, *frameworks):
    binary.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(['xcrun', '--sdk', 'macosx', 'clang', '-target', target, '-Wall', '-Wextra', '-Werror', '-O2', '-fobjc-arc', '-fblocks',
                    f'-DTOUCH_KEYBOARD_ID="{KEYBOARD_ID}"', f'-DTOUCH_KEYBOARD_PRODUCT="{KEYBOARD}"',
                    f'-DTOUCH_KEYBOARD_APP="/Library/{APPLICATION}"', '-Wl,-fatal_warnings', SOURCE / source,
                    *(word for name in ('AppKit', 'Carbon', 'CoreFoundation', 'CoreGraphics', 'Foundation', 'IOKit', *frameworks)
                      for word in ('-framework', name)), '-o', binary], check=True)
    binary.chmod(0o755)


def sign(target, page_size, entitlements, *options):
    subprocess.run(['codesign', '--force', '--sign', '-', '--pagesize', str(page_size), *options, '--entitlements', entitlements, target],
                   check=True)
    subprocess.run(['codesign', '--verify', '--strict', target], check=True)


def rights(work, name, entitlements):
    path = Path(work) / f'{name}.entitlements.plist'
    path.write_bytes(plistlib.dumps(entitlements))
    return path


def stage(work, binaries, library, page_size, target='arm64e-apple-macos27.0'):
    """Put the signed job into binaries, and its plist and the keyboard's application into library, which becomes /Library."""
    binary = Path(binaries) / 'unixnu-osk'
    compile_program('unixnu-osk.m', target, binary)
    sign(binary, page_size, rights(work, 'osk', JOB_RIGHTS), '--identifier', LABEL)
    plist = SOURCE / f'{LABEL}.plist'
    job = plistlib.loads(plist.read_bytes())
    if job['Label'] != LABEL or job['ProgramArguments'] != [f'/private/var/ngpu/bin/{binary.name}']:
        raise SystemExit(f'{plist}: unexpected label or program')
    agents = Path(library) / 'LaunchAgents'
    agents.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(plist, agents / plist.name)
    (agents / plist.name).chmod(0o644)

    application = Path(library) / APPLICATION
    shutil.rmtree(application, ignore_errors=True)
    compile_program('TouchKeyboard.m', target, application / 'Contents/MacOS' / KEYBOARD, 'InputMethodKit', 'QuartzCore')
    info = dict(CFBundleDevelopmentRegion='en', CFBundleDisplayName=TITLE['en'], CFBundleExecutable=KEYBOARD, CFBundleIdentifier=KEYBOARD_ID,
                CFBundleName=TITLE['en'], CFBundlePackageType='APPL', CFBundleInfoDictionaryVersion='6.0', CFBundleVersion=VERSION,
                CFBundleShortVersionString=VERSION, LSMinimumSystemVersion='27.0', LSUIElement=True, InputMethodType='palette',
                ComponentInvisibleInSystemUI=True, InputMethodConnectionName=f'{KEYBOARD_ID}_Connection',
                InputMethodServerControllerClass='TouchKeyboardController', tsInputMethodCharacterRepertoireKey=['Latn'])
    (application / 'Contents/Info.plist').write_bytes(plistlib.dumps(info))
    for language, title in TITLE.items():
        strings = application / f'Contents/Resources/{language}.lproj/InfoPlist.strings'
        strings.parent.mkdir(parents=True)
        strings.write_bytes(plistlib.dumps({'CFBundleDisplayName': title, 'CFBundleName': title}))
    sign(application, page_size, rights(work, 'touch-keyboard', KEYBOARD_RIGHTS))
