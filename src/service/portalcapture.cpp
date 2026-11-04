// SPDX-License-Identifier: GPL-3.0-or-later
#include "portalcapture.h"

#include "eireceiver.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusUnixFileDescriptor>
#include <QLoggingCategory>
#include <QPointer>
#include <QTimer>

#include <unistd.h>

Q_LOGGING_CATEGORY(lcPortal, "qindaborders.portal")

namespace QindaBorders {

namespace {

const QString kService = QStringLiteral("org.freedesktop.portal.Desktop");
const QString kPath = QStringLiteral("/org/freedesktop/portal/desktop");
const QString kInterface = QStringLiteral("org.freedesktop.portal.InputCapture");
// AGENT-CONTRACT: the app id the consent dialog shows; matches the desktop
// file id the package installs (data/org.qindaqt.Borders.desktop).
const QString kAppId = QStringLiteral("org.qindaqt.Borders");
constexpr uint kKeyboard = 1, kPointer = 2;

QDBusConnection bus() { return QDBusConnection::sessionBus(); }

QString objectPathOf(const QVariant &value)
{
    if (value.canConvert<QDBusObjectPath>())
        return value.value<QDBusObjectPath>().path();
    return value.toString();
}

Layout parseZones(const QVariant &value)
{
    QList<QRect> zones;
    const auto argument = value.value<QDBusArgument>();
    argument.beginArray();
    while (!argument.atEnd()) {
        uint width = 0, height = 0;
        int x = 0, y = 0;
        argument.beginStructure();
        argument >> width >> height >> x >> y;
        argument.endStructure();
        zones.append(QRect(x, y, int(width), int(height)));
    }
    argument.endArray();
    return Layout(zones);
}

} // namespace

// The barrier `position` is a D-Bus (iiii): x1, y1, x2, y2.
struct BarrierPosition {
    int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
};

QDBusArgument &operator<<(QDBusArgument &argument, const BarrierPosition &p)
{
    argument.beginStructure();
    argument << p.x1 << p.y1 << p.x2 << p.y2;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, BarrierPosition &p)
{
    argument.beginStructure();
    argument >> p.x1 >> p.y1 >> p.x2 >> p.y2;
    argument.endStructure();
    return argument;
}

} // namespace QindaBorders

Q_DECLARE_METATYPE(QindaBorders::BarrierPosition)

namespace QindaBorders {

// Receives one Request.Response; QtDBus needs a real slot for that.
class PortalResponse : public QObject
{
    Q_OBJECT
public:
    PortalResponse(std::function<void(uint, const QVariantMap &)> handler, QObject *parent)
        : QObject(parent), m_handler(std::move(handler)) {}
public Q_SLOTS:
    void onResponse(uint response, const QVariantMap &results)
    {
        auto handler = std::move(m_handler);
        deleteLater();
        if (handler)
            handler(response, results);
    }
private:
    std::function<void(uint, const QVariantMap &)> m_handler;
};

PortalCapture::PortalCapture(QObject *parent)
    : QObject(parent)
    , m_receiver(new EiReceiver(this))
{
    qDBusRegisterMetaType<QList<QVariantMap>>();
    qDBusRegisterMetaType<BarrierPosition>();
    for (const char *name : {"Activated", "Deactivated", "Disabled", "ZonesChanged"}) {
        const QByteArray slot = QByteArray("1on") + name + "(QDBusObjectPath,QVariantMap)";
        bus().connect(kService, kPath, kInterface, QString::fromLatin1(name), this, slot.constData());
    }
    connect(m_receiver, &EiReceiver::disconnected, this, [this] {
        if (m_phase != Phase::Idle)
            fail(QStringLiteral("The desktop stopped sending input."));
    });
    // AGENT-NOTE: Registry.Register names a host (non-Flatpak) app for the
    // consent dialog. It must precede other portal calls on this connection;
    // older portals lack it, so failure is ignored.
    QDBusMessage reg = QDBusMessage::createMethodCall(kService, kPath, QStringLiteral("org.freedesktop.host.portal.Registry"),
                                                      QStringLiteral("Register"));
    reg << kAppId << QVariantMap{};
    bus().call(reg, QDBus::Block, 2000);
}

PortalCapture::~PortalCapture()
{
    stop();
}

void PortalCapture::start(Side side)
{
    if (m_phase != Phase::Idle)
        return;
    m_side = side;
    ++m_generation;
    setPhase(Phase::Starting);
    createSession();
}

void PortalCapture::stop()
{
    ++m_generation;
    m_receiver->stop();
    if (!m_session.isEmpty()) {
        bus().call(QDBusMessage::createMethodCall(kService, m_session, QStringLiteral("org.freedesktop.portal.Session"),
                                                  QStringLiteral("Close")), QDBus::NoBlock);
    }
    forgetSession();
    setPhase(Phase::Idle);
}

void PortalCapture::setSide(Side side)
{
    if (side == m_side)
        return;
    m_side = side;
    if (m_phase == Phase::Armed || m_phase == Phase::Arming)
        setBarriers();
}

void PortalCapture::release(QPointF cursor)
{
    if (m_phase != Phase::Active)
        return;
    callDirect(QStringLiteral("Release"), {{QStringLiteral("activation_id"), m_activationId},
                                          {QStringLiteral("cursor_position"), QVariant::fromValue(cursor)}});
    // AGENT-GUARD: our own Release ends the activation *now*. The QindaQt
    // backend does not reliably send Deactivated for a client Release (seen
    // live 2026-11-03: Release of activation 3, no Deactivated, then
    // Activated 4). Waiting for it left us "Active", so the next crossing was
    // ignored while the compositor kept the user's input captured.
    setPhase(Phase::Armed);
}

void PortalCapture::request(const QString &method, QVariantList arguments, ResponseHandler handler)
{
    const QString token = QStringLiteral("qindaborders%1").arg(++m_tokenCounter);
    QString sender = bus().baseService().mid(1);
    sender.replace(QLatin1Char('.'), QLatin1Char('_'));
    const QString requestPath = kPath + QStringLiteral("/request/") + sender + QLatin1Char('/') + token;

    // The options dict is the last a{sv} argument for every method used here
    // except SetPointerBarriers, where it is the second.
    const int optionsIndex = method == QLatin1String("SetPointerBarriers") ? 1 : int(arguments.size()) - 1;
    QVariantMap options = arguments[optionsIndex].toMap();
    options.insert(QStringLiteral("handle_token"), token);
    arguments[optionsIndex] = options;

    const quint64 generation = m_generation;
    auto *response = new PortalResponse([this, generation, handler](uint code, const QVariantMap &results) {
        if (generation == m_generation)
            handler(code, results);
    }, this);
    // AGENT-GUARD: subscribe before calling, or a fast Response is lost.
    bus().connect(kService, requestPath, QStringLiteral("org.freedesktop.portal.Request"), QStringLiteral("Response"),
                  response, SLOT(onResponse(uint, QVariantMap)));

    QDBusMessage call = QDBusMessage::createMethodCall(kService, kPath, kInterface, method);
    call.setArguments(arguments);
    auto *watcher = new QDBusPendingCallWatcher(bus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, response, method, generation] {
        watcher->deleteLater();
        if (watcher->isError()) {
            response->deleteLater();
            if (generation == m_generation)
                fail(QStringLiteral("The desktop's input-capture service failed (%1: %2).")
                         .arg(method, watcher->error().message()));
        }
    });
}

