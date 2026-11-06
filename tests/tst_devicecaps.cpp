// SPDX-License-Identifier: GPL-3.0-or-later
#include "devicecaps.h"

#include <QTest>

#include <linux/input-event-codes.h>

#include <bitset>
#include <initializer_list>

using namespace QindaBorders;

namespace {

// The three bitmaps the kernel's joydev driver looks at.
struct Bits {
    std::bitset<EV_CNT> ev;
    std::bitset<ABS_CNT> abs;
    std::bitset<KEY_CNT> key;
};

Bits bits(std::initializer_list<int> ev, std::initializer_list<int> abs, std::initializer_list<int> keys)
{
    Bits b;
    for (int code : ev)
        b.ev.set(code);
    for (int code : abs)
        b.abs.set(code);
    for (int code : keys)
        b.key.set(code);
    return b;
}

// What the kernel will hold for a device built from `caps`: input_register_device() adds
// EV_SYN, and uinput's UI_ABS_SETUP sets the axis bit.
Bits bitsOf(const DeviceCaps &caps)
{
    Bits b;
    for (quint16 type : eventTypes(caps))
        b.ev.set(type);
    for (int code = 0; code < KEY_CNT; ++code)
        b.key[code] = hasCode(caps.keys, code);
    for (int code = 0; code < ABS_CNT; ++code)
        b.abs[code] = hasCode(caps.absolutes, code);
    return b;
}

Bits bitsOf(VirtualDevice device) { return bitsOf(deviceCaps(device)); }

// AGENT-CONTRACT: a copy of the kernel's joydev decision, from
// drivers/input/joydev.c (identical in Linux 6.18 and 7.3): joydev_ids[],
// joydev_blacklist[] and joydev_dev_is_absolute_mouse(). If a kernel changes
// the rule, tests/tst_injector_live.cpp is the check against the real thing.

// joydev_ids[]: the "could be a joystick" pre-filter.
bool joydevIdMatches(const Bits &d)
{
    const bool axis = d.ev[EV_ABS] && (d.abs[ABS_X] || d.abs[ABS_Z] || d.abs[ABS_WHEEL] || d.abs[ABS_THROTTLE]);
    const bool button = d.ev[EV_KEY] && (d.key[BTN_JOYSTICK] || d.key[BTN_GAMEPAD] || d.key[BTN_TRIGGER_HAPPY]);
    return axis || button;
}

// joydev_blacklist[]: touch and digitiser devices. (Its other rows match
// Sony/Nintendo/THQ vendor ids with an accelerometer; ours is pid.codes.)
bool joydevBlacklisted(const Bits &d)
{
    return d.ev[EV_KEY] && (d.key[BTN_TOUCH] || d.key[BTN_DIGI]);
}

// joydev_dev_is_absolute_mouse(); our bus is BUS_VIRTUAL, never BUS_AMIGA.
bool joydevIsAbsoluteMouse(const Bits &d)
{
    std::bitset<EV_CNT> ev;
    ev.set(EV_ABS).set(EV_KEY).set(EV_SYN);
    bool eventTypesMatch = d.ev == ev;
    ev.set(EV_MSC);
    eventTypesMatch = eventTypesMatch || d.ev == ev;
    ev.set(EV_REL);
    eventTypesMatch = eventTypesMatch || d.ev == ev;
    if (!eventTypesMatch)
        return false;

    std::bitset<ABS_CNT> abs;
    abs.set(ABS_X).set(ABS_Y);
    if (d.abs != abs)
        return false;

    std::bitset<KEY_CNT> key;
    key.set(BTN_LEFT).set(BTN_RIGHT).set(BTN_MIDDLE);
    return d.key == key;
}

// joydev_match() after joydev_ids[] matched: true when /dev/input/js* appears.
bool joydevClaims(const Bits &d)
{
    return joydevIdMatches(d) && !joydevBlacklisted(d) && !joydevIsAbsoluteMouse(d);
}

} // namespace

