// SPDX-License-Identifier: BSD-2-Clause-Patent
// Build on a host with: c++ -std=c++17 wifi_lease_host.cpp -o lease-test
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <assert.h>
#include "../WifiLease.h"
#include "../TouchActivity.h"
static const uint8_t station[] = {2,4,6,8,10,12};
static void put(uint8_t *p,unsigned n) {p[0]=n>>8; p[1]=n;}
static uint16_t check(const uint8_t *e,size_t len) {
    unsigned s=17u+unsigned(len-34);
    for (size_t i=26;i<len;i++) s+=unsigned(e[i])<<((i&1)?0:8);
    while(s>>16) s=(s&65535)+(s>>16);
    return (uint16_t)~s;
}
static void init(uint8_t *e,size_t n,unsigned kind) {
    memset(e,0,n);memset(e,255,6);memcpy(e+6,station,6);e[12]=8;e[14]=0x45;put(e+16,n-14);e[23]=17;
    memset(e+30,255,4);put(e+34,68);put(e+36,67);put(e+38,n-34);e[42]=1;e[43]=1;e[44]=6;
    memcpy(e+70,station,6); e[278]=99;e[279]=130;e[280]=83;e[281]=99;e[282]=0;e[283]=53;e[284]=1;e[285]=kind;e[286]=255;
    put(e+40,check(e,n));
}
int main() {
    uint8_t e[620], orig[620]; int fails=0;
    init(e,342,1);if(mac001_lease_prepare(e,342,station)!=1 || e[52]!=128) {puts("FAIL: initial DISCOVER still requests unicast"); ++fails;}
    unsigned inactive=0; mac001_touch_active(&inactive,0,false);
    if(!mac001_touch_active(&inactive,1,false)) {puts("FAIL: inactive -> active with no backlight edge missed"); ++fails;}
    if(fails) return 1;
    for (unsigned n=287;n<600;++n) for(unsigned kind=1;kind<=3;kind+=2) {
        init(e,n,kind);memcpy(orig,e,n);assert(check(e,n)==0);
        assert(mac001_lease_prepare(e,n,station)==1 && check(e,n)==0 && e[52]==128);
        for(unsigned i=0;i<n;++i) if(i!=40 && i!=41 && i!=52) assert(e[i]==orig[i]);
        memcpy(orig,e,n);assert(mac001_lease_prepare(e,n,station)==2 && !memcmp(e,orig,n));
    }
    init(e,342,3);put(e+40,0);assert(mac001_lease_prepare(e,342,station)==1 && e[40]==0 && e[41]==0);
    for (unsigned truncated=0;truncated<342;truncated++) {
        init(e,342,1);memcpy(orig,e,342);assert(mac001_lease_prepare(e,truncated,station)==0 && !memcmp(orig,e,342));
    }
    const unsigned offsets[]={0,6,12,14,17,20,23,26,30,35,37,39,42,43,44,45,54,66,70,278,281,284,285};
    for(unsigned off:offsets) {
        init(e,342,1); e[off]^=1; put(e+40,0);memcpy(orig,e,342);
        assert(mac001_lease_prepare(e,342,station)<=0 && !memcmp(orig,e,342));
    }
    init(e,342,1);e[284]=255;assert(mac001_lease_prepare(e,342,station)==0);
    init(e,342,1);e[70]^=1;assert(mac001_lease_prepare(e,342,station)==-1);
    init(e,342,1);e[285]=8;assert(mac001_lease_prepare(e,342,station)==0);
    init(e,342,1);e[52]=128;put(e+40,0);assert(mac001_lease_prepare(e,342,station)==2);
    assert(!mac001_touch_active(&inactive,1,false));assert(!mac001_touch_active(&inactive,0,false));
    assert(!mac001_touch_active(&inactive,1,true));assert(!mac001_touch_active(&inactive,1,false));
    assert(!mac001_touch_active(&inactive,0,false));assert(!mac001_touch_active(&inactive,-1,false));
    assert(mac001_touch_active(&inactive,1,false));assert(!mac001_touch_active(&inactive,1,false));
    puts("PASS mac001: DHCP lease flags, checksum, length, exclusions, identity and PM event gating");
    return 0;
}
