// SPDX-License-Identifier: GPL-3.0-or-later
#include "injector.h"

#include "devicecaps.h"

#include <QLoggingCategory>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <linux/uinput.h>
#include <optional>
#include <span>
#include <sys/ioctl.h>
#include <unistd.h>
#include <utility>

Q_LOGGING_CATEGORY(lcInject, "qindaborders.inject")

namespace QindaBorders {

namespace {

constexpr int kAbsMax = 65535;

bool isButton(quint32 code) { return code >= BTN_MISC && code < KEY_OK; }

void emitEvent(int fd, quint16 type, quint16 code, qint32 value)
{
    if (fd < 0)
        return;
    input_event ev{};
    ev.type = type;
    ev.code = code;
    ev.value = value;
    if (::write(fd, &ev, sizeof ev) != sizeof ev)
        qCWarning(lcInject) << "uinput write failed:" << strerror(errno);
}

void sync(int fd) { emitEvent(fd, EV_SYN, SYN_REPORT, 0); }

bool absAxis(int fd, quint16 code)
{
    uinput_abs_setup abs{};
    abs.code = code;
    abs.absinfo.minimum = 0;
    abs.absinfo.maximum = kAbsMax;
    return ioctl(fd, UI_ABS_SETUP, &abs) == 0;
}

// Declares every code of `ranges` with the uinput ioctl `request`.
bool setBits(int fd, unsigned long request, std::span<const CodeRange> ranges)
{
    for (const CodeRange &range : ranges)
        for (int code = range.first; code <= range.last; ++code)
            if (ioctl(fd, request, code) != 0)
                return false;
    return true;
}

// AGENT-CONTRACT: this is the only place a DeviceCaps table reaches the
// kernel (see src/core/devicecaps.h). UI_ABS_SETUP also sets the axis' bit.
bool applyCaps(int fd, const DeviceCaps &caps)
{
    for (quint16 type : eventTypes(caps))
        if (ioctl(fd, UI_SET_EVBIT, type) != 0)
            return false;
    if (!setBits(fd, UI_SET_KEYBIT, caps.keys) || !setBits(fd, UI_SET_RELBIT, caps.rels)
        || !setBits(fd, UI_SET_MSCBIT, caps.misc))
        return false;
    for (const CodeRange &range : caps.absolutes)
        for (int code = range.first; code <= range.last; ++code)
            if (!absAxis(fd, quint16(code)))
                return false;
    return true;
}

int create(const QByteArray &namePrefix, VirtualDevice device, QString *error)
{
    const DeviceCaps &caps = deviceCaps(device);
    const QByteArray name = namePrefix + ' ' + caps.role;
    const int fd = ::open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        *error = QStringLiteral("Can't open /dev/uinput (%1). Your user must be in the \"input\" group.")
                     .arg(QString::fromLocal8Bit(strerror(errno)));
        return -1;
    }
    uinput_setup setup{};
    setup.id.bustype = BUS_VIRTUAL;
    setup.id.vendor = 0x1209; // pid.codes open vendor id
    setup.id.product = caps.product;
    setup.id.version = 1;
    std::strncpy(setup.name, name.constData(), UINPUT_MAX_NAME_SIZE - 1);
    if (!applyCaps(fd, caps) || ioctl(fd, UI_DEV_SETUP, &setup) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
        *error = QStringLiteral("Can't create the virtual %1: %2")
                     .arg(QString::fromLatin1(name), QString::fromLocal8Bit(strerror(errno)));
        ::close(fd);
        return -1;
    }
    return fd;
}

void destroy(int &fd)
{
    if (fd >= 0) {
        ioctl(fd, UI_DEV_DESTROY);
        ::close(fd);
        fd = -1;
    }
}

} // namespace

Injector::Injector(QByteArray namePrefix)
    : m_namePrefix(std::move(namePrefix))
{
}

Injector::~Injector()
{
    close();
}

bool Injector::open(QString *error)
{
    if (isOpen())
        return true;
    // AGENT-GUARD: capabilities are set by the tables in src/core/devicecaps.cpp,
    // not here. The pointer must keep two shapes, both tested: no REL_X/REL_Y
    // and no BTN_TOUCH/BTN_TOOL_* (else udev/libinput stop treating it as an
    // absolute mouse and moveTo() is no longer exact), and exactly
    // left/right/middle plus EV_MSC (else the kernel's joydev driver gives it
    // a /dev/input/js* node). Read the guards there before changing any.
    m_keyboard = create(m_namePrefix, VirtualDevice::Keyboard, error);
    m_pointer = create(m_namePrefix, VirtualDevice::Pointer, error);
    m_nudge = create(m_namePrefix, VirtualDevice::Nudge, error);
    if (!isOpen() || m_nudge < 0) {
        close();
        return false;
    }
    return true;
}

