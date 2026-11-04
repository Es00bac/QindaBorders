// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "geometry.h"

#include <QDBusObjectPath>
#include <QObject>
#include <QVariantMap>
#include <functional>

namespace QindaBorders {

class EiReceiver;

// Client of the standard org.freedesktop.portal.InputCapture (v1), served on
// QindaQt by the qindaqt.capture backend over qindaqt-kwin's EIS plugin.
//
// Sequence: CreateSession (the desktop asks the user for consent) ->
// ConnectToEIS (fd -> EiReceiver) -> GetZones -> SetPointerBarriers on the
// edge facing the peer -> Enable. When the pointer crosses a barrier the
// compositor stops delivering local input, emits Activated with the cursor
// position, and streams everything through EIS until we call Release.
//
// AGENT-NOTE: the QindaQt backend never persists consent (container-wm
// docs/wiki/architecture/portal-remote-input.md "InputCapture"), and it
// closes every session when the screen locks; the controller therefore sees
// `closed()` after each lock and starts a fresh session, which asks again.
// Meta+Shift+Escape always ends an activation (compositor escape hatch).
//
// Threading: main thread. Lifetime: owns the EiReceiver.
class PortalCapture : public QObject
{
    Q_OBJECT

public:
    enum class Phase { Idle, Starting, Consent, Arming, Armed, Active };
    Q_ENUM(Phase)

    explicit PortalCapture(QObject *parent = nullptr);
    ~PortalCapture() override;

    void start(Side side);
    void stop();
    // Moves the barriers; harmless while idle.
    void setSide(Side side);
    // Ends an activation, putting the local cursor at `cursor`.
    void release(QPointF cursor);

    Phase phase() const { return m_phase; }
    const Layout &zones() const { return m_zones; }
    EiReceiver *receiver() const { return m_receiver; }

Q_SIGNALS:
    void phaseChanged();
    void activated(QPointF cursor);
    void deactivated();
    // The session ended without stop(): screen lock, compositor restart...
    void closed();
    // `denied` is true when the user said no in the consent dialog.
    void failed(const QString &reason, bool denied);

private Q_SLOTS:
    void onActivated(const QDBusObjectPath &session, const QVariantMap &options);
    void onDeactivated(const QDBusObjectPath &session, const QVariantMap &options);
    void onDisabled(const QDBusObjectPath &session, const QVariantMap &options);
    void onZonesChanged(const QDBusObjectPath &session, const QVariantMap &options);
    void onSessionClosed(const QVariantMap &details);

private:
    using ResponseHandler = std::function<void(uint response, const QVariantMap &results)>;
    void request(const QString &method, QVariantList arguments, ResponseHandler handler);
    void createSession();
    void connectEis();
    void getZones();
    void setBarriers();
    void callDirect(const QString &method, const QVariantMap &options);
    void setPhase(Phase phase);
    void fail(const QString &reason, bool denied = false);
    void forgetSession();

    Phase m_phase = Phase::Idle;
    Side m_side = Side::Right;
    QString m_session;
    Layout m_zones;
    uint m_zoneSet = 0;
    uint m_activationId = 0;
    quint64 m_generation = 0; // fences replies that outlive a stop()
    quint64 m_tokenCounter = 0;
    EiReceiver *m_receiver = nullptr;
};

} // namespace QindaBorders
