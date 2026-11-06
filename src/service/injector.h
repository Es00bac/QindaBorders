// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "devicecaps.h"

#include <QByteArray>
#include <QPointF>
#include <QRect>
#include <QSet>
#include <QString>

namespace QindaBorders {

// Replays the peer's input on this machine through three /dev/uinput devices
// (what each advertises is a pure table in src/core/devicecaps.cpp):
//  - a keyboard (all KEY_* codes),
//  - an absolute pointer (VM-tablet style: ABS_X/ABS_Y + left/right/middle +
//    wheels),
//  - a small relative "nudge" mouse: pushes the local cursor over an
//    InputCapture barrier for SendToPeer(), and carries the side/extra/back/
//    forward/task buttons that the absolute pointer must not have.
//
// AGENT-NOTE: none of the three may get a /dev/input/js* node (older games
// that read js* would pick it over the real controller). The kernel's joydev
// driver only skips an absolute pointer with exactly the left/right/middle
// buttons; see the AGENT-GUARD in devicecaps.cpp before touching a capability.
//
// AGENT-CONTRACT: absolute positions map through qindaqt-kwin
// src/backends/libinput/connection.cpp, which scales the device range to
// workspace()->geometry().size() and uses the result as a global position.
// So `moveTo` takes compositor logical coordinates and divides by the
// desktop's right/bottom extent (KWin keeps the desktop origin at 0,0).
//
// Pressed keys and buttons are tracked so releaseAll() can lift everything
// when control leaves, and a release for something never pressed here (a
// drag that started on the other machine) is ignored.
//
// Needs write access to /dev/uinput (the `input` group on QindaQt systems).
// Threading: main thread. Lifetime: owns the device fds.
class Injector
{
public:
    // The devices are named "<namePrefix> keyboard|pointer|nudge". Only tests
    // pass another prefix, so their short-lived devices can't be mistaken for
    // (or collide with) the running service's own.
    explicit Injector(QByteArray namePrefix = QByteArrayLiteral("QindaBorders"));
    ~Injector();
    Injector(const Injector &) = delete;
    Injector &operator=(const Injector &) = delete;

    bool open(QString *error);
    void close();
    bool isOpen() const { return m_keyboard >= 0 && m_pointer >= 0; }

    void setDesktop(const QRect &bounds) { m_desktop = bounds; }
    void moveTo(QPointF global);
    void button(quint32 code, bool pressed);
    void key(quint32 code, bool pressed);
    // Hi-res wheel units, 120 per notch; x right, y down (as libei reports).
    void scroll(qint32 x120, qint32 y120);
    void nudge(int dx, int dy);
    void releaseAll();

private:
    int fdFor(VirtualDevice device) const;

    QByteArray m_namePrefix;
    QRect m_desktop;
    int m_keyboard = -1;
    int m_pointer = -1;
    int m_nudge = -1;
    QSet<quint32> m_keysDown;
    QSet<quint32> m_buttonsDown;
    qint32 m_wheelRemainderX = 0;
    qint32 m_wheelRemainderY = 0;
};

} // namespace QindaBorders
