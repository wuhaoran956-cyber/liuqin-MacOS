// SPDX-License-Identifier: BSD-2-Clause-Patent
// From yzddmr6/onepluspad-2pro-macos userland/osk (0.16.0, 99d7077).
// The touch keyboard's keys, where they are and what they send: plain C, so the host tests cover it.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

// Usages of the Keyboard/Keypad page (USB HID Usage Tables 1.4, 10) where the code asks for one by name; the last two are not
// on that page.
enum {
    kTouchReturn = 0x28,
    kTouchDelete = 0x2a,
    kTouchSpace = 0x2c,
    kTouchCapsLock = 0x39,
    kTouchF1 = 0x3a,
    kTouchF12 = 0x45,
    kTouchHome = 0x4a,
    kTouchPageUp = 0x4b,
    kTouchForwardDelete = 0x4c,
    kTouchEnd = 0x4d,
    kTouchPageDown = 0x4e,
    kTouchRight = 0x4f,
    kTouchLeft = 0x50,
    kTouchDown = 0x51,
    kTouchUp = 0x52,
    kTouchEnter = 0x58,
    kTouchModifiers = 0xe0,
    kTouchGlobe = 0xf0,
    kTouchHide = 0xf1,
};

typedef struct {
    uint8_t usage;
    uint8_t mac;       // kVK_ code (HIToolbox Events.h) of a key whose legend the keyboard layout decides, or kTouchNoCode
    uint8_t row;
    uint8_t quarters;  // width in quarters of a letter key
    uint8_t part;      // of its row's height
    const char *name;  // legend of the others
    const char *symbol;  // name of a system symbol on it
} TouchKey;
enum { kTouchNoCode = 0xff, kTouchRows = 6, kTouchRowQuarters = 58 };
enum { kTouchWhole, kTouchUpper, kTouchLower };  // the lower half is under the key before it

