// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "geometry.h"

#include <QByteArray>
#include <QString>

namespace QindaBorders {

constexpr quint16 kDefaultPort = 24861;

// User configuration: ~/.config/qindaborders/qindaborders.conf (QSettings
// ini) plus the shared secret in ~/.config/qindaborders/secret (64 hex
// characters, mode 0600). The secret must be byte-identical on both machines.
struct Config {
    bool enabled = false;
    QString localName;      // defaults to the host name
    quint16 port = kDefaultPort;
    QString listenAddress;  // empty: the IPv4 address of tailscale0
    QString peerName;
    QString peerAddress;    // host name or address the dialer connects to
    Side peerSide = Side::Right;
    QByteArray secret;      // raw bytes; empty when missing or malformed

    bool hasPeer() const { return !peerName.isEmpty() && !peerAddress.isEmpty(); }
    // AGENT-NOTE: exactly one side dials so two simultaneous connections can
    // never race; the lower name dials, the higher only listens.
    bool dials() const { return localName < peerName; }
};

QString configDirectory();
Config loadConfig();
void saveConfig(const Config &config);

// Writes a new random secret (0600) and returns it as hex.
QString generateSecret();
bool writeSecret(const QByteArray &hex);

} // namespace QindaBorders
