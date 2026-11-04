// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDBusAbstractAdaptor>
#include <QDBusMessage>

namespace QindaBorders {

class Controller;

// AGENT-CONTRACT: org.qindaqt.Borders1 exactly as docs/borders1.md; the
// QindaQt panel applet (container-wm src/services/borders_qt_transport)
// depends on every member name and type here.
class BordersBus : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.qindaqt.Borders1")
    Q_PROPERTY(QString Version READ version)
    Q_PROPERTY(bool Enabled READ enabled)
    Q_PROPERTY(QString State READ state)
    Q_PROPERTY(QString LocalName READ localName)
    Q_PROPERTY(QString Peer READ peer)
    Q_PROPERTY(QString LastError READ lastError)

public:
    static constexpr const char *kService = "org.qindaqt.Borders1";
    static constexpr const char *kPath = "/org/qindaqt/Borders1";

    // `host` is the exported QObject; the adaptor is its child.
    BordersBus(QObject *host, Controller *controller);

    QString version() const;
    bool enabled() const;
    QString state() const;
    QString localName() const;
    QString peer() const;
    QString lastError() const;

public Q_SLOTS:
    void SetEnabled(bool enabled);
    void SetPeerSide(const QString &side, const QDBusMessage &message);
    void SendToPeer(const QDBusMessage &message);
    void TakeBack();

Q_SIGNALS:
    void Changed();

private:
    void publish();

    Controller *m_controller;
    QVariantMap m_published;
};

} // namespace QindaBorders
