// SPDX-License-Identifier: BSD-2-Clause-Patent
// The tablet's Wi-Fi address, from its own number (/chosen unique-chip-id). Host-tested by scripts/check-wifi-address.py.
#pragma once
#include <stdint.h>
#include <string.h>

// Every tablet had this one up to 0.2.0, and two of them in one network took each other's frames. A tablet without a number of its own
// keeps it; so does one started with wifi-address=1.
static const uint8_t kLiuqinSharedAddress[6] = {0x02, 0x4c, 0x51, 0x10, 0x00, 0x01};

// 40 bits of FNV-1a (64 bits, folded) behind 02: locally administered, one station. The same tablet gets the same address every time.
static inline void liuqin_wifi_address(uint64_t chip, bool own, uint8_t out[6]) {
    if (!own) { memcpy(out, kLiuqinSharedAddress, 6); return; }
    static const char label[] = "liuqin Wi-Fi address";
    uint64_t hash = 14695981039346656037ULL;
    for (unsigned i = 0; i < sizeof label - 1; ++i) hash = (hash ^ static_cast<uint8_t>(label[i])) * 1099511628211ULL;
    for (unsigned i = 0; i < 8; ++i) hash = (hash ^ static_cast<uint8_t>(chip >> (8 * i))) * 1099511628211ULL;
    hash ^= hash >> 40;
    out[0] = 0x02;
    for (unsigned i = 1; i < 6; ++i) out[i] = static_cast<uint8_t>(hash >> (8 * (i - 1)));
}
