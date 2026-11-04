// SPDX-License-Identifier: GPL-3.0-or-later
#include "controller.h"

#include "eireceiver.h"
#include "injector.h"
#include "outputs.h"
#include "peerlink.h"
#include "portalcapture.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QNetworkInterface>

#include <cmath>

Q_LOGGING_CATEGORY(lcControl, "qindaborders.control")

namespace QindaBorders {

namespace {
constexpr int kRestartAfterCloseMs = 2000;
constexpr int kRetryAfterFailureMs = 15000;
constexpr int kMaxPending = 256;
// libei scroll deltas are logical pixels, 15 per wheel notch (KWin); evdev
// hi-res is 120 per notch.
constexpr double kHiResPerPixel = 120.0 / 15.0;

QHostAddress tailscaleAddress()
{
    const QNetworkInterface tailscale = QNetworkInterface::interfaceFromName(QStringLiteral("tailscale0"));
    for (const QNetworkAddressEntry &entry : tailscale.addressEntries()) {
        if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol)
            return entry.ip();
    }
    return {};
}
} // namespace

Controller::Controller(Config config, PeerLink *link, PortalCapture *capture, Injector *injector, Outputs *outputs,
                       QObject *parent)
    : QObject(parent)
    , m_config(std::move(config))
    , m_link(link)
    , m_capture(capture)
    , m_injector(injector)
    , m_outputs(outputs)
{
    m_restartTimer.setSingleShot(true);
    connect(&m_restartTimer, &QTimer::timeout, this, [this] {
        if (m_sharing && m_capture->phase() == PortalCapture::Phase::Idle && !m_denied) {
            m_error.clear();
            m_capture->start(m_config.peerSide);
        }
        notify();
    });

    connect(m_link, &PeerLink::connectedChanged, this, &Controller::onLinkConnected);
    connect(m_link, &PeerLink::latencyChanged, this, &Controller::notify);
    connect(m_link, &PeerLink::frameReceived, this, &Controller::onFrame);
    connect(m_link, &PeerLink::authenticationFailed, this, &Controller::setError);

    connect(m_capture, &PortalCapture::phaseChanged, this, &Controller::notify);
    connect(m_capture, &PortalCapture::activated, this, &Controller::onActivated);
    connect(m_capture, &PortalCapture::deactivated, this, &Controller::onDeactivated);
    connect(m_capture, &PortalCapture::failed, this, &Controller::onCaptureFailed);
    connect(m_capture, &PortalCapture::closed, this, [this] { m_restartTimer.start(kRestartAfterCloseMs); });

    EiReceiver *ei = m_capture->receiver();
    connect(ei, &EiReceiver::motion, this, &Controller::onMotion);
    connect(ei, &EiReceiver::button, this, [this](quint32 code, bool pressed) {
        forward([=, this] { m_link->send(MessageType::Button, encodeCode({code, pressed})); });
    });
    connect(ei, &EiReceiver::key, this, [this](quint32 code, bool pressed) {
        forward([=, this] { m_link->send(MessageType::Key, encodeCode({code, pressed})); });
    });
    connect(ei, &EiReceiver::scrollDiscrete, this, [this](qint32 dx, qint32 dy) {
        forward([=, this] { m_link->send(MessageType::Scroll, encodeScroll(dx, dy)); });
    });
    connect(ei, &EiReceiver::scrollDelta, this, [this](double dx, double dy) {
        const auto x = qint32(std::lround(dx * kHiResPerPixel)), y = qint32(std::lround(dy * kHiResPerPixel));
        forward([=, this] { m_link->send(MessageType::Scroll, encodeScroll(x, y)); });
    });

    connect(m_outputs, &Outputs::layoutChanged, this, [this] {
        m_injector->setDesktop(m_outputs->layout().bounds());
        sendScreens();
    });
}

Controller::~Controller()
{
    stopSharing();
}

void Controller::start()
{
    m_outputs->refresh();
    if (m_config.enabled)
        startSharing();
    notify();
}

QString Controller::state() const
{
    using Phase = PortalCapture::Phase;
    if (!m_config.enabled)
        return QStringLiteral("off");
    if (m_receiving)
        return QStringLiteral("receiving");
    if (m_sending)
        return QStringLiteral("sending");
    if (!m_error.isEmpty())
        return QStringLiteral("error");
    switch (m_capture->phase()) {
    case Phase::Idle:
    case Phase::Starting:
        return QStringLiteral("starting");
    case Phase::Consent:
        return QStringLiteral("consent");
    case Phase::Arming:
    case Phase::Armed:
    case Phase::Active:
        break;
    }
    if (!m_link->isConnected() || m_remote.isEmpty())
        return QStringLiteral("searching");
    return m_capture->phase() == Phase::Armed ? QStringLiteral("ready") : QStringLiteral("starting");
}

