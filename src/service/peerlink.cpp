// SPDX-License-Identifier: GPL-3.0-or-later
#include "peerlink.h"

#include <QDateTime>
#include <QLoggingCategory>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>

Q_LOGGING_CATEGORY(lcLink, "qindaborders.link")

namespace QindaBorders {

namespace {
constexpr int kDialIntervalMs = 3000;
constexpr int kPingIntervalMs = 2000;
constexpr int kSilenceLimitMs = 7000;
constexpr int kHandshakeLimitMs = 5000;

qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }
}

PeerLink::PeerLink(QObject *parent)
    : QObject(parent)
{
    m_dialTimer.setInterval(kDialIntervalMs);
    m_dialTimer.setSingleShot(true);
    connect(&m_dialTimer, &QTimer::timeout, this, &PeerLink::dial);
    m_pingTimer.setInterval(kPingIntervalMs);
    connect(&m_pingTimer, &QTimer::timeout, this, &PeerLink::ping);
    m_handshakeTimer.setSingleShot(true);
    m_handshakeTimer.setInterval(kHandshakeLimitMs);
    connect(&m_handshakeTimer, &QTimer::timeout, this, [this] { drop(QStringLiteral("handshake timed out")); });
}

PeerLink::~PeerLink()
{
    stop();
}

bool PeerLink::start(const Settings &settings, QString *error)
{
    stop();
    m_settings = settings;
    if (settings.secret.size() != 32) {
        *error = QStringLiteral("There is no shared secret yet. Run \"qindabordersd --new-secret\" on one machine "
                                "and copy it to the other with \"qindabordersd --set-secret\".");
        return false;
    }
    if (settings.dials) {
        dial();
        return true;
    }
    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection, this, [this] {
        while (QTcpSocket *socket = m_server->nextPendingConnection()) {
            adopt(socket);
        }
    });
    if (!m_server->listen(settings.listenAddress, settings.port)) {
        *error = QStringLiteral("Can't listen on %1 port %2: %3")
                     .arg(settings.listenAddress.toString())
                     .arg(settings.port)
                     .arg(m_server->errorString());
        delete m_server;
        m_server = nullptr;
        return false;
    }
    qCInfo(lcLink) << "listening on" << settings.listenAddress << m_server->serverPort();
    return true;
}

void PeerLink::stop()
{
    m_dialTimer.stop();
    if (m_socket)
        drop(QStringLiteral("stopped"));
    if (m_server) {
        m_server->close();
        delete m_server;
        m_server = nullptr;
    }
    m_settings.dials = false;
}

quint16 PeerLink::listeningPort() const
{
    return m_server ? m_server->serverPort() : 0;
}

void PeerLink::send(MessageType type, const QByteArray &payload)
{
    if (m_authenticated && m_socket)
        m_socket->write(encodeFrame(type, payload));
}

void PeerLink::dial()
{
    if (!m_settings.dials || m_socket)
        return;
    auto *socket = new QTcpSocket(this);
    connect(socket, &QTcpSocket::connected, this, [this, socket] { adopt(socket); });
    connect(socket, &QTcpSocket::errorOccurred, this, [this, socket] {
        if (socket != m_socket) {
            qCDebug(lcLink) << "dial failed:" << socket->errorString();
            socket->deleteLater();
            if (!m_socket)
                m_dialTimer.start();
        }
    });
    socket->connectToHost(m_settings.peerAddress, m_settings.port);
}

void PeerLink::adopt(QTcpSocket *socket)
{
    // AGENT-GUARD: one socket at a time. While a link is authenticated or
    // mid-handshake, newcomers are refused, so an unauthenticated stranger can
    // never knock the real peer off. A peer that rebooted gets back in once the
    // silence check (kSilenceLimitMs) drops the stale link; it redials every
    // kDialIntervalMs.
    if (m_socket) {
        qCInfo(lcLink) << "refusing extra connection from" << socket->peerAddress();
        socket->abort();
        socket->deleteLater();
        return;
    }
    socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    socket->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
    m_socket = socket;
    m_reader = FrameReader();
    m_peerHello.reset();
    m_proofSent = false;
    m_authenticated = false;
    m_lastHeard = nowMs();
    QByteArray nonce(kNonceBytes, Qt::Uninitialized);
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(nonce.data()), kNonceBytes / 4);
    m_ownHello = Hello{kProtocolVersion, m_settings.localName, nonce};
    connect(socket, &QTcpSocket::readyRead, this, &PeerLink::readSocket);
    connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
        if (socket == m_socket)
            drop(QStringLiteral("peer closed the connection"));
    });
    socket->write(encodeFrame(MessageType::Hello, encodeHello(m_ownHello)));
    m_handshakeTimer.start();
    readSocket();
}

