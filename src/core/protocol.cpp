// SPDX-License-Identifier: GPL-3.0-or-later
#include "protocol.h"

#include <QDataStream>
#include <QIODevice>
#include <QMessageAuthenticationCode>
#include <QtEndian>

#include <cmath>

namespace QindaBorders {

namespace {

constexpr int kHeaderBytes = 5; // quint32 length (type + payload), quint8 type

// A payload is valid only when it decoded cleanly and nothing is left over.
bool complete(const QDataStream &stream) { return stream.status() == QDataStream::Ok && stream.atEnd(); }

bool knownType(quint8 type)
{
    return type >= quint8(MessageType::Hello) && type <= quint8(MessageType::Arrange);
}

} // namespace

QByteArray encodeFrame(MessageType type, const QByteArray &payload)
{
    QByteArray frame(kHeaderBytes, Qt::Uninitialized);
    qToBigEndian<quint32>(quint32(payload.size() + 1), frame.data());
    frame[4] = char(type);
    frame.append(payload);
    return frame;
}

void FrameReader::append(const QByteArray &bytes)
{
    if (!m_failed)
        m_buffer.append(bytes);
}

std::optional<Frame> FrameReader::next()
{
    if (m_failed || m_buffer.size() < kHeaderBytes)
        return std::nullopt;
    const quint32 length = qFromBigEndian<quint32>(m_buffer.constData());
    const auto type = quint8(m_buffer.at(4));
    if (length < 1 || length > quint32(kMaxFrameBytes) || !knownType(type)) {
        m_failed = true;
        m_buffer.clear();
        return std::nullopt;
    }
    if (m_buffer.size() < qsizetype(4 + length))
        return std::nullopt;
    Frame frame{MessageType(type), m_buffer.mid(kHeaderBytes, length - 1)};
    m_buffer.remove(0, 4 + length);
    return frame;
}

QByteArray encodeHello(const Hello &hello)
{
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0);
    stream << hello.version << hello.name << hello.nonce;
    return bytes;
}

std::optional<Hello> decodeHello(const QByteArray &payload)
{
    Hello hello;
    QDataStream stream(payload);
    stream.setVersion(QDataStream::Qt_6_0);
    stream >> hello.version >> hello.name >> hello.nonce;
    if (!complete(stream) || hello.nonce.size() != kNonceBytes || hello.name.isEmpty() || hello.name.size() > 255)
        return std::nullopt;
    return hello;
}

QByteArray encodeZones(const QList<QRect> &zones)
{
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0);
    stream << quint32(zones.size());
    for (const QRect &zone : zones)
        stream << qint32(zone.x()) << qint32(zone.y()) << qint32(zone.width()) << qint32(zone.height());
    return bytes;
}

std::optional<QList<QRect>> decodeZones(const QByteArray &payload)
{
    QDataStream stream(payload);
    stream.setVersion(QDataStream::Qt_6_0);
    quint32 count = 0;
    stream >> count;
    if (stream.status() != QDataStream::Ok || count > 32)
        return std::nullopt;
    QList<QRect> zones;
    for (quint32 i = 0; i < count; ++i) {
        qint32 x = 0, y = 0, w = 0, h = 0;
        stream >> x >> y >> w >> h;
        if (w <= 0 || h <= 0 || w > 65536 || h > 65536)
            return std::nullopt;
        zones.append(QRect(x, y, w, h));
    }
    if (!complete(stream))
        return std::nullopt;
    return zones;
}

QByteArray encodePoint(QPointF point)
{
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0);
    stream << point.x() << point.y();
    return bytes;
}

std::optional<QPointF> decodePoint(const QByteArray &payload)
{
    double x = 0, y = 0;
    QDataStream stream(payload);
    stream.setVersion(QDataStream::Qt_6_0);
    stream >> x >> y;
    if (!complete(stream) || !std::isfinite(x) || !std::isfinite(y))
        return std::nullopt;
    return QPointF(x, y);
}

QByteArray encodeCode(CodeState state)
{
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0);
    stream << state.code << state.pressed;
    return bytes;
}

std::optional<CodeState> decodeCode(const QByteArray &payload)
{
    CodeState state;
    QDataStream stream(payload);
    stream.setVersion(QDataStream::Qt_6_0);
    stream >> state.code >> state.pressed;
    if (!complete(stream) || state.code > 0x2ff)
        return std::nullopt;
    return state;
}

QByteArray encodeScroll(qint32 x, qint32 y)
{
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0);
    stream << x << y;
    return bytes;
}

std::optional<QPair<qint32, qint32>> decodeScroll(const QByteArray &payload)
{
    qint32 x = 0, y = 0;
    QDataStream stream(payload);
    stream.setVersion(QDataStream::Qt_6_0);
    stream >> x >> y;
    if (!complete(stream))
        return std::nullopt;
    return QPair<qint32, qint32>(x, y);
}

QByteArray encodeStamp(quint64 stamp)
{
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0);
    stream << stamp;
    return bytes;
}

std::optional<quint64> decodeStamp(const QByteArray &payload)
{
    quint64 stamp = 0;
    QDataStream stream(payload);
    stream.setVersion(QDataStream::Qt_6_0);
    stream >> stamp;
    if (!complete(stream))
        return std::nullopt;
    return stamp;
}

QByteArray encodeSide(Side side)
{
    return sideToString(side).toLatin1();
}

std::optional<Side> decodeSide(const QByteArray &payload)
{
    return sideFromString(QString::fromLatin1(payload));
}

QByteArray encodeMac(const QByteArray &mac)
{
    return mac;
}

std::optional<QByteArray> decodeMac(const QByteArray &payload)
{
    if (payload.size() != 32)
        return std::nullopt;
    return payload;
}

QByteArray authProof(const QByteArray &secret, bool fromDialer, const Hello &dialer, const Hello &listener)
{
    QMessageAuthenticationCode mac(QCryptographicHash::Sha256, secret);
    mac.addData(QByteArrayView("qindaborders/1/"));
    mac.addData(QByteArrayView(fromDialer ? "dialer" : "listener"));
    mac.addData(encodeHello(dialer));
    mac.addData(encodeHello(listener));
    return mac.result();
}

bool constantTimeEqual(const QByteArray &a, const QByteArray &b)
{
    if (a.size() != b.size())
        return false;
    unsigned char diff = 0;
    for (qsizetype i = 0; i < a.size(); ++i)
        diff |= static_cast<unsigned char>(a.at(i) ^ b.at(i));
    return diff == 0;
}

} // namespace QindaBorders
