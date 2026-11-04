// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "config.h"
#include "geometry.h"
#include "protocol.h"

#include <QObject>
#include <QTimer>
#include <functional>

namespace QindaBorders {

class Injector;
class Outputs;
class PeerLink;
class PortalCapture;

// The one state machine. It owns no platform code itself: it wires the
// capture (this keyboard/mouse leaving), the injector (the peer's arriving),
// the link and the output layout, and publishes the Borders1 state.
//
// Both machines run the same controller; each can be the sender (its capture
// is activated and it drives the peer's RemoteCursor) or the receiver (it
// replays the peer's frames through the injector), never both at once.
//
// Threading: main thread. Lifetime: borrows every collaborator; they must
// outlive it (main.cpp constructs them first).
class Controller : public QObject
{
    Q_OBJECT

public:
    Controller(Config config, PeerLink *link, PortalCapture *capture, Injector *injector, Outputs *outputs,
               QObject *parent = nullptr);
    ~Controller() override;

    void start();

    // AGENT-CONTRACT: docs/borders1.md — these feed BordersBus 1:1.
    bool enabled() const { return m_config.enabled; }
    QString state() const;
    QString localName() const { return m_config.localName; }
    QString peerJson() const;
    QString lastError() const { return m_error; }

    void setEnabled(bool enabled);
    bool setPeerSide(Side side);
    bool sendToPeer();
    void takeBack();

Q_SIGNALS:
    void changed();

private:
    void startSharing();
    void stopSharing();
    void notify();
    void setError(const QString &error);

    void onLinkConnected(bool connected);
    void onFrame(const Frame &frame);
    void onActivated(QPointF cursor);
    void onDeactivated();
    void onCaptureFailed(const QString &reason, bool denied);
    void onMotion(double dx, double dy);
    // Sends while sending; queues during the Activated race (see .cpp).
    void forward(const std::function<void()> &send);
    void returnHere(double fraction);
    void stopReceiving();
    void sendScreens();
    double currentFraction() const;

    Config m_config;
    PeerLink *m_link;
    PortalCapture *m_capture;
    Injector *m_injector;
    Outputs *m_outputs;

    bool m_sharing = false;
    bool m_sending = false;
    bool m_receiving = false;
    bool m_denied = false;
    Layout m_remote;
    RemoteCursor m_cursor;
    QList<std::function<void()>> m_pending;
    QString m_error;
    QString m_lastSnapshot;
    QTimer m_restartTimer;
};

} // namespace QindaBorders
