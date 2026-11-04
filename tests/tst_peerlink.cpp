// SPDX-License-Identifier: GPL-3.0-or-later
#include "peerlink.h"

#include <QSignalSpy>
#include <QTest>

using namespace QindaBorders;

class TestPeerLink : public QObject
{
    Q_OBJECT

    static PeerLink::Settings listener(const QByteArray &secret)
    {
        return {QStringLiteral("qinda-top"), QStringLiteral("qinda"), QString(), QHostAddress::LocalHost, 0, secret, false};
    }

    static PeerLink::Settings dialer(const QByteArray &secret, quint16 port, const QString &name = QStringLiteral("qinda"))
    {
        return {name, QStringLiteral("qinda-top"), QStringLiteral("127.0.0.1"), {}, port, secret, true};
    }

private Q_SLOTS:
    void handshakeThenFramesFlowBothWays()
    {
        const QByteArray secret(32, 'k');
        PeerLink server, client;
        QString error;
        QVERIFY(server.start(listener(secret), &error));
        QSignalSpy serverUp(&server, &PeerLink::connectedChanged);
        QSignalSpy clientUp(&client, &PeerLink::connectedChanged);
        QVERIFY(client.start(dialer(secret, server.listeningPort()), &error));
        QTRY_VERIFY(server.isConnected() && client.isConnected());
        QCOMPARE(serverUp.first().first().toBool(), true);

        QSignalSpy received(&server, &PeerLink::frameReceived);
        client.send(MessageType::Key, encodeCode({30, true}));
        QTRY_COMPARE(received.size(), 1);
        const auto frame = received.first().first().value<Frame>();
        QCOMPARE(frame.type, MessageType::Key);
        QCOMPARE(decodeCode(frame.payload)->code, 30u);

        QSignalSpy back(&client, &PeerLink::frameReceived);
        server.send(MessageType::Leave);
        QTRY_COMPARE(back.size(), 1);
        QTRY_VERIFY(client.latencyMs() >= 0);

        client.stop();
        QTRY_VERIFY(!server.isConnected());
    }

    void wrongSecretIsRefused()
    {
        PeerLink server, client;
        QString error;
        QVERIFY(server.start(listener(QByteArray(32, 'a')), &error));
        QSignalSpy failed(&server, &PeerLink::authenticationFailed);
        QVERIFY(client.start(dialer(QByteArray(32, 'b'), server.listeningPort()), &error));
        QTRY_VERIFY(failed.size() >= 1);
        QVERIFY(!server.isConnected());
        QVERIFY(!client.isConnected());
    }

    void strangerNameIsRefused()
    {
        const QByteArray secret(32, 'k');
        PeerLink server, client;
        QString error;
        QVERIFY(server.start(listener(secret), &error));
        QSignalSpy failed(&server, &PeerLink::authenticationFailed);
        QVERIFY(client.start(dialer(secret, server.listeningPort(), QStringLiteral("mallory")), &error));
        QTRY_VERIFY(failed.size() >= 1);
        QVERIFY(failed.first().first().toString().contains(QStringLiteral("mallory")));
        QVERIFY(!server.isConnected());
    }

    void missingSecretIsAPlainError()
    {
        PeerLink link;
        QString error;
        QVERIFY(!link.start(listener({}), &error));
        QVERIFY(error.contains(QStringLiteral("--new-secret")));
    }
};

QTEST_GUILESS_MAIN(TestPeerLink)
#include "tst_peerlink.moc"