QString Controller::peerJson() const
{
    const QJsonObject peer{{QStringLiteral("name"), m_config.peerName},
                           {QStringLiteral("address"), m_config.peerAddress},
                           {QStringLiteral("side"), sideToString(m_config.peerSide)},
                           {QStringLiteral("connected"), m_link->isConnected()},
                           {QStringLiteral("latencyMs"), m_link->isConnected() ? m_link->latencyMs() : -1}};
    return QString::fromUtf8(QJsonDocument(peer).toJson(QJsonDocument::Compact));
}

void Controller::setEnabled(bool enabled)
{
    // Asking again after a refused consent dialog is the user's way to retry.
    if (enabled == m_config.enabled && !(enabled && m_denied))
        return;
    m_config.enabled = enabled;
    saveConfig(m_config);
    stopSharing();
    if (enabled)
        startSharing();
    notify();
}

bool Controller::setPeerSide(Side side)
{
    if (side != m_config.peerSide) {
        m_config.peerSide = side;
        saveConfig(m_config);
        m_capture->setSide(side);
        // Keep the peer's picture consistent: it sits on our `side`.
        m_link->send(MessageType::Arrange, encodeSide(side));
        notify();
    }
    return true;
}

bool Controller::sendToPeer()
{
    if (state() != QLatin1String("ready"))
        return false;
    // AGENT-NOTE: InputCapture has no "activate now" call, so walk the local
    // cursor over our own barrier: warp just inside the edge with the
    // absolute device, then push outward with the relative nudge device. The
    // compositor activates exactly as if the user had moved the mouse.
    const Side side = m_config.peerSide;
    const QPointF inside = m_capture->zones().entryPoint(side, 0.5, 3);
    m_injector->moveTo(inside);
    const int dx = side == Side::Right ? 8 : side == Side::Left ? -8 : 0;
    const int dy = side == Side::Bottom ? 8 : side == Side::Top ? -8 : 0;
    for (int step = 1; step <= 4; ++step)
        QTimer::singleShot(30 * step, this, [this, dx, dy] {
            if (!m_sending)
                m_injector->nudge(dx, dy);
        });
    return true;
}

void Controller::takeBack()
{
    if (m_sending)
        returnHere(currentFraction());
    else if (m_receiving)
        m_link->send(MessageType::ReleaseRequest);
}

void Controller::startSharing()
{
    m_sharing = true;
    m_denied = false;
    m_error.clear();
    QString error;
    if (!m_config.hasPeer()) {
        setError(QStringLiteral("No peer is set up yet. Run \"qindabordersd --peer NAME ADDRESS\"."));
        return;
    }
    if (!m_injector->open(&error)) {
        setError(error);
        return;
    }
    m_injector->setDesktop(m_outputs->layout().bounds());
    PeerLink::Settings link{m_config.localName, m_config.peerName, m_config.peerAddress, {}, m_config.port,
                            m_config.secret, m_config.dials()};
    if (!link.dials) {
        link.listenAddress = m_config.listenAddress.isEmpty() ? tailscaleAddress() : QHostAddress(m_config.listenAddress);
        if (link.listenAddress.isNull()) {
            setError(QStringLiteral("Tailscale isn't connected on this machine, so QindaBorders won't listen for %1.")
                         .arg(m_config.peerName));
            return;
        }
    }
    if (!m_link->start(link, &error)) {
        setError(error);
        return;
    }
    m_capture->start(m_config.peerSide);
}

void Controller::stopSharing()
{
    m_sharing = false;
    m_restartTimer.stop();
    if (m_sending)
        returnHere(currentFraction());
    stopReceiving();
    m_pending.clear();
    m_capture->stop();
    m_link->stop();
    m_injector->close();
    m_remote = Layout();
    m_error.clear();
}

void Controller::notify()
{
    const QString snapshot = state() + QLatin1Char('\n') + peerJson() + QLatin1Char('\n') + m_error
        + QLatin1Char('\n') + QString::number(m_config.enabled);
    if (snapshot != m_lastSnapshot) {
        m_lastSnapshot = snapshot;
        Q_EMIT changed();
    }
}

void Controller::setError(const QString &error)
{
    qCWarning(lcControl) << error;
    m_error = error;
    notify();
}

void Controller::onLinkConnected(bool connected)
{
    if (connected) {
        // A stale "different secret"/"wrong name" error is no longer true.
        if (m_capture->phase() != PortalCapture::Phase::Idle || m_restartTimer.isActive())
            m_error.clear();
        sendScreens();
    } else {
        if (m_sending)
            returnHere(currentFraction());
        stopReceiving();
        m_remote = Layout();
    }
    notify();
}

