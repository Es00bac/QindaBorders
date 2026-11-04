// SPDX-License-Identifier: GPL-3.0-or-later
#include "injector.h"

#include <QLoggingCategory>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <functional>
#include <fcntl.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <unistd.h>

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

int create(const char *name, quint16 product, const std::function<bool(int)> &configure, QString *error)
{
    const int fd = ::open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        *error = QStringLiteral("Can't open /dev/uinput (%1). Your user must be in the \"input\" group.")
                     .arg(QString::fromLocal8Bit(strerror(errno)));
        return -1;
    }
    uinput_setup setup{};
    setup.id.bustype = BUS_VIRTUAL;
    setup.id.vendor = 0x1209; // pid.codes open vendor id
    setup.id.product = product;
    setup.id.version = 1;
    std::strncpy(setup.name, name, UINPUT_MAX_NAME_SIZE - 1);
    if (!configure(fd) || ioctl(fd, UI_DEV_SETUP, &setup) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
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

bool absAxis(int fd, quint16 code)
{
    uinput_abs_setup abs{};
    abs.code = code;
    abs.absinfo.minimum = 0;
    abs.absinfo.maximum = kAbsMax;
    return ioctl(fd, UI_ABS_SETUP, &abs) == 0;
}

} // namespace

Injector::~Injector()
{
    close();
}

bool Injector::open(QString *error)
{
    if (isOpen())
        return true;
    m_keyboard = create("QindaBorders keyboard", 0x0001, [](int fd) {
        bool ok = ioctl(fd, UI_SET_EVBIT, EV_KEY) == 0 && ioctl(fd, UI_SET_EVBIT, EV_SYN) == 0;
        for (int code = KEY_ESC; ok && code < BTN_MISC; ++code)
            ok = ioctl(fd, UI_SET_KEYBIT, code) == 0;
        for (int code = KEY_OK; ok && code < BTN_DPAD_UP; ++code)
            ok = ioctl(fd, UI_SET_KEYBIT, code) == 0;
        return ok;
    }, error);
    // AGENT-GUARD: no REL_X/REL_Y and no BTN_TOUCH/BTN_TOOL_* here. udev then
    // tags it ID_INPUT_MOUSE with absolute axes (like a VM tablet) and libinput
    // emits POINTER_MOTION_ABSOLUTE; adding either turns it into a relative
    // mouse or a touch device and moveTo() stops being exact.
    m_pointer = create("QindaBorders pointer", 0x0002, [](int fd) {
        bool ok = ioctl(fd, UI_SET_EVBIT, EV_KEY) == 0 && ioctl(fd, UI_SET_EVBIT, EV_ABS) == 0
            && ioctl(fd, UI_SET_EVBIT, EV_REL) == 0 && ioctl(fd, UI_SET_EVBIT, EV_SYN) == 0;
        for (int code = BTN_LEFT; ok && code <= BTN_TASK; ++code)
            ok = ioctl(fd, UI_SET_KEYBIT, code) == 0;
        for (int code : {REL_WHEEL, REL_HWHEEL, REL_WHEEL_HI_RES, REL_HWHEEL_HI_RES})
            ok = ok && ioctl(fd, UI_SET_RELBIT, code) == 0;
        return ok && absAxis(fd, ABS_X) && absAxis(fd, ABS_Y);
    }, error);
    m_nudge = create("QindaBorders nudge", 0x0003, [](int fd) {
        return ioctl(fd, UI_SET_EVBIT, EV_KEY) == 0 && ioctl(fd, UI_SET_EVBIT, EV_REL) == 0
            && ioctl(fd, UI_SET_EVBIT, EV_SYN) == 0 && ioctl(fd, UI_SET_KEYBIT, BTN_LEFT) == 0
            && ioctl(fd, UI_SET_RELBIT, REL_X) == 0 && ioctl(fd, UI_SET_RELBIT, REL_Y) == 0;
    }, error);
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

void Injector::button(quint32 code, bool pressed)
{
    if (code < BTN_LEFT || code > BTN_TASK)
        return;
    if (pressed == m_buttonsDown.contains(code))
        return;
    if (pressed)
        m_buttonsDown.insert(code);
    else
        m_buttonsDown.remove(code);
    emitEvent(m_pointer, EV_KEY, quint16(code), pressed ? 1 : 0);
    sync(m_pointer);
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
    for (quint32 code : std::as_const(m_buttonsDown))
        emitEvent(m_pointer, EV_KEY, quint16(code), 0);
    if (!m_buttonsDown.isEmpty())
        sync(m_pointer);
    m_keysDown.clear();
    m_buttonsDown.clear();
    m_wheelRemainderX = m_wheelRemainderY = 0;
}

} // namespace QindaBorders
