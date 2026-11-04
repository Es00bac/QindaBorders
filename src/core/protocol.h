// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "geometry.h"

#include <QByteArray>
#include <QMetaType>
#include <QList>
#include <QPointF>
#include <QRect>
#include <QString>
#include <optional>

namespace QindaBorders {

// AGENT-CONTRACT: wire protocol between two qindabordersd instances
// (docs/design.md "Wire protocol"). Both ends run this same code; bump
// kProtocolVersion on any incompatible change — Hello refuses a mismatch.
constexpr quint16 kProtocolVersion = 1;
constexpr int kMaxFrameBytes = 64 * 1024;
constexpr int kNonceBytes = 32;

enum class MessageType : quint8 {
    Hello = 1,        // version, name, nonce
    Auth = 2,         // HMAC proof
    Screens = 3,      // sender's zones
    Enter = 4,        // absolute point on the receiver: you are now controlled
    Motion = 5,       // absolute point on the receiver
    Button = 6,       // evdev BTN_* code, pressed
    Scroll = 7,       // hi-res wheel units (120 per notch), x right / y down
    Key = 8,          // evdev KEY_* code, pressed
    Leave = 9,        // control returned; release everything held
    Ping = 10,
    Pong = 11,
    ReleaseRequest = 12, // receiver asks the sender to hand control back
    Arrange = 13,     // sender's view of where the receiver's screen is
};

struct Frame {
    MessageType type;
    QByteArray payload;
};

QByteArray encodeFrame(MessageType type, const QByteArray &payload = {});

// Splits a TCP byte stream into frames. A malformed or oversized frame puts
// the reader into a failed state; the connection must then be dropped.
class FrameReader
{
public:
    void append(const QByteArray &bytes);
    std::optional<Frame> next();
    bool failed() const { return m_failed; }

private:
    QByteArray m_buffer;
    bool m_failed = false;
};

struct Hello {
    quint16 version = kProtocolVersion;
    QString name;
    QByteArray nonce;
};

QByteArray encodeHello(const Hello &hello);
std::optional<Hello> decodeHello(const QByteArray &payload);

QByteArray encodeZones(const QList<QRect> &zones);
std::optional<QList<QRect>> decodeZones(const QByteArray &payload);

QByteArray encodePoint(QPointF point);
std::optional<QPointF> decodePoint(const QByteArray &payload);

struct CodeState {
    quint32 code = 0;
    bool pressed = false;
};
QByteArray encodeCode(CodeState state);
std::optional<CodeState> decodeCode(const QByteArray &payload);

QByteArray encodeScroll(qint32 x, qint32 y);
std::optional<QPair<qint32, qint32>> decodeScroll(const QByteArray &payload);

QByteArray encodeStamp(quint64 stamp);
std::optional<quint64> decodeStamp(const QByteArray &payload);

QByteArray encodeSide(Side side);
std::optional<Side> decodeSide(const QByteArray &payload);

QByteArray encodeMac(const QByteArray &mac);
std::optional<QByteArray> decodeMac(const QByteArray &payload);

// AGENT-GUARD: both ends compute the same transcript; the role string keeps a
// reflected proof (an attacker echoing our own Auth back) from verifying.
QByteArray authProof(const QByteArray &secret, bool fromDialer, const Hello &dialer, const Hello &listener);
bool constantTimeEqual(const QByteArray &a, const QByteArray &b);

} // namespace QindaBorders

Q_DECLARE_METATYPE(QindaBorders::Frame)
