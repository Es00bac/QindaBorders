// SPDX-License-Identifier: GPL-3.0-or-later
#include "config.h"

#include <QDir>
#include <QFile>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>

#include <cctype>

namespace QindaBorders {

namespace {

QString settingsPath() { return configDirectory() + QStringLiteral("/qindaborders.conf"); }
QString secretPath() { return configDirectory() + QStringLiteral("/secret"); }

QByteArray readSecret()
{
    QFile file(secretPath());
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray hex = file.readAll().trimmed();
    if (hex.size() != 64)
        return {};
    for (char c : hex) {
        if (!std::isxdigit(static_cast<unsigned char>(c)))
            return {};
    }
    return QByteArray::fromHex(hex);
}

} // namespace

QString configDirectory()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/qindaborders");
}

Config loadConfig()
{
    QSettings settings(settingsPath(), QSettings::IniFormat);
    Config config;
    config.enabled = settings.value(QStringLiteral("local/enabled"), false).toBool();
    config.localName = settings.value(QStringLiteral("local/name")).toString();
    if (config.localName.isEmpty())
        config.localName = QSysInfo::machineHostName();
    const uint port = settings.value(QStringLiteral("local/port"), kDefaultPort).toUInt();
    config.port = port > 0 && port < 65536 ? quint16(port) : kDefaultPort;
    config.listenAddress = settings.value(QStringLiteral("local/listenAddress")).toString();
    config.peerName = settings.value(QStringLiteral("peer/name")).toString();
    config.peerAddress = settings.value(QStringLiteral("peer/address")).toString();
    config.peerSide = sideFromString(settings.value(QStringLiteral("peer/side")).toString()).value_or(Side::Right);
    config.secret = readSecret();
    return config;
}

void saveConfig(const Config &config)
{
    QDir().mkpath(configDirectory());
    QSettings settings(settingsPath(), QSettings::IniFormat);
    settings.setValue(QStringLiteral("local/enabled"), config.enabled);
    settings.setValue(QStringLiteral("local/name"), config.localName);
    settings.setValue(QStringLiteral("local/port"), config.port);
    settings.setValue(QStringLiteral("local/listenAddress"), config.listenAddress);
    settings.setValue(QStringLiteral("peer/name"), config.peerName);
    settings.setValue(QStringLiteral("peer/address"), config.peerAddress);
    settings.setValue(QStringLiteral("peer/side"), sideToString(config.peerSide));
    settings.sync();
}

QString generateSecret()
{
    QByteArray raw(32, Qt::Uninitialized);
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(raw.data()), raw.size() / 4);
    const QByteArray hex = raw.toHex();
    return writeSecret(hex) ? QString::fromLatin1(hex) : QString();
}

bool writeSecret(const QByteArray &hex)
{
    const QByteArray trimmed = hex.trimmed();
    if (trimmed.size() != 64 || QByteArray::fromHex(trimmed).size() != 32)
        return false;
    QDir().mkpath(configDirectory());
    QSaveFile file(secretPath());
    // AGENT-GUARD: the secret lets the peer type on this machine; never leave
    // it readable by other users, even for a moment.
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    file.write(trimmed + '\n');
    return file.commit();
}

} // namespace QindaBorders
