#!/usr/bin/env python3
"""Host test of device/package/WifiAddress.h: one address per tablet, stable, and a unicast locally administered address."""
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TEST = r"""
#include <cassert>
#include <cstdio>
#include <set>
#include <string>
#include "WifiAddress.h"
static std::string of(uint64_t chip, bool own = true) {uint8_t a[6]; liuqin_wifi_address(chip, own, a); return std::string(reinterpret_cast<char *>(a), 6);}
int main() {
    const std::string shared(reinterpret_cast<const char *>(kLiuqinSharedAddress), 6);
    assert(of(0x1122334455, false) == shared && of(0x1122334455) != shared);
    std::set<std::string> seen;
    for (uint64_t chip = 1; chip <= 200000; ++chip) {
        const std::string a = of(0x100000000000ULL + chip);
        assert(a[0] == 2 && a == of(0x100000000000ULL + chip));
        seen.insert(a);
        assert(static_cast<uint8_t>(((a[0] ^ 4) & 0xfc) | 2) == 6);
    }
    assert(seen.size() == 200000);
    std::puts("wifi address: 200000 tablets, 200000 addresses");
}
"""
with tempfile.TemporaryDirectory() as folder:
    source, program = Path(folder, 'test.cpp'), Path(folder, 'test')
    source.write_text(TEST)
    subprocess.run(['c++', '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror',
                    '-I', str(ROOT / 'device/package'), str(source), '-o', str(program)], check=True)
    subprocess.run([str(program)], check=True)
source = (ROOT / 'device/package/ShengEthernet.cpp').read_text()
assert 'liuqin_wifi_address(' in source, 'en0 takes its address from WifiAddress.h'
wifi = (ROOT / 'device/drivers/LiuqinWifi/LiuqinWifiPlatform.cpp').read_text()
assert 'sheng_ethernet_radio_address' in wifi and 'kEarlyMac' not in wifi