#define LAYOUT(usage, mac, row) {usage, mac, row, 4, kTouchWhole, NULL, NULL}
#define WORD(usage, row, quarters, name) {usage, kTouchNoCode, row, quarters, kTouchWhole, name, NULL}
#define SIGN(usage, row, quarters, name, symbol) {usage, kTouchNoCode, row, quarters, kTouchWhole, name, symbol}
// liuqin: the keys of a MacBook (ANSI), where a row is 14.5 letter keys wide; the source's have no function row. The function keys have
// what a MacBook Air's do, and the place of Touch ID lowers the keyboard. The left and right arrows are as high as their row, for fingers.
static const TouchKey kTouchKeys[] = {
    WORD(0x29, 0, 6, "esc"), SIGN(kTouchF1, 0, 4, "F1", "sun.min"), SIGN(0x3b, 0, 4, "F2", "sun.max"),
    SIGN(0x3c, 0, 4, "F3", "rectangle.3.group"), SIGN(0x3d, 0, 4, "F4", "magnifyingglass"), SIGN(0x3e, 0, 4, "F5", "mic"),
    SIGN(0x3f, 0, 4, "F6", "moon"), SIGN(0x40, 0, 4, "F7", "backward"), SIGN(0x41, 0, 4, "F8", "playpause"),
    SIGN(0x42, 0, 4, "F9", "forward"), SIGN(0x43, 0, 4, "F10", "speaker"), SIGN(0x44, 0, 4, "F11", "speaker.wave.1"),
    SIGN(kTouchF12, 0, 4, "F12", "speaker.wave.3"), SIGN(kTouchHide, 0, 4, "", "keyboard.chevron.compact.down"),
    LAYOUT(0x35, 0x32, 1), LAYOUT(0x1e, 0x12, 1), LAYOUT(0x1f, 0x13, 1), LAYOUT(0x20, 0x14, 1), LAYOUT(0x21, 0x15, 1),
    LAYOUT(0x22, 0x17, 1), LAYOUT(0x23, 0x16, 1), LAYOUT(0x24, 0x1a, 1), LAYOUT(0x25, 0x1c, 1), LAYOUT(0x26, 0x19, 1),
    LAYOUT(0x27, 0x1d, 1), LAYOUT(0x2d, 0x1b, 1), LAYOUT(0x2e, 0x18, 1), WORD(kTouchDelete, 1, 6, "delete"),
    WORD(0x2b, 2, 6, "tab"), LAYOUT(0x14, 0x0c, 2), LAYOUT(0x1a, 0x0d, 2), LAYOUT(0x08, 0x0e, 2), LAYOUT(0x15, 0x0f, 2),
    LAYOUT(0x17, 0x11, 2), LAYOUT(0x1c, 0x10, 2), LAYOUT(0x18, 0x20, 2), LAYOUT(0x0c, 0x22, 2), LAYOUT(0x12, 0x1f, 2),
    LAYOUT(0x13, 0x23, 2), LAYOUT(0x2f, 0x21, 2), LAYOUT(0x30, 0x1e, 2), LAYOUT(0x31, 0x2a, 2),
    WORD(kTouchCapsLock, 3, 7, "caps lock"), LAYOUT(0x04, 0x00, 3), LAYOUT(0x16, 0x01, 3), LAYOUT(0x07, 0x02, 3), LAYOUT(0x09, 0x03, 3),
    LAYOUT(0x0a, 0x05, 3), LAYOUT(0x0b, 0x04, 3), LAYOUT(0x0d, 0x26, 3), LAYOUT(0x0e, 0x28, 3), LAYOUT(0x0f, 0x25, 3),
    LAYOUT(0x33, 0x29, 3), LAYOUT(0x34, 0x27, 3), WORD(kTouchReturn, 3, 7, "return"),
    WORD(0xe1, 4, 9, "shift"), LAYOUT(0x1d, 0x06, 4), LAYOUT(0x1b, 0x07, 4), LAYOUT(0x06, 0x08, 4), LAYOUT(0x19, 0x09, 4),
    LAYOUT(0x05, 0x0b, 4), LAYOUT(0x11, 0x2d, 4), LAYOUT(0x10, 0x2e, 4), LAYOUT(0x36, 0x2b, 4), LAYOUT(0x37, 0x2f, 4),
    LAYOUT(0x38, 0x2c, 4), WORD(0xe5, 4, 9, "shift"),
    SIGN(kTouchGlobe, 5, 4, "fn", "globe"), SIGN(0xe0, 5, 4, "control", "control"), SIGN(0xe2, 5, 4, "option", "option"),
    SIGN(0xe3, 5, 5, "command", "command"), WORD(kTouchSpace, 5, 20, ""), SIGN(0xe7, 5, 5, "command", "command"),
    SIGN(0xe6, 5, 4, "option", "option"), SIGN(kTouchLeft, 5, 4, "", "arrowtriangle.left.fill"),
    {kTouchUp, kTouchNoCode, 5, 4, kTouchUpper, "", "arrowtriangle.up.fill"},
    {kTouchDown, kTouchNoCode, 5, 4, kTouchLower, "", "arrowtriangle.down.fill"},
    SIGN(kTouchRight, 5, 4, "", "arrowtriangle.right.fill"),
};
#undef LAYOUT
#undef WORD
#undef SIGN
enum { kTouchKeyCount = sizeof(kTouchKeys) / sizeof(kTouchKeys[0]) };

static inline bool touch_is_function(unsigned key) {
    return kTouchKeys[key].usage >= kTouchF1 && kTouchKeys[key].usage <= kTouchF12;
}

// The function row is two thirds as high as the others.
enum { kTouchRowThirds = 3, kTouchThirds = kTouchRowThirds * kTouchRows - 1 };
static inline unsigned touch_row_top(unsigned row) {
    return row ? kTouchRowThirds * row - 1 : 0;
}
static inline float touch_row_height(float height) {
    return height * (float)kTouchRowThirds / (float)kTouchThirds;
}

