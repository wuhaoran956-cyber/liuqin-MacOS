// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026, NativeKeyStoreEvents contributors. All rights reserved.
//
// The account's SecureToken in software: selectors 74 to 78, 84 and 85 (aks_fv_*).
// Taken from KeyStoreStandIn.cpp of github.com/yzddmr6/onepluspad-2pro-macos (v1.0.0); how it is called, and the key
// that identifies the device, are this module's.
//
// opendirectoryd gives an account a SecureToken when its password is changed, and refuses the change when it cannot make
// one. A verifier holds a random key wrapped with the password (PBKDF2-HMAC-SHA512), an access token holds a second one
// wrapped with the first. Both also carry an HMAC under the device's key. There is no Secure Enclave behind it, and the
// data on the disk is not encrypted with it. Who may ask: com.apple.keystore.filevault, as in AppleSEPKeyStore.
#pragma once
#ifndef NATIVE_AKS_HOST_TEST
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/copyio.h>
#include <libkern/crypto/sha2.h>
#include <string.h>
#include <sys/random.h>
#endif

extern "C" size_t native_aks_device_id(uint8_t *out, size_t capacity);

namespace unixnu::aks_securetoken {
namespace {
constexpr uint32_t kSelFvNewVek = 74, kSelFvVerify = 75, kSelFvNewKek = 76;
constexpr uint32_t kSelFvRewrap = 77, kSelFvGetSize = 78, kSelFvSetProtection = 84, kSelFvGetBlobState = 85;
constexpr size_t kMaxSecretBytes = 1024;
constexpr IOReturn kAksError = static_cast<IOReturn>(0xe00002bc);
constexpr IOReturn kAksAuthError = static_cast<IOReturn>(0xe00002ce);          // opendirectoryd: invalid credentials
constexpr IOReturn kOwnershipUnsupported = static_cast<IOReturn>(0xe00002e6);  // opendirectoryd: no volume ownership here
constexpr uint32_t kCapFileVault = 1u << 0;     // com.apple.keystore.filevault
constexpr uint32_t kCapDomainSelect = 1u << 1;  // com.apple.keystore.domain.select, root: the console domain in selector 75

void wipe(void *buf, size_t n)
{
    volatile uint8_t *p = static_cast<volatile uint8_t *>(buf);
    for (size_t i = 0; i < n; ++i)
        p[i] = 0;
}

// The identity can come from a file on the Data volume, which the first callers after a start are too early for. A
// verifier has to open after every start, so the key is made anew for each call and never kept from such a caller.
bool deviceKey(uint8_t key[SHA256_DIGEST_LENGTH])
{
    static const char kDomain[] = "UniXNU AppleKeyStore SecureToken v1";
    uint8_t id[32];
    const size_t n = native_aks_device_id(id, sizeof(id));
    if (!n || n > sizeof(id))
        return false;
    SHA256_CTX ctx;
    SHA256_Init(&ctx);
    SHA256_Update(&ctx, kDomain, sizeof(kDomain) - 1);
    SHA256_Update(&ctx, id, n);
    SHA256_Final(key, &ctx);
    wipe(id, sizeof(id));
    wipe(&ctx, sizeof(ctx));
    return true;
}

bool ctEqual(const uint8_t *a, const uint8_t *b, size_t n)
{
    volatile uint8_t diff = 0;
    for (size_t i = 0; i < n; ++i)
        diff = static_cast<uint8_t>(diff | static_cast<uint8_t>(a[i] ^ b[i]));
    return diff == 0;
}

void putLe32(uint8_t out[4], uint32_t v)
{
    out[0] = static_cast<uint8_t>(v);
    out[1] = static_cast<uint8_t>(v >> 8);
    out[2] = static_cast<uint8_t>(v >> 16);
    out[3] = static_cast<uint8_t>(v >> 24);
}

uint32_t getLe32(const uint8_t in[4])
{
    return static_cast<uint32_t>(in[0]) | (static_cast<uint32_t>(in[1]) << 8) |
           (static_cast<uint32_t>(in[2]) << 16) | (static_cast<uint32_t>(in[3]) << 24);
}

// inner and outer have absorbed the key's padded blocks.
void hmacBlock(const SHA512_CTX &inner, const SHA512_CTX &outer, uint8_t block[SHA512_DIGEST_LENGTH])
{
    SHA512_CTX ctx = inner;
    SHA512_Update(&ctx, block, SHA512_DIGEST_LENGTH);
    SHA512_Final(block, &ctx);
    ctx = outer;
    SHA512_Update(&ctx, block, SHA512_DIGEST_LENGTH);
    SHA512_Final(block, &ctx);
    wipe(&ctx, sizeof(ctx));
}

// PBKDF2-HMAC-SHA512 (RFC 8018 5.2).
void pbkdf2Sha512(const uint8_t *password, size_t len, const uint8_t *salt, size_t saltLen, int64_t iterations,
                  uint8_t *out, size_t outLen)
{
    uint8_t key[SHA512_BLOCK_LENGTH] = {}, pad[SHA512_BLOCK_LENGTH], u[SHA512_DIGEST_LENGTH];
    uint8_t t[SHA512_DIGEST_LENGTH];
    SHA512_CTX inner, outer, ctx;
    if (len > SHA512_BLOCK_LENGTH) {
        SHA512_Init(&ctx);
        SHA512_Update(&ctx, password, len);
        SHA512_Final(key, &ctx);
    } else if (len) {
        memcpy(key, password, len);
    }
    for (size_t i = 0; i < sizeof(pad); ++i)
        pad[i] = key[i] ^ 0x36;
    SHA512_Init(&inner);
    SHA512_Update(&inner, pad, sizeof(pad));
    for (size_t i = 0; i < sizeof(pad); ++i)
        pad[i] = key[i] ^ 0x5c;
    SHA512_Init(&outer);
    SHA512_Update(&outer, pad, sizeof(pad));
    uint32_t block = 1;
    for (size_t off = 0; off < outLen; off += SHA512_DIGEST_LENGTH, ++block) {
        const uint8_t index[4] = {
            static_cast<uint8_t>(block >> 24), static_cast<uint8_t>(block >> 16),
            static_cast<uint8_t>(block >> 8), static_cast<uint8_t>(block),
        };
        ctx = inner;
        if (saltLen)
            SHA512_Update(&ctx, salt, saltLen);
        SHA512_Update(&ctx, index, sizeof(index));
        SHA512_Final(u, &ctx);
        ctx = outer;
        SHA512_Update(&ctx, u, sizeof(u));
        SHA512_Final(u, &ctx);
        memcpy(t, u, sizeof(t));
        for (int64_t round = 1; round < iterations; ++round) {
            hmacBlock(inner, outer, u);
            for (size_t i = 0; i < sizeof(t); ++i)
                t[i] ^= u[i];
        }
        const size_t take = outLen - off < SHA512_DIGEST_LENGTH ? outLen - off : SHA512_DIGEST_LENGTH;
        memcpy(out + off, t, take);
    }
    wipe(key, sizeof(key));
    wipe(pad, sizeof(pad));
    wipe(u, sizeof(u));
    wipe(t, sizeof(t));
    wipe(&inner, sizeof(inner));
    wipe(&outer, sizeof(outer));
    wipe(&ctx, sizeof(ctx));
}

constexpr size_t kSha256BlockBytes = 64;


struct ByteSpan {
    const uint8_t *data;
    size_t len;
};

void hmacSha256(const uint8_t *key, size_t keyLen, const ByteSpan *chunks, size_t count,
                uint8_t out[SHA256_DIGEST_LENGTH])
{
    uint8_t k[kSha256BlockBytes] = {}, pad[kSha256BlockBytes], inner[SHA256_DIGEST_LENGTH];
    SHA256_CTX ctx;
    if (keyLen > sizeof(k)) {
        SHA256_Init(&ctx);
        SHA256_Update(&ctx, key, keyLen);
        SHA256_Final(k, &ctx);
    } else if (keyLen) {
        memcpy(k, key, keyLen);
    }
    for (size_t i = 0; i < sizeof(pad); ++i)
        pad[i] = k[i] ^ 0x36;
    SHA256_Init(&ctx);
    SHA256_Update(&ctx, pad, sizeof(pad));
    for (size_t i = 0; i < count; ++i) {
        if (chunks[i].len)
            SHA256_Update(&ctx, chunks[i].data, chunks[i].len);
    }
    SHA256_Final(inner, &ctx);
    for (size_t i = 0; i < sizeof(pad); ++i)
        pad[i] = k[i] ^ 0x5c;
    SHA256_Init(&ctx);
    SHA256_Update(&ctx, pad, sizeof(pad));
    SHA256_Update(&ctx, inner, sizeof(inner));
    SHA256_Final(out, &ctx);
    wipe(k, sizeof(k));
    wipe(pad, sizeof(pad));
    wipe(inner, sizeof(inner));
    wipe(&ctx, sizeof(ctx));
}

IOReturn readInput(IOExternalMethodArguments *args, uint8_t *buf, size_t cap, size_t &outLen)
{
    if (args->structureInputDescriptor) {
        size_t n = args->structureInputDescriptor->getLength();
        if (!n || n > cap)
            return kIOReturnBadArgument;
        IOReturn rc = args->structureInputDescriptor->prepare();
        if (rc != kIOReturnSuccess)
            return rc;
        IOByteCount got = args->structureInputDescriptor->readBytes(0, buf, n);
        args->structureInputDescriptor->complete();
        if (got != n)
            return kIOReturnVMError;
        outLen = n;
        return kIOReturnSuccess;
    }
    size_t n = args->structureInputSize;
    if (!args->structureInput || !n || n > cap)
        return kIOReturnBadArgument;
    memcpy(buf, args->structureInput, n);
    outLen = n;
    return kIOReturnSuccess;
}

IOReturn writeOutput(IOExternalMethodArguments *args, const uint8_t *data, size_t n)
{
    if (args->structureOutputDescriptor) {
        if (n > args->structureOutputDescriptor->getLength())
            return kIOReturnNoSpace;
        if (n) {
            IOReturn rc = args->structureOutputDescriptor->prepare();
            if (rc != kIOReturnSuccess)
                return rc;
            IOByteCount written = args->structureOutputDescriptor->writeBytes(0, data, n);
            args->structureOutputDescriptor->complete();
            if (written != n)
                return kIOReturnVMError;
        }
        args->structureOutputDescriptorSize = static_cast<uint32_t>(n);
        return kIOReturnSuccess;
    }
    if (n && (!args->structureOutput || n > args->structureOutputSize))
        return kIOReturnNoSpace;
    if (n)
        memcpy(args->structureOutput, data, n);
    args->structureOutputSize = static_cast<uint32_t>(n);
    return kIOReturnSuccess;
}

struct DerWriter {
    uint8_t *p;
    size_t cap, n = 0;
    bool ok = true;
    void put(uint8_t b) { if (n < cap) p[n++] = b; else ok = false; }
    void putBytes(const uint8_t *s, size_t l) { for (size_t i = 0; i < l; ++i) put(s[i]); }
    static size_t lenWidth(size_t l) { return l < 0x80 ? 1 : l < 0x100 ? 2 : 3; }
    void len(size_t l)
    {
        if (l < 0x80) {
            put(static_cast<uint8_t>(l));
        } else if (l < 0x100) {
            put(0x81);
            put(static_cast<uint8_t>(l));
        } else if (l < 0x10000) {
            put(0x82);
            put(static_cast<uint8_t>(l >> 8));
            put(static_cast<uint8_t>(l));
        } else {
            ok = false;
        }
    }
};

// Minimal big-endian two's-complement ASN.1 DER INTEGER content for signed 64-bit values (including negative -uid handles).
size_t derIntegerContent(int64_t v, uint8_t out[9])
{
    uint64_t u = static_cast<uint64_t>(v);
    uint8_t raw[8];
    for (int i = 0; i < 8; ++i)
        raw[i] = static_cast<uint8_t>(u >> (56 - 8 * i));
    size_t start = 0;
    if (v >= 0) {
        while (start < 7 && raw[start] == 0)
            ++start;
        size_t n = 0;
        if (raw[start] & 0x80)
            out[n++] = 0;
        while (start < 8)
            out[n++] = raw[start++];
        return n;
    }
    while (start < 7 && raw[start] == 0xff && (raw[start + 1] & 0x80))
        ++start;
    size_t n = 0;
    while (start < 8)
        out[n++] = raw[start++];
    return n;
}

struct DerEntry {
    const char *key;
    int64_t value = 0;
    const uint8_t *bytes = nullptr;
    size_t len = 0;
};

// libaks dictionary: SET { SEQUENCE { UTF8String key, INTEGER | OCTET STRING value } ... }.
template <size_t N>
size_t encodeDerDict(const DerEntry (&entries)[N], uint8_t *out, size_t capacity)
{
    size_t total = 0;
    for (const DerEntry &e : entries) {
        uint8_t c[9];
        const size_t kl = strlen(e.key);
        const size_t vl = e.bytes ? e.len : derIntegerContent(e.value, c);
        const size_t body = (1 + DerWriter::lenWidth(kl) + kl) + (1 + DerWriter::lenWidth(vl) + vl);
        total += 1 + DerWriter::lenWidth(body) + body;
    }
    DerWriter w{out, capacity};
    w.put(0x31);
    w.len(total);
    for (const DerEntry &e : entries) {
        uint8_t c[9];
        const size_t kl = strlen(e.key);
        const size_t vl = e.bytes ? e.len : derIntegerContent(e.value, c);
        const size_t body = (1 + DerWriter::lenWidth(kl) + kl) + (1 + DerWriter::lenWidth(vl) + vl);
        w.put(0x30);
        w.len(body);
        w.put(0x0c);
        w.len(kl);
        w.putBytes(reinterpret_cast<const uint8_t *>(e.key), kl);
        w.put(e.bytes ? 0x04 : 0x02);
        w.len(vl);
        w.putBytes(e.bytes ? e.bytes : c, vl);
    }
    return w.ok ? w.n : 0;
}

// One canonical DER tag and length at p[at], short form or 1/2-byte definite length; at moves to the contents.
bool derHeader(const uint8_t *p, size_t end, size_t &at, uint8_t &tag, size_t &len)
{
    if (end - at < 2)
        return false;
    tag = p[at++];
    const uint8_t first = p[at++];
    if (first < 0x80) {
        len = first;
    } else if (first == 0x81 && end - at >= 1) {
        len = p[at++];
        if (len < 0x80)
            return false;
    } else if (first == 0x82 && end - at >= 2) {
        len = (static_cast<size_t>(p[at]) << 8) | p[at + 1];
        at += 2;
        if (len < 0x100)
            return false;
    } else {
        return false;
    }
    return len <= end - at;
}

// Software FileVault / SecureToken verifier (KEK) and access token (VEK) blobs, 128 bytes fixed:
//   [0..3]     magic ("EFV1" verifier, "EFT1" access token)
//   [4..7]     key type (1 = access token, 2 = verifier)
//   [8..11]    flags (bit 27 = unbound on an unbound access token; 0 otherwise)
//   [12..15]   version (1)
//   [16..31]   id (user UUID or access-token UUID)
//   [32..47]   kid (random key UUID)
//   [48..63]   salt (16-byte random salt; first 8 bytes reported as "sr")
//   [64..95]   wrapped 32-byte key (KEK in verifier, VEK in access token)
//   [96..111]  16-byte Encrypt-then-MAC inner HMAC-SHA256 over [0..95] (under PBKDF2 password key or token binding key)
//   [112..127] 16-byte outer device HMAC-SHA256 over [0..111] (under deviceKey for passwordless blob validation)
constexpr uint32_t kFvTypeAccessToken = 1, kFvTypeVerifier = 2;
constexpr uint32_t kFvOpBindAccessToken = 3, kFvOpGrantOwnership = 16, kFvOpOwnersExist = 17;
constexpr uint32_t kFvFlagUnbound = 1u << 27;
// Volume owner, which LACADMUser.isDeviceOwner reads. A Mac grants it with the SecureToken of an account set up on it;
// without it LocalAuthentication checks an application's password dialog with PAM, which adds no credential.
constexpr uint32_t kFvStateOwner = 1u << 12;
constexpr uint32_t kFvVerifyOptConsoleDomain = 1u << 1;
constexpr uint32_t kFvBlobVersion = 1;
constexpr size_t kFvUuidBytes = 16, kFvSaltBytes = 16, kFvSrBytes = 8, kFvKeyBytes = 32, kFvMacBytes = 16;
constexpr size_t kFvIdOff = 16, kFvKidOff = 32, kFvSaltOff = 48, kFvWrappedOff = 64;
constexpr size_t kFvInnerTagOff = 96, kFvDevTagOff = 112, kFvBlobBytes = 128;
constexpr size_t kFvParamsBytes = 24;   // sizeof(aks_fv_param_s)
constexpr size_t kMaxFvDerBytes = 4096;  // AppleKeyStore.framework aks_fv_* DER buffer cap
constexpr int64_t kFvPbkdf2Iterations = 100000;  // no stock value: the shadow hash's cost, so a verifier is no cheaper to attack
constexpr size_t kAcmHandleBytes = 16;   // sizeof(ACMHandle)
constexpr uint32_t kAcmMagicDrcs = 0x53435244u;  // "DRCS" LE (AppleCredentialManager _LibCall_BuildCommand)
constexpr uint8_t kAcmCmdAddCredential = 5;      // kACMCommandAddCredential
constexpr uint8_t kAcmProtoVersion = 2;          // _LibCall_BuildCommand header byte 7
constexpr uint32_t kAcmCredTypePassphrase = 1;           // kACMCredentialTypePassphrase
constexpr uint32_t kAcmCredTypeFileVault = 10;           // SecureToken/FileVault credential (BootPolicy / policy 1014)
constexpr uint32_t kAcmCredVersion = 1;                  // _Util_AllocCredential
constexpr uint32_t kAcmCredDefaultTag = 0xffffffffu;     // _Util_AllocCredential (+0x0c)
constexpr uint32_t kAcmPasscodeDataBytes = 28;           // sizeof(ACMCredentialDataPasscodeValidated) in 26C91 ACM
constexpr uint32_t kAcmPasscodeFlagValidated = 1u << 1;  // bit 1 required by _findValidCredential; bits 0 and 5 clear
constexpr size_t kAcmPasscodeUuidOff = 12;               // keybagUuid; this call names no keybag, so the user's UUID
constexpr uint32_t kAcmFvDataBytes = 52;                 // 0x34 payload size for credType 10 (_DeserializeCredential)
// _findValidCredential compares the first two; _Exec_ACMContextCredentialGetProperty_Impl names the first and the third.
constexpr size_t kAcmFvUserUuidOff = 4, kAcmFvTokenUuidOff = 20, kAcmFvKekGroupUuidOff = 36;
constexpr uint32_t kAcmFvFlags = (1u << 4) | (1u << 3);  // BootPolicy (0x10) + SecureToken (0x08); bits 0 and 5 clear
constexpr uint32_t kAcmScopeContext = 1;                 // kACMScopeContext
constexpr int32_t kAcmPrivilegedKernelPid = -2;          // ACM _performCommand: grants 1ULL << 59 for kernel addCredential

struct __attribute__((packed)) AcmCommandContextV3 {
    int32_t callerPid;
    uint64_t task;
    uint8_t cmdId;
    uint8_t reserved[19];  // performCommandGated reads 16 bytes at +0x0d (29 bytes minimum)
};
static_assert(sizeof(AcmCommandContextV3) == 32, "AcmCommandContextV3 size");

// kACMCommandAddCredential as _SerializeAddCredential writes it: 8 B header, 16 B handle, 32 B ACMCredential, the
// payload, 4 B scope. Returns the payload's place in CMD, which is zeros.
constexpr size_t kAcmCredFrameBytes = 60;
uint8_t *acmCredentialFrame(uint8_t *cmd, const uint8_t handle[kAcmHandleBytes], uint32_t type, uint32_t dataBytes)
{
    putLe32(cmd, kAcmMagicDrcs);
    cmd[4] = kAcmCmdAddCredential;
    cmd[7] = kAcmProtoVersion;
    memcpy(cmd + 8, handle, kAcmHandleBytes);
    putLe32(cmd + 24, type);
    putLe32(cmd + 28, kAcmCredVersion);
    putLe32(cmd + 36, kAcmCredDefaultTag);
    putLe32(cmd + 52, dataBytes);
    putLe32(cmd + 56 + dataBytes, kAcmScopeContext);
    return cmd + 56;
}

IOReturn acmSendAddCredential(IOService *acm, uint8_t *cmd, size_t cmdLen)
{
    IOMemoryDescriptor *inDesc = IOMemoryDescriptor::withAddress(cmd, cmdLen, kIODirectionOut);
    if (!inDesc)
        return kIOReturnNoMemory;
    uint32_t outLen = 0;
    AcmCommandContextV3 ctx{};
    ctx.callerPid = kAcmPrivilegedKernelPid;
    ctx.task = 0;
    ctx.cmdId = kAcmCmdAddCredential;
    const IOReturn rc = acm->callPlatformFunction("performCommandV3", true, inDesc, nullptr, &outLen, &ctx);
    inDesc->release();
    return rc == kIOReturnSuccess ? kIOReturnSuccess : kAksError;
}

// Inject verified passphrase (type 1) and FileVault/SecureToken (type 10, required by BootPolicy /
// LocalAuthentication policy 1014 for Find My Mac) credentials into AppleCredentialManager (acm_fastsim=1)
// via its untyped callPlatformFunction("performCommandV3") transport (avoiding a kext link cycle).
IOReturn acmAddVerifiedCredentials(const uint8_t handle[kAcmHandleBytes], const uint8_t userUuid[kFvUuidBytes],
                                   const uint8_t tokenUuid[kFvUuidBytes], const uint8_t *volumeUuid,
                                   size_t volumeUuidLen)
{
    OSDictionary *matching = IOService::serviceMatching("AppleCredentialManager");
    if (!matching)
        return kIOReturnNoMemory;
    OSIterator *it = IOService::getMatchingServices(matching);
    matching->release();
    if (!it)
        return kAksError;
    IOService *acm = OSDynamicCast(IOService, it->getNextObject());
    if (acm)
        acm->retain();
    it->release();
    if (!acm)
        return kAksError;

    uint8_t cmd[kAcmCredFrameBytes + kAcmFvDataBytes]{};
    uint8_t *data = acmCredentialFrame(cmd, handle, kAcmCredTypePassphrase, kAcmPasscodeDataBytes);
    putLe32(data, kAcmPasscodeFlagValidated);
    memcpy(data + kAcmPasscodeUuidOff, userUuid, kFvUuidBytes);
    IOReturn rc = acmSendAddCredential(acm, cmd, kAcmCredFrameBytes + kAcmPasscodeDataBytes);

    if (rc == kIOReturnSuccess) {
        wipe(cmd, sizeof(cmd));
        data = acmCredentialFrame(cmd, handle, kAcmCredTypeFileVault, kAcmFvDataBytes);
        putLe32(data, kAcmFvFlags);
        memcpy(data + kAcmFvUserUuidOff, userUuid, kFvUuidBytes);
        memcpy(data + kAcmFvTokenUuidOff, tokenUuid, kFvUuidBytes);
        if (volumeUuid && volumeUuidLen)
            memcpy(data + kAcmFvKekGroupUuidOff, volumeUuid, volumeUuidLen < kFvUuidBytes ? volumeUuidLen : kFvUuidBytes);
        rc = acmSendAddCredential(acm, cmd, kAcmCredFrameBytes + kAcmFvDataBytes);
    }

    acm->release();
    wipe(cmd, sizeof(cmd));
    return rc;
}

struct DerSlice {
    const uint8_t *data = nullptr;
    size_t len = 0;
};

// Parses SEQUENCE { OCTET_STRING[0], ..., OCTET_STRING[count - 1] } consuming all n bytes.
bool parseDerOctetSeq(const uint8_t *p, size_t n, DerSlice *items, size_t count)
{
    size_t at = 0, seqLen = 0;
    uint8_t tag = 0;
    if (!p || !derHeader(p, n, at, tag, seqLen) || tag != 0x30 || at + seqLen != n)
        return false;
    for (size_t i = 0; i < count; ++i) {
        size_t len = 0;
        if (!derHeader(p, n, at, tag, len) || tag != 0x04)
            return false;
        items[i] = DerSlice{p + at, len};
        at += len;
    }
    return at == n;
}

// AppleSEPKeyStore::_der_utils_decode_fv_params accepts <= sizeof(aks_fv_param_s) and zero-pads shorter inputs.
bool validFvParams(const DerSlice &params)
{
    return params.len <= kFvParamsBytes;
}

size_t encodeDerOctetSeq1(const uint8_t *item, size_t itemLen, uint8_t *out, size_t cap)
{
    const size_t inner = 1 + DerWriter::lenWidth(itemLen) + itemLen;
    DerWriter w{out, cap};
    w.put(0x30);
    w.len(inner);
    w.put(0x04);
    w.len(itemLen);
    w.putBytes(item, itemLen);
    return w.ok ? w.n : 0;
}

void fvXorKey(const uint8_t key[SHA256_DIGEST_LENGTH], const uint8_t salt[kFvSaltBytes],
              const uint8_t in[kFvKeyBytes], uint8_t out[kFvKeyBytes])
{
    static const uint8_t kDomain[] = "FV-XOR";
    const ByteSpan chunks[] = {{kDomain, sizeof(kDomain) - 1}, {salt, kFvSaltBytes}};
    uint8_t mask[SHA256_DIGEST_LENGTH];
    hmacSha256(key, SHA256_DIGEST_LENGTH, chunks, 2, mask);
    for (size_t i = 0; i < kFvKeyBytes; ++i)
        out[i] = in[i] ^ mask[i];
    wipe(mask, sizeof(mask));
}

void fvDeviceMac(const uint8_t devKey[SHA256_DIGEST_LENGTH], const uint8_t blob[kFvDevTagOff],
                 uint8_t tagOut[kFvMacBytes])
{
    static const uint8_t kDomain[] = "FV-DMAC";
    const ByteSpan chunks[] = {{kDomain, sizeof(kDomain) - 1}, {blob, kFvDevTagOff}};
    uint8_t digest[SHA256_DIGEST_LENGTH];
    hmacSha256(devKey, SHA256_DIGEST_LENGTH, chunks, 2, digest);
    memcpy(tagOut, digest, kFvMacBytes);
    wipe(digest, sizeof(digest));
}

void fvDerivePasswordKey(const uint8_t devKey[SHA256_DIGEST_LENGTH], const uint8_t uuid[kFvUuidBytes],
                         const uint8_t salt[kFvSaltBytes], const uint8_t *passcode, size_t pwLen,
                         uint8_t outKey[SHA256_DIGEST_LENGTH])
{
    static const uint8_t kDomain[] = "FV-SALT";
    const ByteSpan chunks[] = {{kDomain, sizeof(kDomain) - 1}, {uuid, kFvUuidBytes}, {salt, kFvSaltBytes}};
    uint8_t salted[SHA256_DIGEST_LENGTH];
    hmacSha256(devKey, SHA256_DIGEST_LENGTH, chunks, 3, salted);
    pbkdf2Sha512(passcode, pwLen, salted, sizeof(salted), kFvPbkdf2Iterations, outKey, SHA256_DIGEST_LENGTH);
    wipe(salted, sizeof(salted));
}

void fvDeriveTokenKey(const uint8_t devKey[SHA256_DIGEST_LENGTH], const uint8_t *kek,
                      const uint8_t uuid[kFvUuidBytes], const uint8_t kid[kFvUuidBytes],
                      uint8_t outKey[SHA256_DIGEST_LENGTH])
{
    if (kek) {
        static const uint8_t kDomain[] = "FV-BIND";
        const ByteSpan chunks[] = {{kDomain, sizeof(kDomain) - 1}, {kek, kFvKeyBytes},
                                   {uuid, kFvUuidBytes}, {kid, kFvUuidBytes}};
        hmacSha256(devKey, SHA256_DIGEST_LENGTH, chunks, 4, outKey);
    } else {
        static const uint8_t kDomain[] = "FV-UNBD";
        const ByteSpan chunks[] = {{kDomain, sizeof(kDomain) - 1}, {uuid, kFvUuidBytes}, {kid, kFvUuidBytes}};
        hmacSha256(devKey, SHA256_DIGEST_LENGTH, chunks, 3, outKey);
    }
}

void fvInnerMac(const uint8_t key[SHA256_DIGEST_LENGTH], const char *domain, const uint8_t blob[kFvInnerTagOff],
                uint8_t tagOut[kFvMacBytes])
{
    const ByteSpan chunks[] = {{reinterpret_cast<const uint8_t *>(domain), strlen(domain)}, {blob, kFvInnerTagOff}};
    uint8_t digest[SHA256_DIGEST_LENGTH];
    hmacSha256(key, SHA256_DIGEST_LENGTH, chunks, 2, digest);
    memcpy(tagOut, digest, kFvMacBytes);
    wipe(digest, sizeof(digest));
}

bool fvValidateBlob(const uint8_t devKey[SHA256_DIGEST_LENGTH], const uint8_t *blob, size_t len, uint32_t expectedType)
{
    if (!blob || len != kFvBlobBytes)
        return false;
    const uint32_t type = getLe32(blob + 4);
    const uint32_t flags = getLe32(blob + 8);
    const uint32_t version = getLe32(blob + 12);
    if (version != kFvBlobVersion || (expectedType && type != expectedType))
        return false;
    if (type == kFvTypeVerifier) {
        if (memcmp(blob, "EFV1", 4) != 0 || flags != 0)
            return false;
    } else if (type == kFvTypeAccessToken) {
        if (memcmp(blob, "EFT1", 4) != 0 || (flags != 0 && flags != kFvFlagUnbound))
            return false;
    } else {
        return false;
    }
    uint8_t expected[kFvMacBytes];
    fvDeviceMac(devKey, blob, expected);
    const bool ok = ctEqual(expected, blob + kFvDevTagOff, kFvMacBytes);
    wipe(expected, sizeof(expected));
    return ok;
}

void fvEncodeVerifier(const uint8_t devKey[SHA256_DIGEST_LENGTH], const uint8_t uuid[kFvUuidBytes],
                      const uint8_t kid[kFvUuidBytes], const uint8_t *passcode, size_t pwLen,
                      const uint8_t kek[kFvKeyBytes], uint8_t out[kFvBlobBytes])
{
    memcpy(out, "EFV1", 4);
    putLe32(out + 4, kFvTypeVerifier);
    putLe32(out + 8, 0);
    putLe32(out + 12, kFvBlobVersion);
    memcpy(out + kFvIdOff, uuid, kFvUuidBytes);
    memcpy(out + kFvKidOff, kid, kFvUuidBytes);
    read_random(out + kFvSaltOff, static_cast<unsigned int>(kFvSaltBytes));
    uint8_t pwKey[SHA256_DIGEST_LENGTH];
    fvDerivePasswordKey(devKey, uuid, out + kFvSaltOff, passcode, pwLen, pwKey);
    fvXorKey(pwKey, out + kFvSaltOff, kek, out + kFvWrappedOff);
    fvInnerMac(pwKey, "FV-VTAG", out, out + kFvInnerTagOff);
    wipe(pwKey, sizeof(pwKey));
    fvDeviceMac(devKey, out, out + kFvDevTagOff);
}

IOReturn fvUnwrapVerifier(const uint8_t devKey[SHA256_DIGEST_LENGTH], const uint8_t *blob, size_t len,
                          const uint8_t *passcode, size_t pwLen, uint8_t kekOut[kFvKeyBytes])
{
    if (!fvValidateBlob(devKey, blob, len, kFvTypeVerifier))
        return kAksError;
    uint8_t pwKey[SHA256_DIGEST_LENGTH], tag[kFvMacBytes];
    fvDerivePasswordKey(devKey, blob + kFvIdOff, blob + kFvSaltOff, passcode, pwLen, pwKey);
    fvInnerMac(pwKey, "FV-VTAG", blob, tag);
    const bool ok = ctEqual(tag, blob + kFvInnerTagOff, kFvMacBytes);
    if (ok)
        fvXorKey(pwKey, blob + kFvSaltOff, blob + kFvWrappedOff, kekOut);
    wipe(pwKey, sizeof(pwKey));
    wipe(tag, sizeof(tag));
    return ok ? kIOReturnSuccess : kAksAuthError;
}

void fvEncodeAccessToken(const uint8_t devKey[SHA256_DIGEST_LENGTH], const uint8_t uuid[kFvUuidBytes],
                         const uint8_t kid[kFvUuidBytes], const uint8_t *kek, const uint8_t vek[kFvKeyBytes],
                         uint8_t out[kFvBlobBytes])
{
    memcpy(out, "EFT1", 4);
    putLe32(out + 4, kFvTypeAccessToken);
    putLe32(out + 8, kek ? 0 : kFvFlagUnbound);
    putLe32(out + 12, kFvBlobVersion);
    memcpy(out + kFvIdOff, uuid, kFvUuidBytes);
    memcpy(out + kFvKidOff, kid, kFvUuidBytes);
    read_random(out + kFvSaltOff, static_cast<unsigned int>(kFvSaltBytes));
    uint8_t bindKey[SHA256_DIGEST_LENGTH];
    fvDeriveTokenKey(devKey, kek, uuid, kid, bindKey);
    fvXorKey(bindKey, out + kFvSaltOff, vek, out + kFvWrappedOff);
    fvInnerMac(bindKey, kek ? "FV-BTAG" : "FV-UTAG", out, out + kFvInnerTagOff);
    wipe(bindKey, sizeof(bindKey));
    fvDeviceMac(devKey, out, out + kFvDevTagOff);
}

// Verifies (and when vekOut != nullptr, unwraps) a bound (kek != nullptr) or unbound (kek == nullptr) access token.
IOReturn fvUnwrapAccessToken(const uint8_t devKey[SHA256_DIGEST_LENGTH], const uint8_t *blob, size_t len,
                             const uint8_t *kek, uint8_t *vekOut)
{
    if (!fvValidateBlob(devKey, blob, len, kFvTypeAccessToken))
        return kAksError;
    const uint32_t wantFlags = kek ? 0 : kFvFlagUnbound;
    const IOReturn mismatchErr = kek ? kAksAuthError : kAksError;
    if (getLe32(blob + 8) != wantFlags)
        return mismatchErr;
    uint8_t tokKey[SHA256_DIGEST_LENGTH], tag[kFvMacBytes];
    fvDeriveTokenKey(devKey, kek, blob + kFvIdOff, blob + kFvKidOff, tokKey);
    fvInnerMac(tokKey, kek ? "FV-BTAG" : "FV-UTAG", blob, tag);
    const bool ok = ctEqual(tag, blob + kFvInnerTagOff, kFvMacBytes);
    if (ok && vekOut)
        fvXorKey(tokKey, blob + kFvSaltOff, blob + kFvWrappedOff, vekOut);
    wipe(tokKey, sizeof(tokKey));
    wipe(tag, sizeof(tag));
    return ok ? kIOReturnSuccess : mismatchErr;
}

IOReturn fvBindAccessToken(const uint8_t devKey[SHA256_DIGEST_LENGTH], const uint8_t *unboundBlob, size_t len,
                           const uint8_t kek[kFvKeyBytes], uint8_t boundOut[kFvBlobBytes])
{
    uint8_t vek[kFvKeyBytes];
    const IOReturn rc = fvUnwrapAccessToken(devKey, unboundBlob, len, nullptr, vek);
    if (rc == kIOReturnSuccess)
        fvEncodeAccessToken(devKey, unboundBlob + kFvIdOff, unboundBlob + kFvKidOff, kek, vek, boundOut);
    wipe(vek, sizeof(vek));
    return rc;
}

// Encodes decode_fv_blob_state's DER SET dictionary for a validated FileVault blob.
size_t encodeFvBlobState(const uint8_t blob[kFvBlobBytes], uint8_t *out, size_t cap)
{
    const uint32_t type = getLe32(blob + 4);
    const uint32_t flags = getLe32(blob + 8) | (type == kFvTypeVerifier ? kFvStateOwner : 0);
    const DerEntry entries[] = {
        {"kt", static_cast<int64_t>(type)},
        {"kid", 0, blob + kFvKidOff, kFvUuidBytes},
        {"id", 0, blob + kFvIdOff, kFvUuidBytes},
        {"f", static_cast<int64_t>(flags)},
        {"kv", static_cast<int64_t>(getLe32(blob + 12))},
        {"sr", 0, blob + kFvSaltOff, kFvSrBytes},
        {"sfa", 0}, {"sfao", 0}, {"mua", 0}, {"sb", 0}, {"sbo", 0}, {"vgsg", 0},
    };
    return encodeDerDict(entries, out, cap);
}

struct FvDerBuf {
    uint8_t *data = nullptr;
    size_t len = 0;

