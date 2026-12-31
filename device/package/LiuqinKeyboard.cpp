// SPDX-License-Identifier: BSD-2-Clause-Patent
// Liuqin WN8030 keyboard-cover transport (I2C13 / QUP1 SE5 at 0xa94000, client 0x4c).
// The bridge runs its onboard firmware; each 68-byte frame carries keyboard,
// consumer and touchpad reports. This driver also repairs the board bring-up:
// the DTS requires pull-up on GPIO48/49 and both PM8350C LDOs are voted through
// the applications RSC before the controller is released from reset.
#include "LiuqinInputBoard.h"
#include "QcomRpmh.h"
#include "AppsSmmuLock.h"
#include <IOKit/IOMessage.h>
#include <libkern/OSKextLib.h>
#include <mach/kmod.h>
extern "C" {
#include "GeniI2c.h"
#include "Wn8030.h"
}
extern kmod_info_t g_kernel_kmod_info;
extern "C" void cover_init(void) __asm__("__GLOBAL__sub_I_KeyboardCover.cpp");
extern "C" IOService *sheng_keyboard_cover_allocate(void);
// [0] started [1] setup attempts [2] transport ready [3] HID ready [4] irqs [5] reads [6] frames [7] reports [8] keys [9] errors
// [10] bus error [11] bus error_status [12] setup failure code [13] pin levels [14] HID failures [15] touchpad reports
extern "C" {volatile int32_t native_keyboard_stats[16];}
extern "C" {volatile int32_t native_keyboard_ctl[2];}   // [0] backlight level requested, [1] command ok bits