// The source's keyboard is as wide as the screen and takes two fifths of its height. On this 11 inch panel (0.165 mm a point) 64 % of the
// long side make letter keys of 10.5 x 9.4 mm; a screen that is narrower than that, standing, has the keyboard over its whole width.
// PERCENT is of the long side.
enum { kTouchPercent = 64, kTouchPercentLeast = 45 };
typedef struct {
    float width, height;
} TouchSize;

static inline TouchSize touch_size(float screenWidth, float screenHeight, long percent) {
    if (percent < kTouchPercentLeast || percent > 100) percent = kTouchPercent;
    const float wanted = (screenWidth > screenHeight ? screenWidth : screenHeight) * percent / 100;
    // In whole points, a row's thirds too: the rows' edges are sharp.
    const int width = (int)(wanted < screenWidth ? wanted : screenWidth);
    const int third = (int)(width * 4 * 0.9f / (float)kTouchRowQuarters / (float)kTouchRowThirds + 0.5f);
    const int most = (int)(screenHeight * 0.4f / (float)kTouchThirds);
    const TouchSize size = {(float)width, (float)(kTouchThirds * (third < most ? third : most))};
    return size;
}

typedef struct {
    float x, y, w, h;
} TouchRect;

// From the top left corner of a keyboard of that size. The keys cover it without a gap: a touch between two legends still counts.
static inline TouchRect touch_rect(unsigned key, float width, float height) {
    const TouchKey *const k = &kTouchKeys[key];
    unsigned before = 0;
    for (unsigned i = k->part == kTouchLower ? key - 1 : key; i-- > 0 && kTouchKeys[i].row == k->row;)
        if (kTouchKeys[i].part != kTouchLower) before += kTouchKeys[i].quarters;
    const float x = width * before / (float)kTouchRowQuarters, end = width * (before + k->quarters) / (float)kTouchRowQuarters;
    const float top = height * touch_row_top(k->row) / (float)kTouchThirds, under = height * touch_row_top(k->row + 1u) / (float)kTouchThirds;
    const float middle = (top + under) / 2, y = k->part == kTouchLower ? middle : top, bottom = k->part == kTouchUpper ? middle : under;
    const TouchRect r = {x, y, end - x, bottom - y};
    return r;
}

// The key at a point, kTouchKeyCount outside the keyboard.
static inline unsigned touch_hit(float x, float y, float width, float height) {
    for (unsigned key = 0; key < kTouchKeyCount; ++key) {
        const TouchRect r = touch_rect(key, width, height);
        if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) return key;
    }
    return kTouchKeyCount;
}

// What the function keys do on a MacBook Air (FnFunctionUsageMap of its keyboard), F1 first: the display darker and brighter, Mission
// Control, Spotlight, dictation, do not disturb, back, play, forward, mute, softer, louder. The brightness and Mission Control have the
// usages here that need no driver of Apple's own keyboards. All but do not disturb are of the Consumer page.
#define TOUCH_CONSUMER(usage) 0x0a, (usage) & 0xff, (usage) >> 8
enum { kTouchMedia = 0x80, kTouchMediaCount = kTouchF12 - kTouchF1 + 1 };  // kTouchMedia + n: bit n of TouchReport's media

// The input report of kTouchDescriptor. A bit for each key: any number can be down, and none waits for another to lift.
typedef struct {
    uint8_t modifiers;  // from usage 0xe0
    uint8_t fn;         // bit 0
    uint8_t keys[12];   // from usage 0
    uint8_t media[2];
} TouchReport;