class TestDeviceCaps : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    // The model above must agree with devices whose behaviour is known, or the
    // checks on our own devices would prove nothing.
    void joydevModelAgreesWithKnownDevices()
    {
        // Absolute mice that joydev is documented to skip.
        const Bits vmwareMouse = bits({EV_ABS, EV_KEY, EV_SYN}, {ABS_X, ABS_Y}, {BTN_LEFT, BTN_RIGHT, BTN_MIDDLE});
        const Bits ilo2 = bits({EV_ABS, EV_KEY, EV_SYN, EV_MSC}, {ABS_X, ABS_Y}, {BTN_LEFT, BTN_RIGHT, BTN_MIDDLE});
        const Bits qemuTablet = bits({EV_ABS, EV_KEY, EV_REL, EV_MSC, EV_SYN}, {ABS_X, ABS_Y},
                                     {BTN_LEFT, BTN_RIGHT, BTN_MIDDLE});
        QVERIFY(!joydevClaims(vmwareMouse));
        QVERIFY(!joydevClaims(ilo2));
        QVERIFY(!joydevClaims(qemuTablet));

        // Real joysticks and gamepads.
        QVERIFY(joydevClaims(bits({EV_ABS, EV_KEY, EV_SYN}, {ABS_X, ABS_Y}, {BTN_TRIGGER, BTN_THUMB})));
        QVERIFY(joydevClaims(bits({EV_ABS, EV_KEY, EV_SYN}, {ABS_X, ABS_Y, ABS_RX, ABS_RY}, {BTN_SOUTH, BTN_EAST})));
        QVERIFY(joydevClaims(bits({EV_KEY, EV_SYN}, {}, {BTN_TRIGGER_HAPPY})));

        // Touch screens and tablets are blacklisted, plain mice never match.
        QVERIFY(!joydevClaims(bits({EV_ABS, EV_KEY, EV_SYN}, {ABS_X, ABS_Y}, {BTN_TOUCH})));
        QVERIFY(!joydevClaims(bits({EV_ABS, EV_KEY, EV_SYN}, {ABS_X, ABS_Y}, {BTN_TOOL_PEN, BTN_STYLUS})));
        QVERIFY(!joydevClaims(bits({EV_KEY, EV_REL, EV_SYN}, {}, {BTN_LEFT, BTN_RIGHT})));

        // The two traps this suite exists for: an absolute mouse with a fourth
        // button, and EV_REL without EV_MSC, are both "joysticks" to joydev.
        QVERIFY(joydevClaims(bits({EV_ABS, EV_KEY, EV_SYN, EV_MSC}, {ABS_X, ABS_Y},
                                  {BTN_LEFT, BTN_RIGHT, BTN_MIDDLE, BTN_SIDE})));
        QVERIFY(joydevClaims(bits({EV_ABS, EV_KEY, EV_REL, EV_SYN}, {ABS_X, ABS_Y}, {BTN_LEFT, BTN_RIGHT, BTN_MIDDLE})));
    }

    // The regression: 0.1.0 shipped a pointer with EV_REL but no EV_MSC and
    // BTN_LEFT..BTN_TASK, and the running kernel gave it /dev/input/js2.
    void joydevModelSeesTheOldPointerAsAJoystick()
    {
        const Bits oldPointer = bits({EV_KEY, EV_ABS, EV_REL, EV_SYN}, {ABS_X, ABS_Y},
                                     {BTN_LEFT, BTN_RIGHT, BTN_MIDDLE, BTN_SIDE, BTN_EXTRA, BTN_FORWARD, BTN_BACK, BTN_TASK});
        QVERIFY(joydevClaims(oldPointer));

        // Either half of the old shape is enough on its own, so both must be fixed.
        Bits onlyButtonsFixed = oldPointer;
        for (int code : {BTN_SIDE, BTN_EXTRA, BTN_FORWARD, BTN_BACK, BTN_TASK})
            onlyButtonsFixed.key.reset(code);
        QVERIFY2(joydevClaims(onlyButtonsFixed), "EV_REL without EV_MSC alone must still be claimed");

        Bits onlyMscAdded = oldPointer;
        onlyMscAdded.ev.set(EV_MSC);
        QVERIFY2(joydevClaims(onlyMscAdded), "the extra buttons alone must still be claimed");
    }

    void pointerIsAnAbsoluteMouseToJoydev()
    {
        const Bits pointer = bitsOf(VirtualDevice::Pointer);
        QVERIFY2(joydevIsAbsoluteMouse(pointer), "pointer must match joydev_dev_is_absolute_mouse()");
        QVERIFY2(!joydevClaims(pointer), "joydev would create a /dev/input/js* node for the pointer");
        // Spelled out: the wheels' EV_REL is only allowed next to EV_MSC.
        QVERIFY(pointer.ev[EV_REL] && pointer.ev[EV_MSC]);
        QVERIFY(pointer.abs == bits({}, {ABS_X, ABS_Y}, {}).abs);
        QVERIFY(pointer.key == bits({}, {}, {BTN_LEFT, BTN_RIGHT, BTN_MIDDLE}).key);
    }

    // Each way of leaving the absolute-mouse shape brings the js* node back.
    void everyDeviationFromTheAbsoluteMouseShapeIsClaimed()
    {
        const Bits pointer = bitsOf(VirtualDevice::Pointer);
        const auto claimed = [&pointer](const char *what, auto change) {
            Bits changed = pointer;
            change(changed);
            QVERIFY2(joydevClaims(changed), what);
        };
        claimed("EV_REL without EV_MSC", [](Bits &b) { b.ev.reset(EV_MSC); });
        claimed("a fourth button (BTN_SIDE)", [](Bits &b) { b.key.set(BTN_SIDE); });
        claimed("the last mouse button (BTN_TASK)", [](Bits &b) { b.key.set(BTN_TASK); });
        claimed("a missing BTN_MIDDLE", [](Bits &b) { b.key.reset(BTN_MIDDLE); });
        claimed("a third axis (ABS_Z)", [](Bits &b) { b.abs.set(ABS_Z); });
        claimed("a pressure axis", [](Bits &b) { b.abs.set(ABS_PRESSURE); });
    }

    void keyboardAndNudgeNeverGetAJoystickNode()
    {
        for (VirtualDevice device : {VirtualDevice::Keyboard, VirtualDevice::Nudge}) {
            const Bits b = bitsOf(device);
            QVERIFY2(!joydevClaims(b), deviceCaps(device).role);
            // Not even a candidate: no absolute axis, no joystick/gamepad/touch/digitiser button.
            QVERIFY2(!joydevIdMatches(b), deviceCaps(device).role);
            QVERIFY(!b.ev[EV_ABS]);
            QVERIFY(!b.key[BTN_TOUCH] && !b.key[BTN_DIGI]);
        }
    }

    // AGENT-GUARD in devicecaps.cpp: udev must keep tagging the pointer
    // ID_INPUT_MOUSE with absolute axes, and libinput keep emitting absolute motion.
    void pointerStaysAnAbsoluteMouseForUdevAndLibinput()
    {
        const DeviceCaps &pointer = deviceCaps(VirtualDevice::Pointer);
        QVERIFY(hasCode(pointer.absolutes, ABS_X) && hasCode(pointer.absolutes, ABS_Y));
        QVERIFY(hasCode(pointer.keys, BTN_LEFT));
        QVERIFY(!hasCode(pointer.rels, REL_X) && !hasCode(pointer.rels, REL_Y));
        for (int code = BTN_DIGI; code <= BTN_TOOL_QUADTAP; ++code)
            QVERIFY2(!hasCode(pointer.keys, code), "no BTN_TOUCH / BTN_TOOL_* / BTN_STYLUS on the pointer");
        // udev's joystick test (has_joystick_axes_or_buttons) must not fire.
        for (int code : {BTN_1, BTN_TRIGGER, BTN_A})
            QVERIFY(!hasCode(pointer.keys, code));
        for (int code : {ABS_RX, ABS_RY, ABS_RZ, ABS_THROTTLE, ABS_RUDDER, ABS_WHEEL, ABS_GAS, ABS_BRAKE})
            QVERIFY(!hasCode(pointer.absolutes, code));
        // Wheels keep working through the pointer.
        for (int code : {REL_WHEEL, REL_HWHEEL, REL_WHEEL_HI_RES, REL_HWHEEL_HI_RES})
            QVERIFY(hasCode(pointer.rels, code));
        QVERIFY(hasCode(pointer.misc, MSC_SCAN));
    }

    void nudgeIsARelativeMouseThatCarriesTheExtraButtons()
    {
        const DeviceCaps &nudge = deviceCaps(VirtualDevice::Nudge);
        QVERIFY(hasCode(nudge.rels, REL_X) && hasCode(nudge.rels, REL_Y));
        QVERIFY(nudge.absolutes.empty());
        QVERIFY(hasCode(nudge.keys, BTN_LEFT)); // keeps it a mouse for udev
        for (int code : {BTN_SIDE, BTN_EXTRA, BTN_FORWARD, BTN_BACK, BTN_TASK})
            QVERIFY(hasCode(nudge.keys, code));
    }

    void keyboardKeepsItsKeyRanges()
    {
        const DeviceCaps &keyboard = deviceCaps(VirtualDevice::Keyboard);
        for (int code : {KEY_ESC, KEY_A, KEY_Z, KEY_ENTER, KEY_LEFTMETA, KEY_OK, KEY_VOLUMEUP, KEY_PLAYPAUSE})
            QVERIFY(hasCode(keyboard.keys, code));
        QVERIFY(!hasCode(keyboard.keys, KEY_RESERVED));
        QVERIFY(keyboard.rels.empty() && keyboard.absolutes.empty() && keyboard.misc.empty());
    }

    void everyMouseButtonHasExactlyOneRoute()
    {
        for (quint32 code = 0; code <= KEY_MAX; ++code) {
            const std::optional<VirtualDevice> device = deviceForButton(code);
            const bool mouseButton = code >= BTN_LEFT && code <= BTN_TASK;
            QCOMPARE(device.has_value(), mouseButton);
            if (!device)
                continue;
            // The chosen device really declares the button; otherwise the kernel drops it.
            QVERIFY(hasCode(deviceCaps(*device).keys, code));
            const bool pointerButton = code == BTN_LEFT || code == BTN_RIGHT || code == BTN_MIDDLE;
            QVERIFY(*device == (pointerButton ? VirtualDevice::Pointer : VirtualDevice::Nudge));
        }
    }

    void eventTypesFollowTheCodeLists()
    {
        for (VirtualDevice device : {VirtualDevice::Keyboard, VirtualDevice::Pointer, VirtualDevice::Nudge}) {
            const DeviceCaps &caps = deviceCaps(device);
            const std::vector<quint16> types = eventTypes(caps);
            std::bitset<EV_CNT> seen;
            for (quint16 type : types) {
                QVERIFY2(!seen[type], "event type listed twice");
                seen.set(type);
            }
            QVERIFY(seen[EV_SYN]);
            QCOMPARE(bool(seen[EV_KEY]), !caps.keys.empty());
            QCOMPARE(bool(seen[EV_REL]), !caps.rels.empty());
            QCOMPARE(bool(seen[EV_ABS]), !caps.absolutes.empty());
            QCOMPARE(bool(seen[EV_MSC]), !caps.misc.empty());
            QCOMPARE(seen.count(), types.size());
        }
    }

    void devicesHaveDistinctIdentities()
    {
        const DeviceCaps &keyboard = deviceCaps(VirtualDevice::Keyboard);
        const DeviceCaps &pointer = deviceCaps(VirtualDevice::Pointer);
        const DeviceCaps &nudge = deviceCaps(VirtualDevice::Nudge);
        QVERIFY(keyboard.product != pointer.product && pointer.product != nudge.product
                && keyboard.product != nudge.product);
        QCOMPARE(QByteArray(keyboard.role), QByteArray("keyboard"));
        QCOMPARE(QByteArray(pointer.role), QByteArray("pointer"));
        QCOMPARE(QByteArray(nudge.role), QByteArray("nudge"));
    }
};

QTEST_GUILESS_MAIN(TestDeviceCaps)
#include "tst_devicecaps.moc"
