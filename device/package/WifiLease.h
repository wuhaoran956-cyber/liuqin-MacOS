// SPDX-License-Identifier: BSD-2-Clause-Patent
// Local DHCPv4 client, Ethernet II, before en0 owns an address. RFC 2131 sections 2, 4.1.
// Only process the station's own initial broadcasts. Do not touch renewals or inbound data.
#ifndef LIUQIN_WIFI_LEASE_H
#define LIUQIN_WIFI_LEASE_H
#include <stdint.h>
#include <stddef.h>
static inline unsigned mac001_u16(const uint8_t *p) { return ((unsigned)p[0] << 8) | p[1]; }
static inline bool mac001_lease_prefix(const uint8_t *e, size_t n) {
    if (n < 286 || n > 1514 || e[12] != 8 || e[13] || e[14] != 0x45 || e[23] != 17) return false;
    if (mac001_u16(e+16) != n-14 || (mac001_u16(e+20) & 0xbfff) || mac001_u16(e+38) != n-34 ||
        mac001_u16(e+34) != 68 || mac001_u16(e+36) != 67) return false;
    for (unsigned i=0; i<6; ++i) if (e[i] != 255) return false;
    for (unsigned i=0; i<4; ++i) if (e[26+i] || e[30+i] != 255) return false;
    return true;
}
// Return 1 when changed, 2 when broadcast was already requested, -1 on an identity
// mismatch, otherwise 0. The caller only supplies a private copy, never a shared mbuf.
static inline int mac001_lease_prepare(uint8_t *e, size_t n, const uint8_t mac[6]) {
    if (!mac001_lease_prefix(e,n)) return 0;
    uint8_t *b=e+42;
    if (b[0]!=1 || b[1]!=1 || b[2]!=6 || b[3] || b[236]!=99 || b[237]!=130 || b[238]!=83 || b[239]!=99) return 0;
    for (unsigned i=12;i<28;++i) if (b[i]) return 0;  // ciaddr, yiaddr, siaddr and giaddr
    const size_t len=n-42;
    unsigned kind=0;
    for (size_t i=240; i<len;) {
        const unsigned tag=b[i++];
        if (tag==255) break;
        if (!tag) continue;
        if (i==len) return 0;
        const unsigned size=b[i++];
        if (size>len-i) return 0;
        if (tag==53) { if (size!=1 || kind) return 0; kind=b[i]; }
        i+=size;
    }
    if (kind!=1 && kind!=3) return 0;
    for (unsigned i=0; i<6; ++i) if (e[6+i]!=mac[i] || b[28+i]!=mac[i]) return -1;
    if (b[10]&0x80) return 2;
    b[10]|=0x80;
    // Recompute nonzero UDP checksums over the IPv4 pseudo-header and complete UDP
    // datagram (including any odd trailing byte). A zero field stays disabled.
    if (e[40] || e[41]) {
        e[40]=e[41]=0;
        uint32_t sum=17u+(uint32_t)(n-34);
        size_t i=26;
        for (;i+1<n;i+=2) sum+=mac001_u16(e+i);
        if (i<n) sum+=(uint32_t)e[i]<<8;
        while (sum>>16) sum=(sum&65535)+(sum>>16);
        const unsigned c=sum==65535 ? 65535u : (65535u-sum);
        e[40]=(uint8_t)(c>>8); e[41]=(uint8_t)c;
    }
    return 1;
}
#endif
