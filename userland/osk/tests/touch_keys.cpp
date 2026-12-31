// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host tests for where the touch keyboard's keys are and what fingers on them send.
#include "../TouchKeys.h"
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <set>
#include <vector>

enum : unsigned { kA = 0x04, kB = 0x05, kShift = 0xe1, kRightShift = 0xe5, kOption = 0xe2, kCommand = 0xe3 };

static unsigned keyOf(unsigned usage) {
    for (unsigned key = 0; key < kTouchKeyCount; ++key)
        if (kTouchKeys[key].usage == usage) return key;
    assert(!"no such key");
    return 0;
}

static void testLayout() {
    unsigned quarters[kTouchRows] = {}, row = 0, before = kTouchWhole;
    std::set<unsigned> usages;
    for (const TouchKey &key : kTouchKeys) {
        assert(key.row == row || key.row == row + 1);  // touch_rect takes a row's keys to be neighbours in the table
        row = key.row;
        assert((before == kTouchUpper) == (key.part == kTouchLower));  // the two halves of one place
        before = key.part;
        if (key.part != kTouchLower) quarters[row] += key.quarters;
        assert(usages.insert(key.usage).second);
        assert((key.name == nullptr) == (key.mac != kTouchNoCode) && (key.name || !key.symbol));
    }
    // The function keys in their order, and what is above what on a MacBook: a digit's column is half a key left of its letter's.
    for (unsigned n = 0; n < kTouchMediaCount; ++n) assert(keyOf(kTouchF1 + n) == keyOf(kTouchF1) + n && touch_is_function(keyOf(kTouchF1 + n)));
    const auto at = [](unsigned usage) { return touch_rect(keyOf(usage), 58, 17); };
    assert(at(0x1e).x == 4 && at(0x14).x == 6 && at(kA).x == 7 && at(0x1d).x == 9);
    assert(at(kTouchUp).x == at(kTouchDown).x && at(kTouchUp).y + at(kTouchUp).h == at(kTouchDown).y && at(kTouchUp).h == 1.5f);
    assert(at(kTouchLeft).x + 4 == at(kTouchUp).x && at(kTouchRight).x == at(kTouchUp).x + 4 && at(kTouchRight).h == 3);
    for (unsigned sum : quarters) assert(sum == kTouchRowQuarters);

    const float screens[][2] = {{1696, 1200}, {1200, 1696}, {3392, 2400}, {2400, 3392}, {1132, 800}, {800, 1132}, {1440, 900}, {900, 1440}};
    for (const auto &screen : screens) {
        const auto [w, h] = touch_size(screen[0], screen[1], 0);
        assert(h > 0 && h <= screen[1] * 0.4f && w > 0 && w <= screen[0]);
        // Lying, the keyboard leaves room beside it; standing, it needs all of the width or nearly. The keys are a little lower than wide.
        assert(screen[0] > screen[1] ? w < screen[0] * 0.65f : w > screen[0] * 0.9f);
        assert(std::fabs(touch_row_height(h) - w * 4 / (float)kTouchRowQuarters * 0.9f) <= 1.51f);
        double area = 0;
        for (unsigned a = 0; a < kTouchKeyCount; ++a) {
            const TouchRect r = touch_rect(a, w, h);
            assert(r.x >= 0 && r.y >= 0 && r.x + r.w <= w + 0.01f && r.y + r.h <= h + 0.01f);
            area += double(r.w) * r.h;
            assert(touch_hit(r.x + r.w / 2, r.y + r.h / 2, w, h) == a);
            for (unsigned b = 0; b < a; ++b) {
                const TouchRect o = touch_rect(b, w, h);
                assert(r.x + 0.01f >= o.x + o.w || o.x + 0.01f >= r.x + r.w || r.y + 0.01f >= o.y + o.h || o.y + 0.01f >= r.y + r.h);
            }
        }
        // As much as the keyboard and no overlap: no gap either.
        assert(std::fabs(area / (double(w) * h) - 1) < 1e-4);
        assert(touch_hit(-1, h / 2, w, h) == kTouchKeyCount && touch_hit(w / 2, h, w, h) == kTouchKeyCount);
    }
}

