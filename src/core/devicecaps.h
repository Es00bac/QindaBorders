// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QtGlobal>

#include <optional>
#include <span>
#include <vector>

namespace QindaBorders {

// Inclusive run of evdev codes of one kind (KEY_*/BTN_*, REL_*, ABS_*, MSC_*).
struct CodeRange {
    quint16 first;
    quint16 last;
};

enum class VirtualDevice { Keyboard, Pointer, Nudge };

// What one virtual input device advertises to the kernel, as pure data: no
// device is opened here, so the sets can be checked against the kernel's own
// rules in tests/tst_devicecaps.cpp.
//
// AGENT-CONTRACT: Injector (src/service/injector.cpp) applies exactly these
// tables to /dev/uinput, and tests/tst_injector_live.cpp checks the devices
// the kernel really creates. Event types are derived from the code lists
// (eventTypes()), never listed by hand, so a list can't lose its type.
// Ownership: the spans point at static tables. Threading: read-only, any thread.
struct DeviceCaps {
    const char *role;                     // the device is named "<prefix> <role>"
    quint16 product;                      // product id under the pid.codes vendor id
    std::span<const CodeRange> keys;      // KEY_* / BTN_*
    std::span<const CodeRange> rels;      // REL_*
    std::span<const CodeRange> absolutes; // ABS_* (each gets the 0..65535 range)
    std::span<const CodeRange> misc;      // MSC_*
};

const DeviceCaps &deviceCaps(VirtualDevice device);

// EV_SYN, plus one EV_* type for every non-empty code list. The kernel drops
// codes whose event type was not declared, so the types follow the lists.
std::vector<quint16> eventTypes(const DeviceCaps &caps);

bool hasCode(std::span<const CodeRange> ranges, quint32 code);

// The device that carries an evdev mouse button (BTN_LEFT..BTN_TASK): the
// absolute pointer for left/right/middle, the relative nudge device for the
// rest. Anything else is not a mouse button we replay: nullopt.
std::optional<VirtualDevice> deviceForButton(quint32 code);

} // namespace QindaBorders