static const uint8_t kTouchDescriptor[] = {
    0x05, 0x01,                    // Usage Page (Generic Desktop)
    0x09, 0x06,                    // Usage (Keyboard)
    0xa1, 0x01,                    // Collection (Application)
    0x15, 0x00, 0x25, 0x01,        //   Logical Minimum (0), Maximum (1)
    0x75, 0x01,                    //   Report Size (1)
    0x05, 0x07,                    //   Usage Page (Keyboard/Keypad)
    0x19, 0xe0, 0x29, 0xe7,        //   Usage Minimum (Left Control), Maximum (Right GUI)
    0x95, 0x08, 0x81, 0x02,        //   Report Count (8), Input (Data, Variable, Absolute)
    0x06, 0xff, 0x00, 0x09, 0x03,  //   Usage Page (Apple Vendor Top Case), Usage (Keyboard Fn): the Globe key
    0x95, 0x01, 0x81, 0x02,        //   Report Count (1), Input (Data, Variable, Absolute)
    0x95, 0x07, 0x81, 0x01,        //   Report Count (7), Input (Constant)
    0x05, 0x07,                    //   Usage Page (Keyboard/Keypad)
    0x19, 0x00, 0x29, 0x5f,        //   Usage Minimum (0), Maximum (0x5f)
    0x95, 0x60, 0x81, 0x02,        //   Report Count (96), Input (Data, Variable, Absolute)
    0x05, 0x0c,                    //   Usage Page (Consumer)
    TOUCH_CONSUMER(0x70), TOUCH_CONSUMER(0x6f), TOUCH_CONSUMER(0x29f), TOUCH_CONSUMER(0x221), TOUCH_CONSUMER(0xcf),
    0x95, 0x05, 0x81, 0x02,        //   Report Count (5), Input (Data, Variable, Absolute)
    0x05, 0x01, 0x09, 0x9b,        //   Usage Page (Generic Desktop), Usage (System Do Not Disturb)
    0x95, 0x01, 0x81, 0x02,        //   Report Count (1), Input (Data, Variable, Absolute)
    0x05, 0x0c,                    //   Usage Page (Consumer)
    TOUCH_CONSUMER(0xb4), TOUCH_CONSUMER(0xcd), TOUCH_CONSUMER(0xb3), TOUCH_CONSUMER(0xe2), TOUCH_CONSUMER(0xea), TOUCH_CONSUMER(0xe9),
    0x95, 0x06, 0x81, 0x02,        //   Report Count (6), Input (Data, Variable, Absolute)
    0x95, 0x04, 0x81, 0x01,        //   Report Count (4), Input (Constant)
    0x05, 0x08, 0x09, 0x02,        //   Usage Page (LEDs), Usage (Caps Lock)
    0x95, 0x01, 0x91, 0x02,        //   Report Count (1), Output (Data, Variable, Absolute)
    0x95, 0x07, 0x91, 0x01,        //   Report Count (7), Output (Constant)
    0xc0,                          // End Collection
};
#undef TOUCH_CONSUMER

// What the fingers hold. A modifier tapped stays down for the next key: until that key lifts or another one goes down.
typedef struct {
    TouchReport now;
    uint8_t fingers[kTouchKeyCount];
    uint8_t sends[kTouchKeyCount];  // what a key that is down went down as
    bool plainFunction;             // the user's setting: F1 without fn, and the other thing with it
    uint8_t latched;  // modifiers tapped, kept down for the next key
    uint8_t spent;    // modifiers that do not latch when they lift: a key went down with them, or this tap ended a latch
    uint8_t taken;    // 1 + the key the latched modifiers went down with
} TouchState;

// The reports of one touch, in order: a modifier and a key never change in the same one.
typedef struct {
    TouchReport report[3];
    unsigned count;
} TouchReports;

static inline uint8_t touch_modifier(unsigned key) {
    const uint8_t usage = kTouchKeys[key].usage;
    return usage >= kTouchModifiers && usage < kTouchModifiers + 8 ? (uint8_t)(1u << (usage - kTouchModifiers)) : 0;
}