void PortalCapture::createSession()
{
    setPhase(Phase::Consent);
    const QVariantMap options{{QStringLiteral("session_handle_token"), QStringLiteral("qindaborders")},
                              {QStringLiteral("capabilities"), kKeyboard | kPointer}};
    request(QStringLiteral("CreateSession"), {QString(), options}, [this](uint code, const QVariantMap &results) {
        if (code == 1) {
            fail(QStringLiteral("You didn't allow QindaBorders to share this keyboard and mouse."), true);
            return;
        }
        if (code != 0) {
            fail(QStringLiteral("The desktop refused to share the keyboard and mouse."));
            return;
        }
        m_session = objectPathOf(results.value(QStringLiteral("session_handle")));
        if (m_session.isEmpty()) {
            fail(QStringLiteral("The desktop returned no input-capture session."));
            return;
        }
        bus().connect(kService, m_session, QStringLiteral("org.freedesktop.portal.Session"), QStringLiteral("Closed"),
                      this, SLOT(onSessionClosed(QVariantMap)));
        setPhase(Phase::Arming);
        connectEis();
    });
}

void PortalCapture::connectEis()
{
    QDBusMessage call = QDBusMessage::createMethodCall(kService, kPath, kInterface, QStringLiteral("ConnectToEIS"));
    call << QVariant::fromValue(QDBusObjectPath(m_session)) << QVariantMap{};
    const quint64 generation = m_generation;
    auto *watcher = new QDBusPendingCallWatcher(bus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, generation] {
        watcher->deleteLater();
        if (generation != m_generation)
            return;
        const QDBusPendingReply<QDBusUnixFileDescriptor> reply = *watcher;
        if (reply.isError() || !reply.value().isValid()) {
            fail(QStringLiteral("The desktop wouldn't connect the input stream (%1).").arg(reply.error().message()));
            return;
        }
        // QDBusUnixFileDescriptor closes its fd on destruction; EiReceiver
        // owns a duplicate.
        if (!m_receiver->start(::dup(reply.value().fileDescriptor()))) {
            fail(QStringLiteral("Couldn't open the input stream from the desktop."));
            return;
        }
        getZones();
    });
}

void PortalCapture::getZones()
{
    request(QStringLiteral("GetZones"), {QVariant::fromValue(QDBusObjectPath(m_session)), QVariantMap{}},
            [this](uint code, const QVariantMap &results) {
        if (code != 0) {
            fail(QStringLiteral("The desktop didn't report its screens."));
            return;
        }
        m_zones = parseZones(results.value(QStringLiteral("zones")));
        m_zoneSet = results.value(QStringLiteral("zone_set")).toUInt();
        qCInfo(lcPortal) << "zones" << m_zones.zones() << "set" << m_zoneSet;
        setBarriers();
    });
}

