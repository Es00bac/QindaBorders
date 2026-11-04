// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs.h"

#include <QDBusConnection>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QTimer>

Q_LOGGING_CATEGORY(lcOutputs, "qindaborders.outputs")

namespace QindaBorders {

namespace {
const QString kService = QStringLiteral("org.qindaqt.Compositor");
const QString kPath = QStringLiteral("/org/qindaqt/Compositor");
const QString kInterface = QStringLiteral("org.qindaqt.Compositor1");
}

Outputs::Outputs(QObject *parent)
    : QObject(parent)
{
    QDBusConnection::sessionBus().connect(kService, kPath, kInterface, QStringLiteral("OutputsChanged"), this,
                                          SLOT(onOutputsChanged()));
}

void Outputs::onOutputsChanged()
{
    refresh();
}

void Outputs::refresh()
{
    const QDBusMessage call = QDBusMessage::createMethodCall(kService, kPath, kInterface, QStringLiteral("Outputs"));
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        watcher->deleteLater();
        const QDBusPendingReply<QByteArray> reply = *watcher;
        if (reply.isError()) {
            // The compositor may not be up yet (the service starts with the
            // user manager); keep asking until it answers.
            qCInfo(lcOutputs) << "Outputs() failed, retrying:" << reply.error().message();
            QTimer::singleShot(5000, this, &Outputs::refresh);
            return;
        }
        Layout layout = parse(reply.value());
        if (layout.zones() != m_layout.zones()) {
            m_layout = std::move(layout);
            qCInfo(lcOutputs) << "layout" << m_layout.zones();
            Q_EMIT layoutChanged();
        }
    });
}

Layout Outputs::parse(const QByteArray &json)
{
    QList<QRect> zones;
    const QJsonArray outputs = QJsonDocument::fromJson(json).object().value(QStringLiteral("outputs")).toArray();
    for (const QJsonValue &value : outputs) {
        const QJsonObject output = value.toObject();
        if (!output.value(QStringLiteral("enabled")).toBool(true))
            continue;
        if (!output.value(QStringLiteral("replicationSource")).toString().isEmpty())
            continue;
        const QJsonObject g = output.value(QStringLiteral("geometry")).toObject();
        const QRect rect(g.value(QStringLiteral("x")).toInt(), g.value(QStringLiteral("y")).toInt(),
                         g.value(QStringLiteral("width")).toInt(), g.value(QStringLiteral("height")).toInt());
        if (rect.width() > 0 && rect.height() > 0 && !zones.contains(rect))
            zones.append(rect);
    }
    return Layout(zones);
}

} // namespace QindaBorders