void Controller::onFrame(const Frame &frame)
{
    switch (frame.type) {
    case MessageType::Screens:
        if (const auto zones = decodeZones(frame.payload)) {
            m_remote = Layout(*zones);
            qCInfo(lcControl) << "peer screens" << m_remote.zones();
        }
        break;
    case MessageType::Enter:
        // AGENT-GUARD: never send and receive at once. If both cursors
        // crossed together, keep sending; the peer will get our Enter and
        // drop to receiving, and its own Enter is ignored here.
        if (const auto point = decodePoint(frame.payload); point && !m_sending) {
            m_receiving = true;
            m_injector->moveTo(*point);
        }
        break;
    case MessageType::Motion:
        if (const auto point = decodePoint(frame.payload); point && m_receiving)
            m_injector->moveTo(*point);
        break;
    case MessageType::Button:
        if (const auto c = decodeCode(frame.payload); c && m_receiving)
            m_injector->button(c->code, c->pressed);
        break;
    case MessageType::Key:
        if (const auto c = decodeCode(frame.payload); c && m_receiving)
            m_injector->key(c->code, c->pressed);
        break;
    case MessageType::Scroll:
        if (const auto s = decodeScroll(frame.payload); s && m_receiving)
            m_injector->scroll(s->first, s->second);
        break;
    case MessageType::Leave:
        stopReceiving();
        break;
    case MessageType::ReleaseRequest:
        if (m_sending)
            returnHere(currentFraction());
        break;
    case MessageType::Arrange:
        if (const auto side = decodeSide(frame.payload); side && opposite(*side) != m_config.peerSide) {
            m_config.peerSide = opposite(*side);
            saveConfig(m_config);
            m_capture->setSide(m_config.peerSide);
        }
        break;
    default:
        break;
    }
    notify();
}

void Controller::onActivated(QPointF cursor)
{
    if (!m_link->isConnected() || m_remote.isEmpty() || m_receiving) {
        // Nothing to cross into (or we are being driven): bounce straight back.
        m_pending.clear();
        m_capture->release(cursor);
        return;
    }
    const Side side = m_config.peerSide;
    const double fraction = m_capture->zones().edgeFraction(side, cursor);
    const QPointF entry = m_remote.entryPoint(opposite(side), fraction);
    m_cursor.begin(m_remote, opposite(side), entry);
    m_link->send(MessageType::Enter, encodePoint(m_cursor.position()));
    m_sending = true;
    qCInfo(lcControl) << "sending to" << m_config.peerName << "at" << entry;
    const auto pending = std::exchange(m_pending, {});
    for (const auto &send : pending)
        send();
    notify();
}

void Controller::onDeactivated()
{
    m_pending.clear();
    if (m_sending) {
        // Escape hatch, lock or zone change ended it without returnHere().
        m_sending = false;
        m_link->send(MessageType::Leave);
    }
    notify();
}

void Controller::onCaptureFailed(const QString &reason, bool denied)
{
    m_denied = denied;
    setError(reason);
    if (!denied && m_sharing)
        m_restartTimer.start(kRetryAfterFailureMs);
}

void Controller::onMotion(double dx, double dy)
{
    forward([this, dx, dy] {
        if (const auto exit = m_cursor.move(dx, dy)) {
            returnHere(*exit);
            return;
        }
        m_link->send(MessageType::Motion, encodePoint(m_cursor.position()));
    });
}

void Controller::forward(const std::function<void()> &send)
{
    if (m_sending) {
        send();
        return;
    }
    // AGENT-NOTE: EIS events reach us directly from the compositor, but
    // Activated travels compositor -> portal backend -> portal frontend, so
    // the first events of a crossing can arrive before it. Hold them (bounded)
    // only while a capture is armed; they replay in onActivated.
    if (m_capture->phase() == PortalCapture::Phase::Armed && m_pending.size() < kMaxPending)
        m_pending.append(send);
}

void Controller::returnHere(double fraction)
{
    if (!m_sending)
        return;
    m_sending = false;
    m_pending.clear();
    m_link->send(MessageType::Leave);
    m_capture->release(m_capture->zones().entryPoint(m_config.peerSide, fraction));
    qCInfo(lcControl) << "control returned";
    notify();
}

void Controller::stopReceiving()
{
    if (m_receiving) {
        m_injector->releaseAll();
        m_receiving = false;
    }
}

void Controller::sendScreens()
{
    if (m_link->isConnected() && !m_outputs->layout().isEmpty())
        m_link->send(MessageType::Screens, encodeZones(m_outputs->layout().zones()));
}

double Controller::currentFraction() const
{
    return m_remote.isEmpty() ? 0.5 : m_remote.edgeFraction(opposite(m_config.peerSide), m_cursor.position());
}

} // namespace QindaBorders
