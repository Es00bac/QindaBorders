// SPDX-License-Identifier: GPL-3.0-or-later
#include "protocol.h"

#include <QTest>

using namespace QindaBorders;

class TestProtocol : public QObject
{
    Q_OBJECT

    static Hello hello(const QString &name, char fill)
    {
        return Hello{kProtocolVersion, name, QByteArray(kNonceBytes, fill)};
    }

private Q_SLOTS:
    void framesSurviveArbitrarySplits()
    {
        QByteArray stream = encodeFrame(MessageType::Key, encodeCode({30, true}));
        stream += encodeFrame(MessageType::Leave);
        stream += encodeFrame(MessageType::Motion, encodePoint({12.5, 99}));
        FrameReader reader;
        QList<Frame> frames;
        for (char c : stream) {
            reader.append(QByteArray(1, c));
            while (auto frame = reader.next())
                frames.append(*frame);
        }
        QCOMPARE(frames.size(), 3);
        QCOMPARE(frames[0].type, MessageType::Key);
        QCOMPARE(decodeCode(frames[0].payload)->code, 30u);
        QCOMPARE(frames[1].type, MessageType::Leave);
        QVERIFY(frames[1].payload.isEmpty());
        QCOMPARE(*decodePoint(frames[2].payload), QPointF(12.5, 99));
        QVERIFY(!reader.failed());
    }

    void rejectsGarbage()
    {
        FrameReader oversized;
        oversized.append(QByteArray::fromHex("7fffffff01"));
        QVERIFY(!oversized.next());
        QVERIFY(oversized.failed());

        FrameReader unknown;
        unknown.append(QByteArray::fromHex("00000001ee"));
        QVERIFY(!unknown.next());
        QVERIFY(unknown.failed());

        QVERIFY(!decodeCode(encodeCode({0x1000, true})));
        QVERIFY(!decodeHello(encodeHello(Hello{1, QStringLiteral("x"), "short"})));
        QVERIFY(!decodePoint(encodePoint({1, 2}) + "x"));
        QVERIFY(!decodeSide("sideways"));
        QVERIFY(!decodeMac("short"));
    }

    void payloadsRoundTrip()
    {
        const QList<QRect> zones{QRect(0, 0, 1536, 960), QRect(1536, 96, 1536, 864)};
        QCOMPARE(*decodeZones(encodeZones(zones)), zones);
        QCOMPARE(decodeScroll(encodeScroll(-120, 240))->second, 240);
        QCOMPARE(*decodeStamp(encodeStamp(1234567890123ull)), 1234567890123ull);
        QCOMPARE(*decodeSide(encodeSide(Side::Bottom)), Side::Bottom);
        const Hello h = hello(QStringLiteral("qinda-top"), 'a');
        QCOMPARE(decodeHello(encodeHello(h))->name, h.name);
    }

    void authProofsBindSecretRoleAndTranscript()
    {
        const QByteArray secret(32, 's');
        const Hello d = hello(QStringLiteral("qinda"), 'd');
        const Hello l = hello(QStringLiteral("qinda-top"), 'l');
        const QByteArray dialerProof = authProof(secret, true, d, l);
        QCOMPARE(dialerProof.size(), 32);
        QVERIFY(constantTimeEqual(dialerProof, authProof(secret, true, d, l)));
        QVERIFY(!constantTimeEqual(dialerProof, authProof(secret, false, d, l)));
        QVERIFY(!constantTimeEqual(dialerProof, authProof(QByteArray(32, 't'), true, d, l)));
        QVERIFY(!constantTimeEqual(dialerProof, authProof(secret, true, d, hello(QStringLiteral("qinda-top"), 'm'))));
    }
};

QTEST_GUILESS_MAIN(TestProtocol)
#include "tst_protocol.moc"