void PortalCapture::setBarriers()
{
    const QList<QLine> lines = m_zones.edgeBarriers(m_side);
    QList<QVariantMap> barriers;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const QLine &l = lines.at(i);
        const BarrierPosition position{l.x1(), l.y1(), l.x2(), l.y2()};
        barriers.append({{QStringLiteral("barrier_id"), uint(i + 1)}, {QStringLiteral("position"), QVariant::fromValue(position)}});
    }
    setPhase(Phase::Arming);
    request(QStringLiteral("SetPointerBarriers"),
            {QVariant::fromValue(QDBusObjectPath(m_session)), QVariantMap{}, QVariant::fromValue(barriers), m_zoneSet},
            [this, count = barriers.size()](uint code, const QVariantMap &results) {
        const QList<uint> failedIds = qdbus_cast<QList<uint>>(results.value(QStringLiteral("failed_barriers")));
        if (code != 0 || count == 0 || failedIds.size() >= count) {
            fail(QStringLiteral("There is no free screen edge on the %1 to cross over from.").arg(sideToString(m_side)));
            return;
        }
        callDirect(QStringLiteral("Enable"), {});
        setPhase(Phase::Armed);
    });
}

void PortalCapture::callDirect(const QString &method, const QVariantMap &options)
{
    if (m_session.isEmpty())
        return;
    QDBusMessage call = QDBusMessage::createMethodCall(kService, kPath, kInterface, method);
    call << QVariant::fromValue(QDBusObjectPath(m_session)) << options;
    auto *watcher = new QDBusPendingCallWatcher(bus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [watcher, method] {
        watcher->deleteLater();
        if (watcher->isError())
            qCWarning(lcPortal) << method << "failed:" << watcher->error().message();
    });
}

void PortalCapture::onActivated(const QDBusObjectPath &session, const QVariantMap &options)
{
    if (session.path() != m_session || (m_phase != Phase::Armed && m_phase != Phase::Active))
        return;
    const uint id = options.value(QStringLiteral("activation_id")).toUInt();
    if (m_phase == Phase::Active && id == m_activationId)
        return;
    m_activationId = id;
    const QPointF cursor = qdbus_cast<QPointF>(options.value(QStringLiteral("cursor_position")));
    setPhase(Phase::Active);
    Q_EMIT activated(cursor);
}

void PortalCapture::onDeactivated(const QDBusObjectPath &session, const QVariantMap &options)
{
    // A late Deactivated for an activation we already released is ignored.
    const uint id = options.value(QStringLiteral("activation_id"), m_activationId).toUInt();
    if (session.path() != m_session || m_phase != Phase::Active || id != m_activationId)
        return;
    setPhase(Phase::Armed);
    Q_EMIT deactivated();
}

void PortalCapture::onDisabled(const QDBusObjectPath &session, const QVariantMap &)
{
    if (session.path() != m_session)
        return;
    const bool wasActive = m_phase == Phase::Active;
    // Barriers survive a disable; arm again once the compositor settles.
    setPhase(Phase::Arming);
    if (wasActive)
        Q_EMIT deactivated();
    QTimer::singleShot(1000, this, [this, generation = m_generation] {
        if (generation == m_generation && m_phase == Phase::Arming && !m_session.isEmpty()) {
            callDirect(QStringLiteral("Enable"), {});
            setPhase(Phase::Armed);
        }
    });
}

void PortalCapture::onZonesChanged(const QDBusObjectPath &session, const QVariantMap &)
{
    if (session.path() != m_session)
        return;
    if (m_phase == Phase::Active)
        Q_EMIT deactivated();
    setPhase(Phase::Arming);
    getZones();
}

void PortalCapture::onSessionClosed(const QVariantMap &)
{
    qCInfo(lcPortal) << "session closed by the desktop";
    const bool wasActive = m_phase == Phase::Active;
    ++m_generation;
    m_receiver->stop();
    forgetSession();
    setPhase(Phase::Idle);
    if (wasActive)
        Q_EMIT deactivated();
    Q_EMIT closed();
}

void PortalCapture::setPhase(Phase phase)
{
    if (phase == m_phase)
        return;
    m_phase = phase;
    Q_EMIT phaseChanged();
}

void PortalCapture::fail(const QString &reason, bool denied)
{
    qCWarning(lcPortal) << reason;
    const bool wasActive = m_phase == Phase::Active;
    stop();
    if (wasActive)
        Q_EMIT deactivated();
    Q_EMIT failed(reason, denied);
}

void PortalCapture::forgetSession()
{
    if (!m_session.isEmpty()) {
        bus().disconnect(kService, m_session, QStringLiteral("org.freedesktop.portal.Session"), QStringLiteral("Closed"),
                         this, SLOT(onSessionClosed(QVariantMap)));
    }
    m_session.clear();
    m_zones = Layout();
    m_zoneSet = 0;
    m_activationId = 0;
}

} // namespace QindaBorders

#include "portalcapture.moc"