void Injector::close()
{
    releaseAll();
    destroy(m_keyboard);
    destroy(m_pointer);
    destroy(m_nudge);
}

void Injector::moveTo(QPointF global)
{
    const double width = std::max(1, m_desktop.x() + m_desktop.width());
    const double height = std::max(1, m_desktop.y() + m_desktop.height());
    // libinput maps value v to v * size / (max - min + 1).
    const auto scale = [](double coordinate, double extent) {
        return qint32(std::clamp(std::lround(coordinate * (kAbsMax + 1) / extent), 0L, long(kAbsMax)));
    };
    emitEvent(m_pointer, EV_ABS, ABS_X, scale(global.x(), width));
    emitEvent(m_pointer, EV_ABS, ABS_Y, scale(global.y(), height));
    sync(m_pointer);
}

int Injector::fdFor(VirtualDevice device) const
{
    switch (device) {
    case VirtualDevice::Keyboard:
        return m_keyboard;
    case VirtualDevice::Pointer:
        return m_pointer;
    case VirtualDevice::Nudge:
        return m_nudge;
    }
    Q_UNREACHABLE();
}

void Injector::button(quint32 code, bool pressed)
{
    // AGENT-GUARD: a button goes out of the device that declares it
    // (deviceForButton): left/right/middle on the pointer, the other mouse
    // buttons on the nudge device. Writing an undeclared code to a device is
    // silently dropped by the kernel, so the click would just vanish.
    const std::optional<VirtualDevice> device = deviceForButton(code);
    if (!device)
        return;
    if (pressed == m_buttonsDown.contains(code))
        return;
    if (pressed)
        m_buttonsDown.insert(code);
    else
        m_buttonsDown.remove(code);
    const int fd = fdFor(*device);
    emitEvent(fd, EV_KEY, quint16(code), pressed ? 1 : 0);
    sync(fd);
}

void Injector::key(quint32 code, bool pressed)
{
    if (code == 0 || code > KEY_MAX || isButton(code))
        return;
    if (pressed == m_keysDown.contains(code))
        return;
    if (pressed)
        m_keysDown.insert(code);
    else
        m_keysDown.remove(code);
    emitEvent(m_keyboard, EV_KEY, quint16(code), pressed ? 1 : 0);
    sync(m_keyboard);
}

void Injector::scroll(qint32 x120, qint32 y120)
{
    // evdev REL_WHEEL is positive *up*; libei dy is positive down.
    const qint32 vertical = -y120;
    const qint32 horizontal = x120;
    if (vertical)
        emitEvent(m_pointer, EV_REL, REL_WHEEL_HI_RES, vertical);
    if (horizontal)
        emitEvent(m_pointer, EV_REL, REL_HWHEEL_HI_RES, horizontal);
    // Legacy clicks for clients that ignore hi-res, emitted per whole notch.
    m_wheelRemainderY += vertical;
    m_wheelRemainderX += horizontal;
    if (const qint32 notches = m_wheelRemainderY / 120) {
        emitEvent(m_pointer, EV_REL, REL_WHEEL, notches);
        m_wheelRemainderY -= notches * 120;
    }
    if (const qint32 notches = m_wheelRemainderX / 120) {
        emitEvent(m_pointer, EV_REL, REL_HWHEEL, notches);
        m_wheelRemainderX -= notches * 120;
    }
    sync(m_pointer);
}

void Injector::nudge(int dx, int dy)
{
    emitEvent(m_nudge, EV_REL, REL_X, dx);
    emitEvent(m_nudge, EV_REL, REL_Y, dy);
    sync(m_nudge);
}

void Injector::releaseAll()
{
    for (quint32 code : std::as_const(m_keysDown))
        emitEvent(m_keyboard, EV_KEY, quint16(code), 0);
    if (!m_keysDown.isEmpty())
        sync(m_keyboard);
    // Held buttons sit on two devices (see button()): lift each where it went down.
    QSet<int> touched;
    for (quint32 code : std::as_const(m_buttonsDown)) {
        if (const std::optional<VirtualDevice> device = deviceForButton(code)) {
            const int fd = fdFor(*device);
            emitEvent(fd, EV_KEY, quint16(code), 0);
            touched.insert(fd);
        }
    }
    for (int fd : std::as_const(touched))
        sync(fd);
    m_keysDown.clear();
    m_buttonsDown.clear();
    m_wheelRemainderX = m_wheelRemainderY = 0;
}

} // namespace QindaBorders
