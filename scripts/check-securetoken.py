#!/usr/bin/env python3
"""Check the software SecureToken (patches/applekeystorestate/0001-securetoken.patch) on a PC.

  python3 scripts/check-securetoken.py <UniXNU tree>/drivers/AppleKeyStoreState

The patch is applied to a copy. The header is compiled against stand-ins for the few kernel interfaces it uses and OpenSSL's
SHA-2, and goes through what opendirectoryd does: make a verifier and a token, check a password, change it, check again after
a restart. What a verifier holds is also computed here with hashlib, apart from the C++ code."""
import hashlib
import hmac
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parents[1]
PATCH = HERE / 'patches/applekeystorestate/0001-securetoken.patch'

STUB = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <set>
#include <string>
#include <vector>
#include <openssl/sha.h>
#define SHA512_BLOCK_LENGTH 128
#define SHA256_BLOCK_LENGTH 64
using IOReturn = int32_t; using IOByteCount = size_t; using user_addr_t = uint64_t; using UInt32 = uint32_t;
#define RC(n, v) constexpr IOReturn n = static_cast<IOReturn>(v)
RC(kIOReturnSuccess, 0); RC(kIOReturnNoMemory, 0xe00002bd); RC(kIOReturnVMError, 0xe00002c0);
RC(kIOReturnBadArgument, 0xe00002c2); RC(kIOReturnNoSpace, 0xe00002d6); RC(kIOReturnNotPermitted, 0xe00002e2);
RC(kIOReturnNotPrivileged, 0xe00002c1);
enum { kIODirectionOut = 2 };
constexpr const char *kIOClientPrivilegeAdministrator = "root";
struct Task { bool root; std::set<std::string> entitlements; };
using task_t = Task *;
struct OSObject { int refs = 1; void retain() { ++refs; } void release() { --refs; } virtual ~OSObject() = default; };
static OSObject gTrue, *kOSBooleanTrue = &gTrue;
struct IOUserClient {
    static OSObject *copyClientEntitlement(task_t t, const char *n) {
        if (!t->entitlements.count(n)) return nullptr;
        gTrue.retain(); return &gTrue;
    }
    static IOReturn clientHasPrivilege(void *t, const char *) { return static_cast<Task *>(t)->root ? kIOReturnSuccess : kIOReturnNotPrivileged; }
};
struct IOMemoryDescriptor : OSObject {
    std::vector<uint8_t> bytes; int wired = 0;
    void release() { if (!--refs) delete this; }
    static IOMemoryDescriptor *withAddress(void *p, size_t n, int) {
        auto *d = new IOMemoryDescriptor; d->bytes.assign((uint8_t *)p, (uint8_t *)p + n); return d;
    }
    size_t getLength() const { return bytes.size(); }
    IOReturn prepare() { ++wired; return 0; }
    IOReturn complete() { --wired; return 0; }
    size_t readBytes(size_t at, void *p, size_t n) { assert(wired); memcpy(p, bytes.data() + at, n); return n; }
    size_t writeBytes(size_t at, const void *p, size_t n) { assert(wired); memcpy(bytes.data() + at, p, n); return n; }
};
struct IOExternalMethodArguments {
    const uint64_t *scalarInput; uint32_t scalarInputCount; uint64_t *scalarOutput; uint32_t scalarOutputCount;
    void *structureOutput; uint32_t structureOutputSize;
    IOMemoryDescriptor *structureOutputDescriptor; uint32_t structureOutputDescriptorSize;
    const void *structureInput; uint32_t structureInputSize; IOMemoryDescriptor *structureInputDescriptor;
};
struct OSDictionary : OSObject {};
static std::vector<std::vector<uint8_t>> gAcm; static bool gAcmThere = true; static IOReturn gAcmReturn = 0;
struct IOService : OSObject {
    static OSDictionary *serviceMatching(const char *n) { assert(!strcmp(n, "AppleCredentialManager")); static OSDictionary d; d.retain(); return &d; }
    static struct OSIterator *getMatchingServices(OSDictionary *);
    IOReturn callPlatformFunction(const char *f, bool, void *in, void *, void *, void *ctx) {
        int32_t pid; memcpy(&pid, ctx, 4); assert(!strcmp(f, "performCommandV3") && pid == -2);
        gAcm.push_back(static_cast<IOMemoryDescriptor *>(in)->bytes); return gAcmReturn;
    }
};
static IOService gAcmService;
struct OSIterator : OSObject { OSObject *getNextObject() { return gAcmThere ? &gAcmService : nullptr; } };
OSIterator *IOService::getMatchingServices(OSDictionary *) { static OSIterator i; i.retain(); return &i; }
#define OSDynamicCast(type, value) dynamic_cast<type *>(value)
static int gAllocated;
static void *IOMallocData(size_t n) { ++gAllocated; return malloc(n); }
static void IOFreeData(void *p, size_t) { --gAllocated; free(p); }
static int copyin(user_addr_t a, void *p, size_t n) { if (!a) return 14; memcpy(p, (const void *)a, n); return 0; }
static void read_random(void *p, unsigned n) { FILE *f = fopen("/dev/urandom", "rb"); assert(f && fread(p, 1, n, f) == n); fclose(f); }
static std::vector<uint8_t> gIdentity;
extern "C" size_t native_aks_device_id(uint8_t *out, size_t cap) {
    if (gIdentity.size() > cap) return 0;
    memcpy(out, gIdentity.data(), gIdentity.size()); return gIdentity.size();
}
'''

TEST = r'''
#include "stub.h"
#include "NativeKeyStoreSecureToken.h"
using namespace unixnu::aks_securetoken;
using Bytes = std::vector<uint8_t>;
static void tlv(Bytes &to, uint8_t tag, const Bytes &v) {
    to.push_back(tag);
    if (v.size() >= 0x100) { to.push_back(0x82); to.push_back(uint8_t(v.size() >> 8)); } else if (v.size() >= 0x80) to.push_back(0x81);
    to.push_back(uint8_t(v.size())); to.insert(to.end(), v.begin(), v.end());
}
static Bytes seq(std::initializer_list<Bytes> items) { Bytes b, s; for (auto &i : items) tlv(b, 4, i); tlv(s, 0x30, b); return s; }
static Bytes text(const char *s) { return Bytes(s, s + strlen(s)); }
static const uint32_t OD = kCapFileVault | kCapDomainSelect;
static IOReturn run(uint32_t sel, std::vector<uint64_t> before, const Bytes &der, std::vector<uint64_t> after, Bytes *blob, uint32_t caps = OD) {
    before.push_back((uintptr_t)der.data()); before.push_back(der.size()); before.insert(before.end(), after.begin(), after.end());
    uint8_t out[512]; IOExternalMethodArguments a{};
    a.scalarInput = before.data(); a.scalarInputCount = uint32_t(before.size()); a.structureOutput = out; a.structureOutputSize = sizeof out;
    IOReturn rc = call(sel, &a, caps);
    if (rc == 0 && blob) { DerSlice s[1]; assert(parseDerOctetSeq(out, a.structureOutputSize, s, 1)); blob->assign(s[0].data, s[0].data + s[0].len); }
    return rc;
}
static const Bytes none, params(24, 0), user{1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16}, token(16, 0xaa);
static IOReturn verifier(const Bytes &pw, Bytes &v, uint32_t caps = OD) { return run(76, {0}, seq({params, pw, user}), {}, &v, caps); }
static IOReturn check(const Bytes &pw, const Bytes &v, const Bytes &t, const Bytes &acm = none, uint64_t opts = 2, uint32_t caps = OD) {
    return run(75, {}, seq({params, pw, v, t, acm}), {opts}, nullptr, caps);
}
static uint32_t flags(const Bytes &blob) {
    Bytes in = seq({params, blob}); uint8_t out[256]; IOExternalMethodArguments a{};
    a.structureInput = in.data(); a.structureInputSize = uint32_t(in.size()); a.structureOutput = out; a.structureOutputSize = sizeof out;
    if (call(85, &a, OD)) return ~0u;
    for (uint32_t i = 0; i + 9 < a.structureOutputSize; ++i)
        if (!memcmp(out + i, "\x0c\x01" "f\x02", 4)) { uint32_t v = 0; for (int k = 0; k < out[i + 4]; ++k) v = v << 8 | out[i + 5 + k]; return v; }
    return ~0u;
}
int main() {
    const IOReturn wrong = IOReturn(0xe00002ce), error = IOReturn(0xe00002bc);
    gIdentity.assign(32, 7);
    const Bytes admin = text("admin"), next = text("new password"), bad = text("Admin");
    Bytes v, t, v2, unbound;
    // Who may ask.
    Task od{true, {"com.apple.keystore.filevault", "com.apple.keystore.domain.select"}}, other{true, {}}, dialog{false, {"com.apple.keystore.filevault", "com.apple.keystore.domain.select"}};
    assert(capabilities(&od, &od) == OD && capabilities(&other, &other) == 0 && capabilities(&dialog, &dialog) == kCapFileVault && capabilities(nullptr, &od) == 0);
    for (uint32_t sel : {74u, 75u, 76u, 77u, 78u, 84u, 85u}) { IOExternalMethodArguments a{}; assert(call(sel, &a, 0) == kIOReturnNotPermitted); assert(call(sel, &a, OD) == kIOReturnBadArgument); }
    // The size.
    { Bytes in = seq({params}); uint64_t type = 2, size = 0; IOExternalMethodArguments a{}; a.scalarInput = &type; a.scalarInputCount = 1; a.scalarOutput = &size; a.scalarOutputCount = 1;
      a.structureInput = in.data(); a.structureInputSize = uint32_t(in.size()); assert(call(78, &a, OD) == 0 && size == 128); type = 3; assert(call(78, &a, OD) == kIOReturnBadArgument); }
    // The first token of an account, and the password against it.
    assert(verifier(admin, v) == 0 && v.size() == 128 && !memcmp(v.data() + 16, user.data(), 16));
    assert(run(74, {}, seq({params, bad, v, token}), {}, &t) == wrong);
    assert(run(74, {}, seq({params, admin, v, token}), {}, &t) == 0 && t.size() == 128);
    assert(check(admin, v, t) == 0 && check(bad, v, t) == wrong && check(none, v, t) == wrong);
    assert(check(admin, v, t, none, 2, kCapFileVault) == kIOReturnNotPermitted && check(admin, v, t, none, 0, kCapFileVault) == 0);
    assert(flags(v) == kFvStateOwner && flags(t) == 0 && flags(Bytes(400, 0x5a)) == ~0u);
    // The credential goes to AppleCredentialManager after the right password only, and its refusal is the answer.
    const Bytes handle(16, 0x31);
    assert(check(bad, v, t, handle) == wrong && gAcm.empty());
    assert(check(admin, v, t, handle) == 0 && gAcm.size() == 2 && gAcm[0].size() == 88 && gAcm[1].size() == 112);
    assert(!memcmp(gAcm[0].data() + 8, handle.data(), 16) && !memcmp(gAcm[1].data() + 60, user.data(), 16) && !memcmp(gAcm[1].data() + 76, token.data(), 16));
    gAcmReturn = -1; assert(check(admin, v, t, handle) == error); gAcmReturn = 0;
    gAcmThere = false; assert(check(admin, v, t, handle) == error); gAcmThere = true;
    assert(gAcmService.refs == 1);
    // The change of the password: the token stays and opens with the new one only.
    assert(run(77, {}, seq({params, bad, v, user, next}), {}, &v2) == wrong);
    assert(run(77, {}, seq({params, admin, v, user, next}), {}, &v2) == 0);
    assert(check(next, v2, t) == 0 && check(admin, v2, t) == wrong);
    // An unbound token, bound later.
    Bytes bound;
    assert(run(74, {}, seq({params, none, none, token}), {}, &unbound) == 0 && flags(unbound) == kFvFlagUnbound && check(next, v2, unbound) == wrong);
    assert(run(84, {3, 0}, seq({none, next, v2, unbound}), {}, &bound) == 0 && check(next, v2, bound) == 0);
    for (uint64_t op : {16u, 17u}) assert(run(84, {op, 0}, seq({params, none, none, none}), {}, nullptr) == IOReturn(0xe00002e6));
    // A changed byte anywhere, and another device.
    for (size_t i = 0; i < v2.size(); ++i) { Bytes x = v2; x[i] ^= 1; assert(check(next, x, t) != 0); x = t; x[i] ^= 1; assert(check(next, v2, x) != 0); }
    assert(gAllocated == 0);
    gIdentity.assign(8, 9); assert(check(next, v2, t) == error);           // too early: the file with the identity is not there yet
    gIdentity.assign(32, 7); assert(check(next, v2, t) == 0);              // and the answer is right once it is
    gIdentity.clear(); assert(check(next, v2, t) == error);
    for (const Bytes *b : {&v2, &t}) { for (uint8_t c : *b) printf("%02x", c); printf("\n"); }
}
'''


def expected_tags(verifier, token):
    device = hashlib.sha256(b'UniXNU AppleKeyStore SecureToken v1' + b'\x07' * 32).digest()
    mac = lambda key, *parts: hmac.new(key, b''.join(parts), hashlib.sha256).digest()
    salt = mac(device, b'FV-SALT', verifier[16:32], verifier[48:64])
    key = hashlib.pbkdf2_hmac('sha512', b'new password', salt, 100000, 32)
    kek = bytes(a ^ b for a, b in zip(verifier[64:96], mac(key, b'FV-XOR', verifier[48:64])))
    bind = mac(device, b'FV-BIND', kek, token[16:32], token[32:48])
    assert verifier[96:112] == mac(key, b'FV-VTAG', verifier[:96])[:16], 'the verifier is not under the password'
    assert token[96:112] == mac(bind, b'FV-BTAG', token[:96])[:16], 'the token is not under the verifier'
    for blob in (verifier, token):
        assert blob[112:] == mac(device, b'FV-DMAC', blob[:112])[:16], 'not under the device key'


def main():
    source = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        for f in source.iterdir():
            if f.is_file() and f.suffix in ('.h', '.cpp', '.py'):
                (work / f.name).write_bytes(f.read_bytes())
        if not (work / 'NativeKeyStoreSecureToken.h').exists():
            subprocess.run(['git', 'init', '-q', work], check=True)
            subprocess.run(['git', '-C', work, 'apply', PATCH], check=True)
        print('ok   the patch applies')
        (work / 'stub.h').write_text('#pragma once\n' + STUB)
        (work / 'test.cpp').write_text(TEST)
        subprocess.run(['clang++', '-std=c++20', '-O2', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-DNATIVE_AKS_HOST_TEST=1',
                        '-DOPENSSL_SUPPRESS_DEPRECATED', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        work / 'test.cpp', '-lcrypto', '-o', work / 'test'], check=True)
        out = subprocess.run([work / 'test'], check=True, stdout=subprocess.PIPE, text=True).stdout.split()
        print('ok   an account gets a token; right and wrong passwords, the change of the password, a restart, who may ask')
        expected_tags(*(bytes.fromhex(line) for line in out))
        print('ok   hashlib finds the same keys in the verifier and the token')


main()
