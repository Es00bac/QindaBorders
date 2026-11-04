// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>

class QSocketNotifier;
struct ei;

namespace QindaBorders {

// libei receiver context on the fd from InputCapture.ConnectToEIS. While the
// compositor's capture is activated, every local keyboard/pointer event is
// delivered here instead of to local windows.
//
// AGENT-CONTRACT: values follow qindaqt-kwin src/plugins/eis/
// eisinputcapturefilter.cpp: motion is the *accelerated* logical-pixel delta,
// buttons/keys are evdev codes, scroll is v120 discrete or logical-pixel
// delta (15 per wheel notch).
//
// Threading: main thread. Lifetime: owns the ei context and the fd.
class EiReceiver : public QObject
{
    Q_OBJECT

public:
    explicit EiReceiver(QObject *parent = nullptr);
    ~EiReceiver() override;

    // Takes ownership of `fd`. Returns false (and closes it) on failure.
    bool start(int fd);
    void stop();
    bool isRunning() const { return m_ei != nullptr; }

Q_SIGNALS:
    void motion(double dx, double dy);
    void button(quint32 code, bool pressed);
    void scrollDiscrete(qint32 dx120, qint32 dy120);
    void scrollDelta(double dx, double dy);
    void key(quint32 code, bool pressed);
    void disconnected();

private:
    void dispatch();

    ei *m_ei = nullptr;
    QSocketNotifier *m_notifier = nullptr;
};

} // namespace QindaBorders