// This tablet's screen in points, and the setting for another size.
static void testSize() {
    const TouchSize usual = touch_size(1440, 900, 0);
    assert(usual.width == 921 && usual.height == 323);
    assert(touch_size(1440, 900, 60).width < usual.width && touch_size(1440, 900, 80).height > usual.height);
    const TouchSize whole = touch_size(1440, 900, 100);
    assert(whole.width == 1440 && whole.height == 357);
    for (const long nonsense : {-1L, 1L, 44L, 101L, 100000L}) assert(touch_size(1440, 900, nonsense).width == usual.width);
}

// The input bits the descriptor declares, and a usage in them at the place the report has it.
static void testDescriptor() {
    unsigned size = 0, count = 0, input = 0, output = 0;
    for (unsigned i = 0; i < sizeof(kTouchDescriptor);) {
        const uint8_t item = kTouchDescriptor[i], length = item & 3;
        const uint8_t value = length ? kTouchDescriptor[i + 1] : 0;
        if ((item & 0xfc) == 0x74) size = value;
        if ((item & 0xfc) == 0x94) count = value;
        if ((item & 0xfc) == 0x80) input += size * count;
        if ((item & 0xfc) == 0x90) output += size * count;
        i += 1 + length;
    }
    assert(input == 8 * sizeof(TouchReport) && sizeof(TouchReport) == 16 && output == 8);
    for (const TouchKey &key : kTouchKeys)
        assert(key.usage < 8 * sizeof(TouchReport::keys) || (key.usage >= kTouchModifiers && key.usage < kTouchModifiers + 8) ||
               key.usage >= kTouchGlobe);
}

// Fingers on the keys, and the reports they sent.
struct Hands {
    TouchState state = {};
    std::vector<TouchReport> sent;

    void take(TouchReports out) {
        assert(out.count <= 3);
        for (unsigned i = 0; i < out.count; ++i) {
            // A modifier and a key never change together: which came first would be the system's guess.
            const TouchReport before = sent.empty() ? TouchReport{} : sent.back(), &after = out.report[i];
            const bool keys = memcmp(before.keys, after.keys, sizeof(after.keys)) || before.fn != after.fn ||
                              memcmp(before.media, after.media, sizeof(after.media));
            assert(keys != (before.modifiers != after.modifiers));
            sent.push_back(after);
        }
        assert(sent.empty() || !memcmp(&sent.back(), &state.now, sizeof(state.now)));
    }
    void down(unsigned usage) { take(touch_down(&state, keyOf(usage))); }
    void up(unsigned usage, bool tapped = true) { take(touch_up(&state, keyOf(usage), tapped)); }
    void tap(unsigned usage) { down(usage), up(usage); }
    bool has(unsigned usage) const {
        const TouchReport &r = state.now;
        if (usage >= kTouchModifiers) return r.modifiers >> (usage - kTouchModifiers) & 1;
        return usage >= kTouchMedia ? r.media[(usage - kTouchMedia) / 8] >> usage % 8 & 1 : r.keys[usage / 8] >> usage % 8 & 1;
    }
    bool idle() const { return !memcmp(&state.now, std::array<uint8_t, sizeof(TouchReport)>{}.data(), sizeof(TouchReport)); }
};

static void testKeys() {
    Hands h;
    // The second key goes down before the first lifts, as in fast typing.
    h.down(kA), h.down(kB);
    assert(h.has(kA) && h.has(kB));
    h.up(kA);
    assert(!h.has(kA) && h.has(kB));
    h.up(kB);
    assert(h.idle() && h.sent.size() == 4);

    // A second finger on a key that is down types it again, and the key is up when both have lifted.
    h.sent.clear();
    h.down(kA), h.down(kA);
    assert(h.sent.size() == 3 && h.has(kA));
    h.up(kA);
    assert(h.has(kA));
    h.up(kA);
    assert(h.idle());

    h.down(kTouchGlobe);
    assert(h.state.now.fn == 1);
    h.up(kTouchGlobe);
    assert(h.idle());
}