    FvDerBuf() = default;
    FvDerBuf(const FvDerBuf &) = delete;
    FvDerBuf &operator=(const FvDerBuf &) = delete;
    ~FvDerBuf()
    {
        if (data) {
            wipe(data, len);
            IOFreeData(data, len);
        }
    }

    IOReturn copyinFrom(uint64_t addr, uint64_t ulen)
    {
        if (!ulen || ulen > kMaxFvDerBytes)
            return kIOReturnBadArgument;
        data = static_cast<uint8_t *>(IOMallocData(static_cast<size_t>(ulen)));
        if (!data)
            return kIOReturnNoMemory;
        len = static_cast<size_t>(ulen);
        if (copyin(static_cast<user_addr_t>(addr), data, len) != 0)
            return kIOReturnBadArgument;
        return kIOReturnSuccess;
    }

    IOReturn alloc(size_t n)
    {
        if (!n)
            return kIOReturnBadArgument;
        if (data) {
            wipe(data, len);
            IOFreeData(data, len);
            data = nullptr;
            len = 0;
        }
        data = static_cast<uint8_t *>(IOMallocData(n));
        if (!data)
            return kIOReturnNoMemory;
        len = n;
        return kIOReturnSuccess;
    }

    IOReturn readFromArgs(IOExternalMethodArguments *args, size_t maxBytes = kMaxFvDerBytes)
    {
        const size_t n = args->structureInputDescriptor ? args->structureInputDescriptor->getLength()
                                                        : args->structureInputSize;
        if (!n || n > maxBytes)
            return kIOReturnBadArgument;
        const IOReturn arc = alloc(n);
        if (arc != kIOReturnSuccess)
            return arc;
        size_t got = 0;
        const IOReturn rc = readInput(args, data, len, got);
        if (rc != kIOReturnSuccess || got != len)
            return rc != kIOReturnSuccess ? rc : kIOReturnBadArgument;
        return kIOReturnSuccess;
    }
};

IOReturn writeFvBlobOut(IOExternalMethodArguments *args, const uint8_t blob[kFvBlobBytes])
{
    uint8_t der[kFvBlobBytes + 16];
    const size_t n = encodeDerOctetSeq1(blob, kFvBlobBytes, der, sizeof(der));
    const IOReturn rc = n ? writeOutput(args, der, n) : kIOReturnNoSpace;
    wipe(der, sizeof(der));
    return rc;
}

// aks_fv_get_size (78): scalar type (1 = access token, 2 = verifier); struct in: SEQUENCE { params }; scalar out: size.
IOReturn fvGetSize(IOExternalMethodArguments *args, uint32_t caps)
{
    if (!(caps & kCapFileVault))
        return kIOReturnNotPermitted;
    if (args->scalarInputCount != 1 || !args->scalarInput || args->scalarOutputCount != 1 || !args->scalarOutput)
        return kIOReturnBadArgument;
    uint8_t inBuf[64];
    size_t inLen = 0;
    IOReturn rc = readInput(args, inBuf, sizeof(inBuf), inLen);
    if (rc != kIOReturnSuccess)
        return rc;
    DerSlice items[1];
    if (!parseDerOctetSeq(inBuf, inLen, items, 1) || !validFvParams(items[0]))
        return kIOReturnBadArgument;
    const uint64_t type = args->scalarInput[0];
    if (type != kFvTypeAccessToken && type != kFvTypeVerifier)
        return kIOReturnBadArgument;
    args->scalarOutput[0] = kFvBlobBytes;
    return kIOReturnSuccess;
}

// aks_fv_new_kek / aks_fv_new_verifier (76): scalars (opts, der_addr, der_len);
// DER: SEQUENCE { params, passcode, uuid(16) }; struct out: SEQUENCE { verifier_blob }.
// Low 32 bits of opts (key options such as protection class) are not enforced on unencrypted volumes.
IOReturn fvNewKek(IOExternalMethodArguments *args, uint32_t caps)
{
    if (!(caps & kCapFileVault))
        return kIOReturnNotPermitted;
    if (args->scalarInputCount != 3 || !args->scalarInput || args->scalarOutputCount != 0 ||
        (args->scalarInput[0] >> 32) != 0)
        return kIOReturnBadArgument;
    FvDerBuf der;
    IOReturn rc = der.copyinFrom(args->scalarInput[1], args->scalarInput[2]);
    if (rc != kIOReturnSuccess)
        return rc;
    DerSlice items[3];
    uint8_t dev[SHA256_DIGEST_LENGTH], kek[kFvKeyBytes], kid[kFvUuidBytes], blob[kFvBlobBytes];
    if (!parseDerOctetSeq(der.data, der.len, items, 3) || !validFvParams(items[0]) ||
        items[1].len > kMaxSecretBytes || items[2].len != kFvUuidBytes) {
        rc = kIOReturnBadArgument;
    } else if (!deviceKey(dev)) {
        rc = kAksError;
    } else {
        read_random(kek, static_cast<unsigned int>(sizeof(kek)));
        read_random(kid, static_cast<unsigned int>(sizeof(kid)));
        fvEncodeVerifier(dev, items[2].data, kid, items[1].data, items[1].len, kek, blob);
        rc = writeFvBlobOut(args, blob);
    }
    wipe(dev, sizeof(dev));
    wipe(kek, sizeof(kek));
    wipe(kid, sizeof(kid));
    wipe(blob, sizeof(blob));
    return rc;
}

// aks_fv_new_vek / aks_fv_new_access_token (74): scalars (der_addr, der_len);
// DER: SEQUENCE { params, passcode, verifier_or_empty, token_uuid(16) }; struct out: SEQUENCE { token_blob }.
// Raw VEK key bytes are intentionally omitted (FileVault volume encryption is unsupported; SecureToken callers pass key_out == NULL).
IOReturn fvNewVek(IOExternalMethodArguments *args, uint32_t caps)
{
    if (!(caps & kCapFileVault))
        return kIOReturnNotPermitted;
    if (args->scalarInputCount != 2 || !args->scalarInput || args->scalarOutputCount != 0)
        return kIOReturnBadArgument;
    FvDerBuf der;
    IOReturn rc = der.copyinFrom(args->scalarInput[0], args->scalarInput[1]);
    if (rc != kIOReturnSuccess)
        return rc;
    DerSlice items[4];
    uint8_t dev[SHA256_DIGEST_LENGTH], kek[kFvKeyBytes], vek[kFvKeyBytes], kid[kFvUuidBytes], blob[kFvBlobBytes];
    if (!parseDerOctetSeq(der.data, der.len, items, 4) || !validFvParams(items[0]) ||
        items[1].len > kMaxSecretBytes || items[3].len != kFvUuidBytes ||
        (items[2].len == 0 && items[1].len != 0)) {
        rc = kIOReturnBadArgument;
    } else if (!deviceKey(dev)) {
        rc = kAksError;
    } else {
        const uint8_t *bindKek = nullptr;
        rc = kIOReturnSuccess;
        if (items[2].len != 0) {
            rc = fvUnwrapVerifier(dev, items[2].data, items[2].len, items[1].data, items[1].len, kek);
            bindKek = kek;
        }
        if (rc == kIOReturnSuccess) {
            read_random(vek, static_cast<unsigned int>(sizeof(vek)));
            read_random(kid, static_cast<unsigned int>(sizeof(kid)));
            fvEncodeAccessToken(dev, items[3].data, kid, bindKek, vek, blob);
            rc = writeFvBlobOut(args, blob);
        }
    }
    wipe(dev, sizeof(dev));
    wipe(kek, sizeof(kek));
    wipe(vek, sizeof(vek));
    wipe(kid, sizeof(kid));
    wipe(blob, sizeof(blob));
    return rc;
}

// aks_fv_rewrap_verifier (77): scalars (der_addr, der_len);
// DER: SEQUENCE { params, old_passcode, old_verifier, new_uuid(16), new_passcode }; struct out: SEQUENCE { new_verifier }.
IOReturn fvRewrap(IOExternalMethodArguments *args, uint32_t caps)
{
    if (!(caps & kCapFileVault))
        return kIOReturnNotPermitted;
    if (args->scalarInputCount != 2 || !args->scalarInput || args->scalarOutputCount != 0)
        return kIOReturnBadArgument;
    FvDerBuf der;
    IOReturn rc = der.copyinFrom(args->scalarInput[0], args->scalarInput[1]);
    if (rc != kIOReturnSuccess)
        return rc;
    DerSlice items[5];
    uint8_t dev[SHA256_DIGEST_LENGTH], kek[kFvKeyBytes], kid[kFvUuidBytes], blob[kFvBlobBytes];
    if (!parseDerOctetSeq(der.data, der.len, items, 5) || !validFvParams(items[0]) ||
        items[1].len > kMaxSecretBytes || items[3].len != kFvUuidBytes || items[4].len > kMaxSecretBytes) {
        rc = kIOReturnBadArgument;
    } else if (!deviceKey(dev)) {
        rc = kAksError;
    } else {
        rc = fvUnwrapVerifier(dev, items[2].data, items[2].len, items[1].data, items[1].len, kek);
        if (rc == kIOReturnSuccess) {
            read_random(kid, static_cast<unsigned int>(sizeof(kid)));
            fvEncodeVerifier(dev, items[3].data, kid, items[4].data, items[4].len, kek, blob);
            rc = writeFvBlobOut(args, blob);
        }
    }
    wipe(dev, sizeof(dev));
    wipe(kek, sizeof(kek));
    wipe(kid, sizeof(kid));
    wipe(blob, sizeof(blob));
    return rc;
}

// aks_fv_verify_user_opts (75): scalars (der_addr, der_len, opts);
// DER: SEQUENCE { params, passcode, verifier, access_token, acm_data }; struct out: empty SEQUENCE {} (no raw VEK export).
IOReturn fvVerify(IOExternalMethodArguments *args, uint32_t caps)
{
    if (!(caps & kCapFileVault))
        return kIOReturnNotPermitted;
    if (args->scalarInputCount != 3 || !args->scalarInput || args->scalarOutputCount != 0 ||
        (args->scalarInput[2] >> 32) != 0)
        return kIOReturnBadArgument;
    if ((args->scalarInput[2] & kFvVerifyOptConsoleDomain) != 0 && !(caps & kCapDomainSelect))
        return kIOReturnNotPermitted;
    FvDerBuf der;
    IOReturn rc = der.copyinFrom(args->scalarInput[0], args->scalarInput[1]);
    if (rc != kIOReturnSuccess)
        return rc;
    DerSlice items[5];
    uint8_t dev[SHA256_DIGEST_LENGTH], kek[kFvKeyBytes];
    static const uint8_t kEmptySeq[2] = {0x30, 0x00};
    const size_t outCap = args->structureOutputDescriptor ? args->structureOutputDescriptor->getLength()
                                                          : (args->structureOutput ? args->structureOutputSize : 0);
    if (!parseDerOctetSeq(der.data, der.len, items, 5) || !validFvParams(items[0]) ||
        items[1].len > kMaxSecretBytes || (items[4].len != 0 && items[4].len != kAcmHandleBytes)) {
        rc = kIOReturnBadArgument;
    } else if (outCap < sizeof(kEmptySeq)) {
        rc = kIOReturnNoSpace;
    } else if (!deviceKey(dev)) {
        rc = kAksError;
    } else {
        rc = fvUnwrapVerifier(dev, items[2].data, items[2].len, items[1].data, items[1].len, kek);
        if (rc == kIOReturnSuccess)
            rc = fvUnwrapAccessToken(dev, items[3].data, items[3].len, kek, nullptr);
        if (rc == kIOReturnSuccess && items[4].len == kAcmHandleBytes) {
            rc = acmAddVerifiedCredentials(items[4].data, items[2].data + kFvIdOff, items[3].data + kFvIdOff,
                                           items[0].data, items[0].len);
        }
        if (rc == kIOReturnSuccess)
            rc = writeOutput(args, kEmptySeq, sizeof(kEmptySeq));
    }
    wipe(dev, sizeof(dev));
    wipe(kek, sizeof(kek));
    return rc;
}

// aks_fv_set_protection (84): scalars (op, flags, der_addr, der_len);
// DER: SEQUENCE { params, arg3, arg4, arg5 }.
// op 3 (aks_fv_bind_access_token, flags=0): arg3 = passcode, arg4 = verifier, arg5 = unbound access token.
// op 16/17 (aks_fv_grant_ownership / aks_fv_owners_exist): return kOwnershipUnsupported (no SEP LocalPolicy).
IOReturn fvSetProtection(IOExternalMethodArguments *args, uint32_t caps)
{
    if (!(caps & kCapFileVault))
        return kIOReturnNotPermitted;
    if (args->scalarInputCount != 4 || !args->scalarInput || args->scalarOutputCount != 0 ||
        (args->scalarInput[0] >> 32) != 0 || (args->scalarInput[1] >> 32) != 0)
        return kIOReturnBadArgument;
    FvDerBuf der;
    IOReturn rc = der.copyinFrom(args->scalarInput[2], args->scalarInput[3]);
    if (rc != kIOReturnSuccess)
        return rc;
    DerSlice items[4];
    uint8_t dev[SHA256_DIGEST_LENGTH], kek[kFvKeyBytes], bound[kFvBlobBytes];
    const uint64_t op = args->scalarInput[0], flags = args->scalarInput[1];
    if (!parseDerOctetSeq(der.data, der.len, items, 4) || !validFvParams(items[0])) {
        rc = kIOReturnBadArgument;
    } else if (op == kFvOpBindAccessToken) {
        if (flags != 0 || items[1].len > kMaxSecretBytes) {
            rc = kIOReturnBadArgument;
        } else if (!deviceKey(dev)) {
            rc = kAksError;
        } else {
            rc = fvUnwrapVerifier(dev, items[2].data, items[2].len, items[1].data, items[1].len, kek);
            if (rc == kIOReturnSuccess)
                rc = fvBindAccessToken(dev, items[3].data, items[3].len, kek, bound);
            if (rc == kIOReturnSuccess)
                rc = writeFvBlobOut(args, bound);
        }
    } else if (op == kFvOpGrantOwnership || op == kFvOpOwnersExist) {
        rc = kOwnershipUnsupported;
    } else {
        rc = kAksError;
    }
    wipe(dev, sizeof(dev));
    wipe(kek, sizeof(kek));
    wipe(bound, sizeof(bound));
    return rc;
}

// aks_fv_get_blob_state (85): no scalars; struct in: SEQUENCE { params, blob }; struct out: libaks DER SET dict.
IOReturn fvGetBlobState(IOExternalMethodArguments *args, uint32_t caps)
{
    if (!(caps & kCapFileVault))
        return kIOReturnNotPermitted;
    if (args->scalarInputCount != 0 || args->scalarOutputCount != 0)
        return kIOReturnBadArgument;
    FvDerBuf inDer;
    IOReturn rc = inDer.readFromArgs(args);
    if (rc != kIOReturnSuccess)
        return rc;
    DerSlice items[2];
    uint8_t dev[SHA256_DIGEST_LENGTH], outDer[256];
    if (!parseDerOctetSeq(inDer.data, inDer.len, items, 2) || !validFvParams(items[0])) {
        rc = kIOReturnBadArgument;
    } else if (!deviceKey(dev) || !fvValidateBlob(dev, items[1].data, items[1].len, 0)) {
        rc = kAksError;
    } else {
        const size_t n = encodeFvBlobState(items[1].data, outDer, sizeof(outDer));
        rc = n ? writeOutput(args, outDer, n) : kIOReturnNoSpace;
    }
    wipe(dev, sizeof(dev));
    wipe(outDer, sizeof(outDer));
    return rc;
}

bool hasEntitlement(task_t task, const char *name)
{
    OSObject *value = task ? IOUserClient::copyClientEntitlement(task, name) : nullptr;
    const bool ok = value == kOSBooleanTrue;
    if (value)
        value->release();
    return ok;
}

uint32_t capabilities(task_t task, void *security)
{
    if (!hasEntitlement(task, "com.apple.keystore.filevault"))
        return 0;
    const bool root = IOUserClient::clientHasPrivilege(security, kIOClientPrivilegeAdministrator) == kIOReturnSuccess;
    return kCapFileVault | (root && hasEntitlement(task, "com.apple.keystore.domain.select") ? kCapDomainSelect : 0);
}

IOReturn call(uint32_t selector, IOExternalMethodArguments *args, uint32_t caps)
{
    switch (selector) {
    case kSelFvNewVek: return fvNewVek(args, caps);
    case kSelFvVerify: return fvVerify(args, caps);
    case kSelFvNewKek: return fvNewKek(args, caps);
    case kSelFvRewrap: return fvRewrap(args, caps);
    case kSelFvGetSize: return fvGetSize(args, caps);
    case kSelFvSetProtection: return fvSetProtection(args, caps);
    case kSelFvGetBlobState: return fvGetBlobState(args, caps);
    default: return kAksError;
    }
}
}  // namespace
}  // namespace unixnu::aks_securetoken