namespace {
inline void setupFail(int code) {native_keyboard_stats[12] = code;}
struct Keyboard {
    LqRegion gcc, se;
    LqPin reset, wake, power, irq, status, sda, scl;
    GeniI2c bus = {};
    volatile unsigned pending = 0;
    unsigned frames = 0, reports = 0, errors = 0, reads = 0, keys = 0, touchpad = 0;
    volatile unsigned irqs = 0;
};
Keyboard *kb;
IOService *hid;
bool started;

uint32_t readBus(void *ctx, uint32_t off) { return lqRead(reinterpret_cast<uintptr_t>(ctx), off); }
void writeBus(void *ctx, uint32_t off, uint32_t value) { lqWrite(reinterpret_cast<uintptr_t>(ctx), off, value); }

void irq(void *) {
    if (kb && kb->irq.ack()) {
        __atomic_fetch_add(&kb->irqs, 1, __ATOMIC_RELAXED);
        __atomic_fetch_add(&kb->pending, 1, __ATOMIC_RELEASE);
        thread_wakeup((event_t)&kb->pending);
    }
}

// Two PM8350C LDOs (L12C 1.8 V, L13C 3.304 V) through active TCS 0 of apps_rsc.
// TCS 0 is otherwise unused on this board (ADSP uses TCS 1, USB and WCN use TCS 2).
bool enableBridgeRails() {
    LqRegion db, rsc;
    if (!db.map(0x80860000ULL, 0x20000) || !rsc.map(0x17a20000ULL, 0x10000) ||
        lqRead(db.va, 4) != QCOM_CMD_DB_MAGIC) {
        setupFail(5);
        printf("LQ103 KEYBOARD PMIC cmd-db/rsc unavailable\n");
        return false;
    }
    uint8_t *copy = static_cast<uint8_t *>(IOMallocData(0x20000));
    if (!copy) return false;
    for (unsigned i = 0; i < 0x20000; i += 4) {
        const uint32_t w = lqRead(db.va, i);
        memcpy(copy + i, &w, 4);
    }
    QcomRpmhResource l12 = {}, l13 = {};
    const int e12 = qcom_cmd_db_find(copy, 0x20000, "ldoc12", &l12);
    const int e13 = qcom_cmd_db_find(copy, 0x20000, "ldoc13", &l13);
    IOFreeData(copy, 0x20000);
    const uint32_t rscId = lqRead(rsc.va, 0);
    if (e12 || e13 || !l12.address || !l13.address) {
        setupFail(6);
        printf("LQ103 KEYBOARD PMIC lookup fail l12=%d/%x l13=%d/%x rsc=%x\n", e12, l12.address, e13, l13.address, rscId);
        return false;
    }
    const QcomRscLayout layout = qcom_rsc_layout(rscId);
    const unsigned tcs = 0;
    const uint32_t base = layout.tcs_stride * tcs;
    const unsigned irqBit = 1u << tcs;
    // Enable completion status for our TCS and make sure an old completion is clear.
    const uint32_t curIrq = lqRead(rsc.va, 0xd00 + 0);
    lqWrite(rsc.va, 0xd00 + 0, curIrq | irqBit);
    lqWrite(rsc.va, 0xd00 + layout.irq_clear, irqBit);
    auto send = [&](uint32_t address, uint32_t value) -> bool {
        // One data command per request. The written address is the resource's
        // own register (base+8 mode, base voltage, base+4 enable).
        const uint32_t addrs[1] = {address};
        const uint32_t vals[1] = {value};
        QcomRpmhWrite writes[16];
        const unsigned n = qcom_rpmh_active_request(&layout, tcs, addrs, vals, 1, writes, 16);
        if (!n) return false;
        for (unsigned i = 0; i < n; ++i) lqWrite(rsc.va, 0xd00 + writes[i].offset, writes[i].value);
        bool done = false;
        for (unsigned i = 0; i < 5000; ++i) {
            const uint32_t ist = lqRead(rsc.va, 0xd00 + layout.irq_status);
            const uint32_t st = lqRead(rsc.va, 0xd00 + base + layout.status);
            if ((ist & irqBit) && (st & 1u)) { done = true; break; }
            lqDelayUs(10);
        }
        const unsigned m = qcom_rpmh_finish(&layout, tcs, writes, 16);
        for (unsigned i = 0; i < m; ++i) lqWrite(rsc.va, 0xd00 + writes[i].offset, writes[i].value);
        return done;
    };
    bool ok = true;
    ok &= send(l12.address + 8u, 7u);
    ok &= send(l12.address, 1800u);
    ok &= send(l12.address + 4u, 1u);
    ok &= send(l13.address + 8u, 7u);
    ok &= send(l13.address, 3304u);
    ok &= send(l13.address + 4u, 1u);
    printf("LQ103 KEYBOARD PMIC rsc=%x l12=%x l13=%x tcs=%u ok=%u\n", rscId, l12.address, l13.address, tcs, ok ? 1u : 0u);
    if (!ok) setupFail(7);
    return ok;
}

void setBusFunction(uintptr_t pin, uint32_t function) {
    const uint32_t present = lqRead(pin, 0) & (1u << 11);
    lqWrite(pin, 0, (lqRead(pin, 0) & ~0xffu) | (function << 2) | 3u | present | (present ? 1u << 12 : 0));
}

bool setup() {
    if (!kb) kb = new Keyboard;
    if (!kb || !kb->gcc.map(0x100000, 0x63000)) {setupFail(1); return false;}
    const unsigned bits = (1u << 18) | (1u << 19) | (1u << 20) | (1u << 21) | (1u << 27);
    if (!lqVote(kb->gcc.va, bits)) {
        setupFail(2);
        printf("LQ103 KEYBOARD CLOCK vote fail vote=%x\n", lqRead(kb->gcc.va, 0x62008));
        return false;
    }
    const unsigned halts[] = {0x3314c, 0x33140, 0x28004, 0x28008, 0x28610};
    for (unsigned off : halts) {
        unsigned tries = 0;
        while ((lqRead(kb->gcc.va, off) & (1u << 31)) && !(lqRead(kb->gcc.va, off) & 2u)) {
            if (++tries > 2000) {
                setupFail(3);
                printf("LQ103 KEYBOARD CLOCK halt timeout off=%x val=%x\n", off, lqRead(kb->gcc.va, off));
                return false;
            }
            lqDelayUs(10);
        }
    }
    const uintptr_t rcg = kb->gcc.va + 0x28618;
    printf("LQ103 KEYBOARD CLOCK cmd=%x cfg=%x dfs=%x cbcr=%x\n",
           lqRead(rcg, 0), lqRead(rcg, 4), lqRead(rcg, 0x14), lqRead(kb->gcc.va, 0x28610));
    if (!kb->reset.setup(83, 1u << 9) || !kb->wake.setup(42, (1u << 9) | 1u) ||
        !kb->power.setup(62, 1u << 9) || !kb->irq.setup(50, 0) ||
        !kb->status.setup(46, 0) || !kb->sda.setup(48, 3u) || !kb->scl.setup(49, 3u)) {setupFail(4); return false;}
    kb->reset.output(false); kb->wake.output(false); kb->power.output(false);
    // DTS qup_i2c13_data_clk: function qup13 (1) with bias-pull-up on GPIO48/49.
    setBusFunction(kb->sda.va, 1u);
    setBusFunction(kb->scl.va, 1u);
    lqDelayUs(20);
    printf("LQ103 KEYBOARD BUS pre sda=%u scl=%u irq=%u\n", kb->sda.level(), kb->scl.level(), kb->irq.level());
    const bool rails = enableBridgeRails();
    lqSleep(20);
    printf("LQ103 KEYBOARD BUS off sda=%u scl=%u rails=%u\n", kb->sda.level(), kb->scl.level(), rails ? 1u : 0u);
    kb->power.output(true);
    lqSleep(2);
    kb->reset.output(true);
    lqSleep(20);
    kb->wake.output(true);
    lqSleep(50);
    printf("LQ103 KEYBOARD BUS on sda=%u scl=%u irq=%u\n", kb->sda.level(), kb->scl.level(), kb->irq.level());
    printf("LQ103 KEYBOARD PADS sda=%x/%x scl=%x/%x reset=%x wake=%x power=%x irq=%x\n",
           lqRead(kb->sda.va, 0), lqRead(kb->sda.va, 4), lqRead(kb->scl.va, 0), lqRead(kb->scl.va, 4),
           lqRead(kb->reset.va, 0), lqRead(kb->wake.va, 0), lqRead(kb->power.va, 0), lqRead(kb->irq.va, 0));
    if (!kb->se.map(0xa94000, 0x4000)) {setupFail(8); return false;}
    // Linux geni_se_io_init: clock gating and serial output controls on.
    lqWrite(kb->se.va, 0x28, lqRead(kb->se.va, 0x28) | 0x7f);
    lqWrite(kb->se.va, 0xe30, lqRead(kb->se.va, 0xe30) | 0xf);
    lqWrite(kb->se.va, 0x24, 0x7f);
    lqWrite(kb->se.va, 0x20, 1);
    lqWrite(kb->se.va, 0xe18, 0);
    unsigned level = 8;
    for (unsigned i = 0; i < 8; ++i) {
        if (lqClockHz(lqRead(rcg, 0x1c + i * 4), lqRead(rcg, 0x5c + i * 4), lqRead(rcg, 0x9c + i * 4)) == 19200000) { level = i; break; }
    }
    if (level == 8) { setupFail(9); printf("LQ103 KEYBOARD CLOCK no 19.2MHz DFS\n"); return false; }
    lqWrite(kb->se.va, 0x7c, level);
    lqWrite(kb->se.va, GENI_CLK_CFG, (7u << 4) | 1u);            // 100 kHz from 19.2 MHz
    lqWrite(kb->se.va, GENI_SCL_COUNTERS, (10u << 20) | (12u << 10) | 26u);
    // Abort any stale transfer left active by a warm reset or the bootloader.
    lqWrite(kb->se.va, GENI_M_IRQ_EN, 0);
    lqWrite(kb->se.va, GENI_TX_WATERMARK, 0);
    if (lqRead(kb->se.va, GENI_STATUS) & GENI_M_CMD_ACTIVE) {
        lqWrite(kb->se.va, GENI_M_CMD_CTRL, GENI_CMD_CTRL_ABORT);
        for (unsigned i = 0; i < 20 && (lqRead(kb->se.va, GENI_STATUS) & GENI_M_CMD_ACTIVE); ++i) lqSleep(1);
    }
    uint32_t config = 0;
    kb->bus = {};
    const GeniIo io = {readBus, writeBus, reinterpret_cast<void *>(kb->se.va)};
    if (geni_i2c_prepare(&kb->bus, &io, 0x4c, &config)) {
        setupFail(10);
        printf("LQ103 KEYBOARD engine rejected cfg=0x%x if=0x%x\n", config, lqRead(kb->se.va, GENI_IF_DISABLE));
        return false;
    }
    lqWrite(kb->se.va, GENI_SE_IRQ_EN, lqRead(kb->se.va, GENI_SE_IRQ_EN) | GENI_SE_M_IRQ_EN);
    lqWrite(kb->se.va, GENI_RX_WATERMARK, kb->bus.rx_fifo_words - 1);
    lqWrite(kb->se.va, GENI_RX_RFR_WATERMARK, kb->bus.rx_fifo_words);
    printf("LQ103 KEYBOARD ENGINE cgc=%x out=%x force=%x clk=%x dfs=%x if=%x irq=%x/%x fifo=%u/%u\n",
           lqRead(kb->se.va, 0x28), lqRead(kb->se.va, 0x24), lqRead(kb->se.va, 0x20),
           lqRead(kb->se.va, GENI_CLK_CFG), lqRead(kb->se.va, 0x7c), lqRead(kb->se.va, GENI_IF_DISABLE),
           lqRead(kb->se.va, GENI_SE_IRQ_EN), lqRead(kb->se.va, GENI_M_IRQ_EN),
           kb->bus.tx_fifo_words, kb->bus.rx_fifo_words);
    if (!armcpu_spi_share || armcpu_spi_share(32 + 208, irq, nullptr)) {setupFail(11); return false;}
    kb->irq.rising();
    setupFail(0);
    return true;
}

// Control command (66-byte WN8030 frame) over the same GENI I2C engine; used for touchpad enable, LEDs and keyboard backlight.
bool control(uint8_t command, uint8_t value) {
    uint8_t out[1 + WN8030_COMMAND_BYTES];
    const uint32_t n = wn8030_control(out, command, &value, 1);
    if (!n || geni_i2c_start_write_buffer(&kb->bus, out, n)) return false;
    for (unsigned phase = 0; phase < 4; ++phase) {
        for (unsigned ms = 0; ms < 30; ++ms) {
            const int result = geni_i2c_poll(&kb->bus);
            if (result == GeniDone) return true;
            if (result != GeniPending) {geni_i2c_recover(&kb->bus, [](unsigned d) {IODelay(d);}); return false;}
            lqSleep(1);
        }
        if (geni_i2c_timeout(&kb->bus) == GeniFailed) {geni_i2c_recover(&kb->bus, [](unsigned d) {IODelay(d);}); return false;}
    }
    return false;
}

// Keyboard backlight level 0..100; default 0 (off): the cover's firmware otherwise lights it at full, drawing 2-4 W.
unsigned gKbdBacklight;
bool applyCoverState() {
    unsigned level = 0;
    PE_parse_boot_argn("kbd-backlight", &level, sizeof level);
    if (level > 100) level = 100;
    gKbdBacklight = level;
    const bool awake = control(WN8030_CMD_KEYBOARD_POWER, 1);
    const bool touchpad = control(WN8030_CMD_TOUCHPAD, 1);
    const bool caps = control(WN8030_CMD_INDICATOR, WN8030_LED_CAPS_OFF);
    const bool mic = control(WN8030_CMD_INDICATOR, WN8030_LED_MIC_OFF);
    const bool backlight = control(WN8030_CMD_BACKLIGHT, (uint8_t)level);
    native_keyboard_ctl[0] = (int32_t)level;
    native_keyboard_ctl[1] = (int32_t)((awake ? 1 : 0) | (touchpad ? 2 : 0) | (caps ? 4 : 0) | (mic ? 8 : 0) | (backlight ? 16 : 0));
    return touchpad && caps && mic && backlight;
}

bool readFrame(uint8_t *frame) {
    ++kb->reads;
    const uint8_t reg = 0x4c;
    if (geni_i2c_start_read_buffer(&kb->bus, &reg, 1, frame, 68)) return false;
    for (unsigned phase = 0; phase < 4; ++phase) {
        for (unsigned ms = 0; ms < 30; ++ms) {
            int result = geni_i2c_poll(&kb->bus);
            if (result != GeniPending) {
                if (result == GeniDone) return true;
                geni_i2c_recover(&kb->bus, [](unsigned delay) { IODelay(delay); });
                return false;
            }
            // One millisecond between polls, matching the backlight transfer loop: the 68-byte frame takes ~6.5 ms
            // at 100 kHz, so this adds no transfer time and lets the CPU idle instead of busy-waiting.
            lqSleep(1);
        }
        if (kb->reads <= 2) printf("LQ103 KEYBOARD TIMEOUT phase=%u sw=%u status=%x m=%x cmd=%x io=%x tx=%x rx=%x clk=%x cgc=%x\n",
            phase, kb->bus.phase, lqRead(kb->se.va, 0x40), lqRead(kb->se.va, GENI_M_IRQ_STATUS),
            lqRead(kb->se.va, GENI_M_CMD0), lqRead(kb->se.va, 0x908),
            lqRead(kb->se.va, GENI_TX_FIFO_STATUS), lqRead(kb->se.va, GENI_RX_FIFO_STATUS),
            lqRead(kb->se.va, GENI_CLK_CFG), lqRead(kb->se.va, 0x28));
        if (geni_i2c_timeout(&kb->bus) == GeniFailed) {
            geni_i2c_recover(&kb->bus, [](unsigned delay) { IODelay(delay); });
            break;
        }
    }
    return false;
}

void publishAttached(bool attached) {
    if (!hid) return;
    hid->setProperty("keyboard-cover-attached", attached);
    hid->messageClients(kIOMessageServicePropertyChange, const_cast<char *>("keyboard-cover-attached"));
}

void parse(const uint8_t *frame) {
    Wn8030Frame decoded = {};
    if (wn8030_parse(frame, &decoded) == Wn8030Attach && decoded.attached >= 0)
        publishAttached(decoded.attached != 0);
    if (kb->reads <= 8) printf("LQ103 KEYBOARD RAW n=%u %02x%02x%02x%02x%02x%02x%02x%02x %02x%02x%02x%02x%02x%02x%02x%02x\n",
        kb->reads, frame[0], frame[1], frame[2], frame[3], frame[4], frame[5], frame[6], frame[7],
        frame[8], frame[9], frame[10], frame[11], frame[12], frame[13], frame[14], frame[15]);
    if (frame[0] != 0x57 || (frame[2] != 0x39 && frame[2] != 0x4a && frame[2] != 0x5b && frame[2] != 0x6c)) return;
    ++kb->frames;
    for (unsigned at = 3; at < 68 && frame[at];) {
        unsigned wire = 0, report = 0;
        switch (frame[at]) {
        case 2: wire = report = 8; break;
        case 5: wire = report = 9; break;
        case 6: wire = 5; report = 3; break;
        case 0x19: wire = report = 21; break;
        case 0x22: wire = 16; break;
        case 0x23: wire = 32; break;
        default: return;
        }
        if (wire > 68 - at) return;
        if (report) {
            if (frame[at] == 5) ++kb->keys;
            uint8_t translated[21];
            const uint8_t *bytes = frame + at;
            if (frame[at] == 0x19) { ++kb->touchpad; wn8030_touchpad_report(bytes, translated); bytes = translated; }
            if (frame[at] == 2) {
                memcpy(translated, bytes, 8); translated[0] = WN8030_POINTER_ID; translated[1] &= 3;
                int wheel = int16_t(uint16_t(bytes[6]) | (uint16_t(bytes[7]) << 8));
                translated[6] = uint8_t(int8_t(wheel > 127 ? 127 : wheel < -127 ? -127 : wheel));
                translated[7] = 0; bytes = translated;
            }
            sheng_keyboard_cover_input(hid, bytes, report); ++kb->reports;
        }
        at += wire;
    }
}

void snapshot() {
    native_keyboard_stats[4] = (int32_t)kb->irqs;
    native_keyboard_stats[5] = (int32_t)kb->reads;
    native_keyboard_stats[6] = (int32_t)kb->frames;
    native_keyboard_stats[7] = (int32_t)kb->reports;
    native_keyboard_stats[8] = (int32_t)kb->keys;
    native_keyboard_stats[9] = (int32_t)kb->errors;
    native_keyboard_stats[10] = (int32_t)kb->bus.error;
    native_keyboard_stats[11] = (int32_t)kb->bus.error_status;
    native_keyboard_stats[15] = (int32_t)kb->touchpad;
    if (kb->irq.va)
        native_keyboard_stats[13] = (int32_t)(kb->irq.level() | (kb->status.level() << 1) | (kb->reset.level() << 2) |
                                              (kb->wake.level() << 3) | (kb->power.level() << 4) | ((lqRead(kb->irq.va, 8) & 0xffu) << 8));
}

void worker(void *, wait_result_t) {
    thread_set_thread_name(current_thread(), "liuqin-keyboard");
    // HID first, retrying while IOHIDResource or IOHIDFamily is still coming up.
    for (unsigned tries = 0; !hid; ++tries) {
        OSDictionary *match = IOService::serviceMatching("IOHIDResource");
        IOService *resource = match ? IOService::waitForMatchingService(match, 2000000000ULL) : nullptr;
        OSSafeReleaseNULL(match);
        IOService *device = sheng_keyboard_cover_allocate();
        const bool ok = resource && device && device->init() && device->attach(resource) && device->start(resource);
        if (ok) {
            hid = device;
            OSSafeReleaseNULL(resource);
            native_keyboard_stats[3] = 1;
            printf("LQ103 KEYBOARD HID ready\n");
            break;
        }
        native_keyboard_stats[14] = (int32_t)(tries + 1);
        printf("LQ103 KEYBOARD HID start failed attempt=%u provider=%u device=%u\n", tries + 1, resource != nullptr, device != nullptr);
        if (device) { if (resource) device->detach(resource); OSSafeReleaseNULL(device); }
        OSSafeReleaseNULL(resource);
        lqSleep(500);
    }
    unsigned attempts = 0;
    while (!setup()) {
        ++attempts;
        native_keyboard_stats[1] = (int32_t)attempts;
        if (attempts <= 3 || attempts % 20 == 0)
            printf("LQ103 KEYBOARD setup failed attempt=%u code=%d, retrying\n", attempts, native_keyboard_stats[12]);
        lqSleep(500);
    }
    native_keyboard_stats[1] = (int32_t)attempts;
    native_keyboard_stats[2] = 1;
    printf("LQ103 KEYBOARD ready i2c=0xa94000 irq=50 rate=100000\n");
    bool coverConfigured = applyCoverState();
    __atomic_fetch_add(&kb->pending, 1, __ATOMIC_RELEASE);
    unsigned ticks = 0;
    for (;;) {
        // Pure interrupt-driven: after the one initial read at ready, the worker sleeps until the WN8030 GPIO
        // interrupt reports new data. No periodic I2C traffic and no timer wakeups while idle.
        if (!__atomic_load_n(&kb->pending, __ATOMIC_ACQUIRE)) {
            assert_wait((event_t)&kb->pending, THREAD_UNINT);
            if (!__atomic_load_n(&kb->pending, __ATOMIC_ACQUIRE)) (void)thread_block(THREAD_CONTINUE_NULL);
            else clear_wait(current_thread(), THREAD_AWAKENED);
        }
        unsigned n = __atomic_exchange_n(&kb->pending, 0, __ATOMIC_ACQ_REL);
        if (n > 32) n = 32;
        while (n--) {
            uint8_t frame[68] = {};
            if (readFrame(frame)) {
                parse(frame);
                if (!coverConfigured && kb->frames) coverConfigured = applyCoverState();
            } else ++kb->errors;
        }
        snapshot();
        if (++ticks % 50 == 0) printf("LQ103 KEYBOARD STAT irq=%u reads=%u frames=%u reports=%u keys=%u errors=%u bus=%u/%x pins=%u%u%u%u%u cfg=%x vote=%x\n",
            kb->irqs, kb->reads, kb->frames, kb->reports, kb->keys, kb->errors, kb->bus.error, kb->bus.error_status,
            kb->irq.level(), kb->status.level(), kb->reset.level(), kb->wake.level(), kb->power.level(),
            lqRead(kb->irq.va, 8), lqRead(kb->gcc.va, 0x62008));
    }
}
}  // namespace

extern "C" IOService *liuqin_input_hid(void) { return hid; }
extern "C" void liuqin_keyboard_start(void) {
    unsigned enabled = 1;
    PE_parse_boot_argn("keyboard", &enabled, sizeof enabled);
    if (!enabled || started) return;
    started = true;
    native_keyboard_stats[0] = 1;
    if (OSKextLoadKextWithIdentifier("com.apple.iokit.IOHIDFamily")) {
        native_keyboard_stats[12] = 13;
        printf("LQ103 KEYBOARD IOHIDFamily load failed\n");
        return;
    }
    auto handle = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if (!handle) {native_keyboard_stats[12] = 14; return;}
    cover_init();
    if (OSMetaClass::postModLoad(handle)) {native_keyboard_stats[12] = 15; return;}
    thread_t thread;
    if (kernel_thread_start(worker, nullptr, &thread) == KERN_SUCCESS) thread_deallocate(thread);
    else {native_keyboard_stats[12] = 16; printf("LQ103 KEYBOARD worker thread failed\n");}
}