static inline void touch_set(TouchState *s, uint8_t *byte, uint8_t bits, bool on, TouchReports *out) {
    const uint8_t value = on ? *byte | bits : *byte & ~bits;
    if (value == *byte) return;
    *byte = value;
    out->report[out->count++] = s->now;
}

// What a key is with the fn key as it is now; the system does this by itself for Apple's own keyboards only.
static inline uint8_t touch_meaning(const TouchState *s, unsigned key) {
    const uint8_t usage = kTouchKeys[key].usage;
    const bool fn = s->now.fn & 1;
    if (touch_is_function(key)) return fn == s->plainFunction ? (uint8_t)(kTouchMedia + usage - kTouchF1) : usage;
    if (!fn) return usage;
    switch (usage) {
    case kTouchLeft: return kTouchHome;
    case kTouchRight: return kTouchEnd;
    case kTouchUp: return kTouchPageUp;
    case kTouchDown: return kTouchPageDown;
    case kTouchDelete: return kTouchForwardDelete;
    case kTouchReturn: return kTouchEnter;
    default: return usage;
    }
}

static inline void touch_set_key(TouchState *s, unsigned key, bool on, TouchReports *out) {
    if (on) s->sends[key] = touch_meaning(s, key);
    const uint8_t usage = s->sends[key], bit = (uint8_t)(1u << usage % 8);
    if (usage == kTouchGlobe) touch_set(s, &s->now.fn, 1, on, out);
    else if (usage >= kTouchMedia) touch_set(s, &s->now.media[(usage - kTouchMedia) / 8], bit, on, out);
    else touch_set(s, &s->now.keys[usage / 8], bit, on, out);
}

static inline void touch_unlatch(TouchState *s, TouchReports *out) {
    const uint8_t latched = s->latched;
    s->latched = s->taken = 0;
    touch_set(s, &s->now.modifiers, latched, false, out);
}

static inline TouchReports touch_down(TouchState *s, unsigned key) {
    TouchReports out = {{{0, 0, {0}, {0}}}, 0};
    const uint8_t modifier = touch_modifier(key), usage = kTouchKeys[key].usage;
    const bool again = s->fingers[key]++ > 0;
    if (s->taken) touch_unlatch(s, &out);
    if (modifier) {
        if (again) return out;
        if (s->latched & modifier) s->spent |= modifier;
        else s->spent &= ~modifier;
        s->latched &= ~modifier;
        touch_set(s, &s->now.modifiers, modifier, true, &out);
        return out;
    }
    // A second finger on the key types it again.
    if (again) touch_set_key(s, key, false, &out);
    s->spent |= s->now.modifiers;
    if (s->latched && usage != kTouchGlobe && usage != kTouchCapsLock) s->taken = (uint8_t)(key + 1);
    touch_set_key(s, key, true, &out);
    return out;
}

// TAPPED: the finger was on the key for a tap, not to hold it.
static inline TouchReports touch_up(TouchState *s, unsigned key, bool tapped) {
    TouchReports out = {{{0, 0, {0}, {0}}}, 0};
    const uint8_t modifier = touch_modifier(key);
    if (!s->fingers[key] || --s->fingers[key]) return out;
    if (!modifier) {
        touch_set_key(s, key, false, &out);
        if (s->taken == key + 1) touch_unlatch(s, &out);
    } else if (tapped && !(s->spent & modifier)) {
        s->latched |= modifier;
    } else {
        touch_set(s, &s->now.modifiers, modifier, false, &out);
    }
    return out;
}

// Every key up, whatever still touches them.
static inline TouchReports touch_release(TouchState *s) {
    TouchReports out = {{{0, 0, {0}, {0}}}, 0};
    const TouchReport none = {0, 0, {0}, {0}};
    const bool plainFunction = s->plainFunction;
    out.count = memcmp(&s->now, &none, sizeof(none)) != 0;
    memset(s, 0, sizeof(*s));
    s->plainFunction = plainFunction;
    return out;
}

#ifdef __cplusplus
}
#endif
