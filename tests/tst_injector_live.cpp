// SPDX-License-Identifier: GPL-3.0-or-later
//
// The real Injector on the real /dev/uinput, judged by the real kernel.
// tst_devicecaps checks the capability tables against a copy of the joydev
// rule; this checks what the running kernel actually does with them.
//
// Opt-in: QINDABORDERS_LIVE_UINPUT=1. It adds three short-lived input devices
// to the machine it runs on. They are named "QindaBorders livecheck ...", so a
// running qindabordersd (whose devices are "QindaBorders keyboard|pointer|
// nudge") is never touched. SKIPs without the variable, without write access
// to /dev/uinput (the "input" group), or when the joydev driver is not loaded.
#include "injector.h"

#include <QDir>
#include <QFile>
#include <QTest>

#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>

using namespace QindaBorders;

namespace {

const QByteArray kPrefix = QByteArrayLiteral("QindaBorders livecheck");

QString readText(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromLocal8Bit(file.readAll()).trimmed() : QString();
}

// sysfs directory of the input device with exactly this name, or "".
QString inputDirNamed(const QByteArray &name)
{
    const QDir root(QStringLiteral("/sys/devices/virtual/input"));
    const QStringList entries = root.entryList({QStringLiteral("input*")}, QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &entry : entries) {
        if (readText(root.filePath(entry) + QStringLiteral("/name")).toLocal8Bit() == name)
            return root.filePath(entry);
    }
    return {};
}

// The handler nodes the kernel attached to an input device: event*, mouse*, js*.
QStringList handlers(const QString &inputDir, const QString &pattern)
{
    return QDir(inputDir).entryList({pattern}, QDir::Dirs | QDir::NoDotAndDotDot);
}

// An exclusively grabbed evdev node. While the grab is held the kernel gives
// this device's events to nobody else (not the compositor, not mousedev), so
// the test can press and move on its own device without touching the real
// desktop. Closing the file releases the grab.
class GrabbedDevice
{
public:
    explicit GrabbedDevice(const QString &eventName)
    {
        const QByteArray path = "/dev/input/" + eventName.toLocal8Bit();
        // udev hands the new node to the "input" group a moment after the
        // kernel creates it, so the first opens can fail with EACCES.
        for (int attempt = 0; attempt < 100 && m_fd < 0; ++attempt) {
            m_fd = ::open(path.constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (m_fd < 0)
                QTest::qWait(50);
        }
        if (m_fd >= 0 && ioctl(m_fd, EVIOCGRAB, 1) != 0) {
            ::close(m_fd);
            m_fd = -1;
        }
    }
    ~GrabbedDevice()
    {
        if (m_fd >= 0)
            ::close(m_fd);
    }
    GrabbedDevice(const GrabbedDevice &) = delete;
    GrabbedDevice &operator=(const GrabbedDevice &) = delete;

    bool grabbed() const { return m_fd >= 0; }

    // Everything delivered since the last call as "type:code:value", EV_SYN
    // left out, sorted (a QSet of held buttons has no stable release order).
    QStringList take() const
    {
        QStringList events;
        input_event buffer[64];
        for (;;) {
            const ssize_t bytes = ::read(m_fd, buffer, sizeof buffer);
            if (bytes <= 0)
                break;
            for (size_t i = 0; i < size_t(bytes) / sizeof(input_event); ++i) {
                if (buffer[i].type != EV_SYN)
                    events << QStringLiteral("%1:%2:%3").arg(buffer[i].type).arg(buffer[i].code).arg(buffer[i].value);
            }
        }
        events.sort();
        return events;
    }

private:
    int m_fd = -1;
};

QString ev(int type, int code, int value)
{
    return QStringLiteral("%1:%2:%3").arg(type).arg(code).arg(value);
}

QStringList sorted(QStringList list)
{
    list.sort();
    return list;
}

} // namespace

class TestInjectorLive : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        if (qEnvironmentVariableIntValue("QINDABORDERS_LIVE_UINPUT") != 1)
            QSKIP("Live check adds input devices for about a second; set QINDABORDERS_LIVE_UINPUT=1 to run it.");
        if (::access("/dev/uinput", W_OK) != 0)
            QSKIP("/dev/uinput is not writable here (the user must be in the \"input\" group).");
        QFile list(QStringLiteral("/proc/bus/input/handlers"));
        // Lines look like "N: Number=6 Name=joydev Minor=0".
        if (!list.open(QIODevice::ReadOnly) || !list.readAll().contains(" Name=joydev"))
            QSKIP("The joydev driver is not loaded here, so a missing js* node would prove nothing.");
    }

    // The bug: joydev gave the absolute pointer /dev/input/js2, and older
    // games that read js* picked it instead of the real controller.
    void noDeviceGetsAJoystickNode()
    {
        Injector injector(kPrefix);
        QString error;
        QVERIFY2(injector.open(&error), qPrintable(error));
        for (const char *role : {"keyboard", "pointer", "nudge"}) {
            const QByteArray name = kPrefix + ' ' + role;
            const QString dir = inputDirNamed(name);
            QVERIFY2(!dir.isEmpty(), qPrintable(QString::fromLatin1(name) + " was not created"));
            QVERIFY2(!handlers(dir, QStringLiteral("event*")).isEmpty(), role);
            const QStringList joystick = handlers(dir, QStringLiteral("js*"));
            QVERIFY2(joystick.isEmpty(),
                     qPrintable(QString::fromLatin1(name) + " got a joystick node: " + joystick.join(QLatin1Char(' '))));
        }
        injector.close();
        QTRY_VERIFY(inputDirNamed(kPrefix + " pointer").isEmpty());
    }

    // The fix moved BTN_SIDE..BTN_TASK to the nudge device: prove every event
    // still comes out of the device that declares it, as the kernel delivers it.
    void eventsComeOutOfTheDeviceThatDeclaresThem()
    {
        Injector injector(kPrefix);
        QString error;
        QVERIFY2(injector.open(&error), qPrintable(error));
        const QStringList pointerNodes = handlers(inputDirNamed(kPrefix + " pointer"), QStringLiteral("event*"));
        const QStringList nudgeNodes = handlers(inputDirNamed(kPrefix + " nudge"), QStringLiteral("event*"));
        QVERIFY(!pointerNodes.isEmpty() && !nudgeNodes.isEmpty());
        GrabbedDevice pointer(pointerNodes.first());
        GrabbedDevice nudge(nudgeNodes.first());
        // AGENT-GUARD: press nothing unless BOTH nodes are grabbed. An
        // ungrabbed press would be a real click on the user's real desktop.
        if (!pointer.grabbed() || !nudge.grabbed())
            QSKIP("Could not open and grab the new event nodes, so nothing is pressed.");

        injector.setDesktop(QRect(0, 0, 1920, 1080));
        injector.moveTo(QPointF(960, 540)); // half of the 0..65535 range on both axes
        injector.scroll(0, 120);            // one notch down: wheel events are negative
        injector.nudge(3, -2);
        for (int code : {BTN_LEFT, BTN_RIGHT, BTN_MIDDLE, BTN_SIDE, BTN_EXTRA, BTN_FORWARD, BTN_BACK, BTN_TASK})
            injector.button(code, true);
        injector.button(BTN_RIGHT, false);
        injector.button(BTN_BACK, false);
        injector.releaseAll(); // lifts the rest, each on the device it went down on
        injector.button(BTN_JOYSTICK, true); // not a mouse button: goes nowhere
        injector.button(BTN_TOUCH, true);

        QCOMPARE(pointer.take(),
                 sorted({ev(EV_ABS, ABS_X, 32768), ev(EV_ABS, ABS_Y, 32768), ev(EV_REL, REL_WHEEL_HI_RES, -120),
                         ev(EV_REL, REL_WHEEL, -1), ev(EV_KEY, BTN_LEFT, 1), ev(EV_KEY, BTN_RIGHT, 1),
                         ev(EV_KEY, BTN_MIDDLE, 1), ev(EV_KEY, BTN_RIGHT, 0), ev(EV_KEY, BTN_LEFT, 0),
                         ev(EV_KEY, BTN_MIDDLE, 0)}));
        QCOMPARE(nudge.take(),
                 sorted({ev(EV_REL, REL_X, 3), ev(EV_REL, REL_Y, -2), ev(EV_KEY, BTN_SIDE, 1), ev(EV_KEY, BTN_EXTRA, 1),
                         ev(EV_KEY, BTN_FORWARD, 1), ev(EV_KEY, BTN_BACK, 1), ev(EV_KEY, BTN_TASK, 1),
                         ev(EV_KEY, BTN_BACK, 0), ev(EV_KEY, BTN_SIDE, 0), ev(EV_KEY, BTN_EXTRA, 0),
                         ev(EV_KEY, BTN_FORWARD, 0), ev(EV_KEY, BTN_TASK, 0)}));
    }
};

QTEST_GUILESS_MAIN(TestInjectorLive)
#include "tst_injector_live.moc"