void PeerLink::readSocket()
{
    if (!m_socket)
        return;
    m_reader.append(m_socket->readAll());
    while (m_socket) {
        const auto frame = m_reader.next();
        if (!frame)
            break;
        m_lastHeard = nowMs();
        if (!m_authenticated) {
            handleHandshake(*frame);
            continue;
        }
        switch (frame->type) {
        case MessageType::Ping:
            send(MessageType::Pong, frame->payload);
            break;
        case MessageType::Pong:
            if (const auto stamp = decodeStamp(frame->payload)) {
                const int latency = int(qBound<qint64>(0LL, nowMs() - qint64(*stamp), 60000LL));
                if (latency != m_latencyMs) {
                    m_latencyMs = latency;
                    Q_EMIT latencyChanged(latency);
                }
            }
            break;
        case MessageType::Hello:
        case MessageType::Auth:
            drop(QStringLiteral("unexpected handshake message"));
            break;
        default:
            Q_EMIT frameReceived(*frame);
            break;
        }
    }
    if (m_reader.failed())
        drop(QStringLiteral("malformed data"));
}

void PeerLink::handleHandshake(const Frame &frame)
{
    const bool dialer = m_settings.dials;
    if (frame.type == MessageType::Hello && !m_peerHello) {
        const auto hello = decodeHello(frame.payload);
        if (!hello || hello->version != kProtocolVersion) {
            drop(QStringLiteral("incompatible QindaBorders version"));
            return;
        }
        if (hello->name != m_settings.peerName) {
            const QString reason = QStringLiteral("a machine calling itself \"%1\" tried to connect, "
                                                  "but the peer is \"%2\"").arg(hello->name, m_settings.peerName);
            drop(reason);
            Q_EMIT authenticationFailed(reason);
            return;
        }
        m_peerHello = *hello;
        const Hello &d = dialer ? m_ownHello : *m_peerHello;
        const Hello &l = dialer ? *m_peerHello : m_ownHello;
        m_socket->write(encodeFrame(MessageType::Auth, encodeMac(authProof(m_settings.secret, dialer, d, l))));
        m_proofSent = true;
        return;
    }
    if (frame.type == MessageType::Auth && m_peerHello && m_proofSent) {
        const auto mac = decodeMac(frame.payload);
        const Hello &d = dialer ? m_ownHello : *m_peerHello;
        const Hello &l = dialer ? *m_peerHello : m_ownHello;
        if (!mac || !constantTimeEqual(*mac, authProof(m_settings.secret, !dialer, d, l))) {
            const QString reason = QStringLiteral("%1 has a different shared secret").arg(m_settings.peerName);
            drop(reason);
            Q_EMIT authenticationFailed(reason);
            return;
        }
        m_handshakeTimer.stop();
        m_authenticated = true;
        m_latencyMs = -1;
        m_pingTimer.start();
        qCInfo(lcLink) << "connected to" << m_settings.peerName;
        Q_EMIT connectedChanged(true);
        ping();
        return;
    }
    drop(QStringLiteral("unexpected message before authentication"));
}

void PeerLink::drop(const QString &reason)
{
    QTcpSocket *socket = m_socket;
    if (!socket)
        return;
    qCInfo(lcLink) << "dropping connection:" << reason;
    const bool wasAuthenticated = m_authenticated;
    m_socket = nullptr;
    m_authenticated = false;
    m_peerHello.reset();
    m_handshakeTimer.stop();
    m_pingTimer.stop();
    socket->disconnect(this);
    socket->abort();
    socket->deleteLater();
    if (wasAuthenticated)
        Q_EMIT connectedChanged(false);
    if (m_settings.dials)
        m_dialTimer.start();
}

void PeerLink::ping()
{
    if (!m_authenticated)
        return;
    if (nowMs() - m_lastHeard > kSilenceLimitMs) {
        drop(QStringLiteral("peer stopped answering"));
        return;
    }
    send(MessageType::Ping, encodeStamp(quint64(nowMs())));
}

} // namespace QindaBorders