static void testTappedModifiers() {
    Hands h;
    // For one key, up to its lift.
    h.tap(kShift);
    assert(h.has(kShift));
    h.down(kA);
    assert(h.has(kShift));
    h.up(kA);
    assert(h.idle());

    // The next key goes down first: without the shift.
    h.tap(kShift), h.down(kA), h.down(kB);
    assert(!h.has(kShift) && h.has(kA) && h.has(kB));
    h.up(kA), h.up(kB);
    assert(h.idle());

    // Two of them for the same key.
    h.tap(kCommand), h.tap(kShift);
    assert(h.has(kCommand) && h.has(kShift));
    h.tap(kA);
    assert(h.idle());

    // Tapped again: not for the next key.
    h.tap(kShift), h.tap(kShift);
    assert(h.idle());
    // A tapped one that is then held belongs to the finger.
    h.tap(kShift), h.down(kShift), h.tap(kA), h.tap(kB);
    assert(h.has(kShift));
    h.up(kShift);
    assert(h.idle());

    // The Globe key and caps lock are not the next key.
    h.tap(kShift), h.tap(kTouchGlobe), h.tap(kTouchCapsLock);
    assert(h.has(kShift));
    h.tap(kA);
    assert(h.idle());
}

static void testHeldModifiers() {
    Hands h;
    h.down(kShift), h.tap(kA), h.tap(kB);
    assert(h.has(kShift));
    h.up(kShift);  // short, but a key went down with it
    assert(h.idle());

    h.down(kShift), h.up(kShift, false);
    assert(h.idle());

    // Each shift is its own.
    h.down(kShift), h.down(kRightShift), h.up(kShift, false);
    assert(!h.has(kShift) && h.has(kRightShift));
    h.up(kRightShift, false);
    assert(h.idle());

    // One held, one tapped: the tapped one goes with the key, the held one stays.
    h.down(kOption), h.tap(kShift), h.tap(kA);
    assert(h.has(kOption) && !h.has(kShift));
    h.up(kOption);
    assert(h.idle());
}

static void testFunctionKeys() {
    Hands h;
    // As on a MacBook: the brightness, the volume and so on by themselves, F1 with fn, the other way round with the user's setting.
    for (unsigned n = 0; n < kTouchMediaCount; ++n) {
        h.down(kTouchF1 + n);
        assert(h.has(kTouchMedia + n) && !h.has(kTouchF1 + n));
        h.up(kTouchF1 + n);
        assert(h.idle());
        h.down(kTouchGlobe), h.down(kTouchF1 + n);
        assert(h.has(kTouchF1 + n) && !h.has(kTouchMedia + n));
        h.up(kTouchF1 + n), h.up(kTouchGlobe);
        assert(h.idle());
    }
    h.state.plainFunction = true;
    h.down(kTouchF12);
    assert(h.has(kTouchF12) && !h.has(kTouchMedia + 11));
    h.up(kTouchF12);
    // The setting outlives a release of all keys.
    touch_release(&h.state);
    assert(h.state.plainFunction);

    const unsigned pairs[][2] = {{kTouchLeft, kTouchHome}, {kTouchRight, kTouchEnd}, {kTouchUp, kTouchPageUp}, {kTouchDown, kTouchPageDown},
                                 {kTouchDelete, kTouchForwardDelete}, {kTouchReturn, kTouchEnter}};
    for (const auto &[key, other] : pairs) {
        // The key lifts as what it went down as, whichever finger leaves first.
        h.down(kTouchGlobe), h.down(key), h.up(kTouchGlobe);
        assert(h.has(other) && !h.has(key));
        h.up(key);
        assert(h.idle());
        h.down(key), h.down(kTouchGlobe), h.up(key), h.up(kTouchGlobe);
        assert(h.idle());
    }
    h.down(kTouchGlobe), h.down(kA);
    assert(h.has(kA));
    h.up(kA), h.up(kTouchGlobe);
    assert(h.idle());
}

static void testRelease() {
    Hands h;
    h.down(kShift), h.down(kA);
    const TouchReport none = {};
    TouchReports out = touch_release(&h.state);
    assert(out.count == 1 && !memcmp(&out.report[0], &none, sizeof(none)) && h.idle());
    // Nothing more to say, also when the fingers that were on the keys lift.
    assert(touch_release(&h.state).count == 0);
    assert(touch_up(&h.state, keyOf(kA), true).count == 0 && touch_up(&h.state, keyOf(kShift), true).count == 0 && h.idle());
}

int main() {
    testLayout();
    testSize();
    testDescriptor();
    testKeys();
    testTappedModifiers();
    testHeldModifiers();
    testFunctionKeys();
    testRelease();
    std::puts("touch keys PASS");
    return 0;
}
