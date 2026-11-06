// SPDX-License-Identifier: GPL-3.0-or-later
#include "devicecaps.h"

#include <linux/input-event-codes.h>

#include <algorithm>

namespace QindaBorders {

namespace {

constexpr CodeRange one(quint16 code) { return {code, code}; }

// AGENT-GUARD: the keyboard carries no BTN_* block (BTN_MISC..KEY_OK-1) and
// nothing from BTN_DPAD_UP up. Gamepad and joystick buttons (BTN_JOYSTICK,
// BTN_GAMEPAD, BTN_TRIGGER_HAPPY) or BTN_TOUCH/BTN_DIGI would make the kernel
// joydev driver give the keyboard a /dev/input/js* node or turn it into a
// touch device. tst_devicecaps checks it.
constexpr CodeRange kKeyboardKeys[] = {{KEY_ESC, BTN_MISC - 1}, {KEY_OK, BTN_DPAD_UP - 1}};

// AGENT-GUARD: no REL_X/REL_Y and no BTN_TOUCH/BTN_TOOL_* on the pointer. udev
// then tags it ID_INPUT_MOUSE with absolute axes (like a VM tablet) and
// libinput emits POINTER_MOTION_ABSOLUTE; adding either turns it into a
// relative mouse or a touch device and Injector::moveTo() stops being exact.
//
// AGENT-GUARD: joydev (drivers/input/joydev.c) gives every input device with
// an ABS_X axis or a joystick/gamepad button a /dev/input/js* node, and older
// games that read js* then pick it instead of the real controller. It skips
// an absolute pointer only when joydev_dev_is_absolute_mouse() holds, which
// needs ALL of:
//   1. event types exactly {ABS, KEY, SYN}, or {ABS, KEY, SYN, MSC}, or
//      {ABS, KEY, SYN, MSC, REL}. EV_REL is allowed only together with EV_MSC;
//   2. absolute axes exactly ABS_X and ABS_Y;
//   3. keys exactly BTN_LEFT, BTN_RIGHT and BTN_MIDDLE.
// So the pointer keeps MSC_SCAN (its only job is to put EV_MSC next to the
// wheels' EV_REL), no third axis, and no other button. BTN_SIDE..BTN_TASK go
// out of the nudge device instead: a purely relative device never gets a js*
// node. Breaking any one of the three brings the js* node back (it did in
// 0.1.0, as /dev/input/js2). tests/tst_devicecaps.cpp re-implements the rule
// and tests/tst_injector_live.cpp asks the running kernel.
constexpr CodeRange kPointerKeys[] = {{BTN_LEFT, BTN_MIDDLE}};
constexpr CodeRange kPointerRels[] = {one(REL_WHEEL), one(REL_HWHEEL), one(REL_WHEEL_HI_RES),
                                      one(REL_HWHEEL_HI_RES)};
constexpr CodeRange kPointerAbsolutes[] = {{ABS_X, ABS_Y}};
constexpr CodeRange kPointerMisc[] = {one(MSC_SCAN)};

// AGENT-NOTE: BTN_LEFT is here so udev still calls this a mouse (rel axes +
// BTN_LEFT). The side/extra/back/forward/task buttons live here because the
// pointer is not allowed to have them (see the joydev guard above).
constexpr CodeRange kNudgeKeys[] = {one(BTN_LEFT), {BTN_SIDE, BTN_TASK}};
constexpr CodeRange kNudgeRels[] = {{REL_X, REL_Y}};

constexpr DeviceCaps kKeyboard{"keyboard", 0x0001, kKeyboardKeys, {}, {}, {}};
constexpr DeviceCaps kPointer{"pointer", 0x0002, kPointerKeys, kPointerRels, kPointerAbsolutes, kPointerMisc};
constexpr DeviceCaps kNudge{"nudge", 0x0003, kNudgeKeys, kNudgeRels, {}, {}};

} // namespace

const DeviceCaps &deviceCaps(VirtualDevice device)
{
    switch (device) {
    case VirtualDevice::Keyboard:
        return kKeyboard;
    case VirtualDevice::Pointer:
        return kPointer;
    case VirtualDevice::Nudge:
        return kNudge;
    }
    Q_UNREACHABLE();
}

std::vector<quint16> eventTypes(const DeviceCaps &caps)
{
    std::vector<quint16> types{EV_SYN};
    if (!caps.keys.empty())
        types.push_back(EV_KEY);
    if (!caps.rels.empty())
        types.push_back(EV_REL);
    if (!caps.absolutes.empty())
        types.push_back(EV_ABS);
    if (!caps.misc.empty())
        types.push_back(EV_MSC);
    return types;
}

bool hasCode(std::span<const CodeRange> ranges, quint32 code)
{
    return std::any_of(ranges.begin(), ranges.end(),
                       [code](const CodeRange &range) { return code >= range.first && code <= range.last; });
}

std::optional<VirtualDevice> deviceForButton(quint32 code)
{
    if (hasCode(kPointer.keys, code))
        return VirtualDevice::Pointer;
    if (hasCode(kNudge.keys, code))
        return VirtualDevice::Nudge;
    return std::nullopt;
}

} // namespace QindaBorders
