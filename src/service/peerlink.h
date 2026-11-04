// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "protocol.h"

#include <QHostAddress>
#include <QObject>
#include <QPointer>
#include <QTimer>

class QTcpServer;
class QTcpSocket;

namespace QindaBorders {

// One authenticated TCP connection to the single configured peer.
//
// The dialer reconnects every few seconds; the listener accepts any socket
// but trusts it only after the mutual HMAC handshake proves the same secret
// (protocol.h authProof). Until then no frame other than Hello/Auth is read.
//
// AGENT-NOTE: confidentiality comes from the network: by default the
// listener binds only to the Tailscale address (WireGuard-encrypted between
// the two machines). The HMAC handshake is what stops anyone else on that
// network from typing into this machine. See docs/design.md "Security".
//
// Threading: GUI/main thread only. Lifetime: owns its server and sockets.
class PeerLink : public QObject
{
    Q_OBJECT

public:
    struct Settings {
        QString localName;
        QString peerName;
        QString peerAddress;
        QHostAddress listenAddress;
        quint16 port = 0;
        QByteArray secret;
        bool dials = false;
    };

    explicit PeerLink(QObject *parent = nullptr);
    ~PeerLink() override;

    // Starts listening or dialing; returns false with a plain-English error.
    bool start(const Settings &settings, QString *error);
    void stop();

    bool isConnected() const { return m_authenticated; }
    int latencyMs() const { return m_latencyMs; }
    quint16 listeningPort() const;

    // Dropped silently while not connected.
    void send(MessageType type, const QByteArray &payload = {});

Q_SIGNALS:
    void connectedChanged(bool connected);
    void latencyChanged(int ms);
    void frameReceived(const QindaBorders::Frame &frame);
    // A peer presented the wrong secret (or none): worth telling the user.
    void authenticationFailed(const QString &reason);

private:
    void dial();
    void adopt(QTcpSocket *socket);
    void readSocket();
    void handleHandshake(const Frame &frame);
    void drop(const QString &reason);
    void ping();

    Settings m_settings;
    QTcpServer *m_server = nullptr;
    QPointer<QTcpSocket> m_socket;
    FrameReader m_reader;
    Hello m_ownHello;
    std::optional<Hello> m_peerHello;
    bool m_proofSent = false;
    bool m_authenticated = false;
    int m_latencyMs = -1;
    qint64 m_lastHeard = 0;
    QTimer m_dialTimer;
    QTimer m_pingTimer;
    QTimer m_handshakeTimer;
};

} // namespace QindaBorders
