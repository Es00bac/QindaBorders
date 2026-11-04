// SPDX-License-Identifier: GPL-3.0-or-later
#include "bordersbus.h"

#include "controller.h"

#include <QDBusConnection>

namespace QindaBorders {

BordersBus::BordersBus(QObject *host, Controller *controller)
    : QDBusAbstractAdaptor(host)
    , m_controller(controller)
{
    setAutoRelaySignals(false);
    connect(controller, &Controller::changed, this, &BordersBus::publish);
}

QString BordersBus::version() const { return QStringLiteral(QINDABORDERS_VERSION); }
bool BordersBus::enabled() const { return m_controller->enabled(); }
QString BordersBus::state() const { return m_controller->state(); }
QString BordersBus::localName() const { return m_controller->localName(); }
QString BordersBus::peer() const { return m_controller->peerJson(); }
QString BordersBus::lastError() const { return m_controller->lastError(); }

void BordersBus::SetEnabled(bool enabled)
{
    m_controller->setEnabled(enabled);
}

void BordersBus::SetPeerSide(const QString &side, const QDBusMessage &message)
{
    const auto parsed = sideFromString(side);
    if (!parsed) {
        message.setDelayedReply(true);
        QDBusConnection::sessionBus().send(message.createErrorReply(
            QDBusError::InvalidArgs, QStringLiteral("side must be left, right, top or bottom")));
        return;
    }
    m_controller->setPeerSide(*parsed);
}

void BordersBus::SendToPeer(const QDBusMessage &message)
{
    if (!m_controller->sendToPeer()) {
        message.setDelayedReply(true);
        QDBusConnection::sessionBus().send(message.createErrorReply(
            QStringLiteral("org.qindaqt.Borders1.Error.NotReady"),
            QStringLiteral("QindaBorders can only switch when the other machine is connected and ready.")));
    }
}

void BordersBus::TakeBack()
{
    m_controller->takeBack();
}

void BordersBus::publish()
{
    const QVariantMap current{{QStringLiteral("Version"), version()},     {QStringLiteral("Enabled"), enabled()},
                              {QStringLiteral("State"), state()},         {QStringLiteral("LocalName"), localName()},
                              {QStringLiteral("Peer"), peer()},           {QStringLiteral("LastError"), lastError()}};
    QVariantMap changed;
    for (auto it = current.cbegin(); it != current.cend(); ++it) {
        if (m_published.value(it.key()) != it.value())
            changed.insert(it.key(), it.value());
    }
    m_published = current;
    if (changed.isEmpty())
        return;
    QDBusMessage signal = QDBusMessage::createSignal(QString::fromLatin1(kPath),
                                                     QStringLiteral("org.freedesktop.DBus.Properties"),
                                                     QStringLiteral("PropertiesChanged"));
    signal << QStringLiteral("org.qindaqt.Borders1") << changed << QStringList();
    QDBusConnection::sessionBus().send(signal);
    Q_EMIT Changed();
}

} // namespace QindaBorders
