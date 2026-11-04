// SPDX-License-Identifier: GPL-3.0-or-later
// qindabordersd: the per-user QindaBorders service (systemd user unit
// qindabordersd.service). Also the setup tool: the --peer/--side/--name/
// --new-secret/--set-secret options edit the configuration and exit.
#include "bordersbus.h"
#include "config.h"
#include "controller.h"
#include "injector.h"
#include "outputs.h"
#include "peerlink.h"
#include "portalcapture.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QTextStream>

#include <QSocketNotifier>

#include <csignal>
#include <pthread.h>
#include <sys/signalfd.h>

using namespace QindaBorders;

namespace {

QTextStream &out()
{
    static QTextStream stream(stdout);
    return stream;
}

// Returns -1 to continue into the service, otherwise an exit code.
int configure(const QCommandLineParser &parser)
{
    const bool editing = parser.isSet(QStringLiteral("peer")) || parser.isSet(QStringLiteral("side"))
        || parser.isSet(QStringLiteral("name")) || parser.isSet(QStringLiteral("enable"))
        || parser.isSet(QStringLiteral("disable"));
    if (parser.isSet(QStringLiteral("new-secret"))) {
        const QString secret = generateSecret();
        if (secret.isEmpty())
            return 1;
        out() << "New secret written to " << configDirectory() << "/secret. On the other machine run:\n"
              << "  qindabordersd --set-secret " << secret << Qt::endl;
        return 0;
    }
    if (parser.isSet(QStringLiteral("set-secret"))) {
        if (!writeSecret(parser.value(QStringLiteral("set-secret")).toLatin1())) {
            out() << "The secret must be 64 hexadecimal characters." << Qt::endl;
            return 1;
        }
        out() << "Secret saved." << Qt::endl;
        return 0;
    }
    Config config = loadConfig();
    if (editing) {
        if (parser.isSet(QStringLiteral("peer"))) {
            const QStringList args = parser.positionalArguments();
            if (args.size() != 1) {
                out() << "--peer NAME needs the peer's address as the next argument." << Qt::endl;
                return 1;
            }
            config.peerName = parser.value(QStringLiteral("peer"));
            config.peerAddress = args.first();
        }
        if (parser.isSet(QStringLiteral("side"))) {
            const auto side = sideFromString(parser.value(QStringLiteral("side")));
            if (!side) {
                out() << "--side must be left, right, top or bottom." << Qt::endl;
                return 1;
            }
            config.peerSide = *side;
        }
        if (parser.isSet(QStringLiteral("name")))
            config.localName = parser.value(QStringLiteral("name"));
        if (parser.isSet(QStringLiteral("enable")))
            config.enabled = true;
        if (parser.isSet(QStringLiteral("disable")))
            config.enabled = false;
        saveConfig(config);
    }
    if (editing || parser.isSet(QStringLiteral("show"))) {
        out() << "name:    " << config.localName << "\n"
              << "peer:    " << config.peerName << " at " << config.peerAddress << ", screen on the "
              << sideToString(config.peerSide) << "\n"
              << "role:    " << (config.dials() ? "dials the peer" : "listens on Tailscale") << ", port " << config.port << "\n"
              << "enabled: " << (config.enabled ? "yes" : "no") << "\n"
              << "secret:  " << (config.secret.size() == 32 ? "present" : "MISSING") << Qt::endl;
        if (editing)
            out() << "Restart the service to apply: systemctl --user restart qindabordersd" << Qt::endl;
        return 0;
    }
    return -1;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("qindabordersd"));
    QCoreApplication::setApplicationVersion(QStringLiteral(QINDABORDERS_VERSION));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Share one keyboard and mouse between two QindaQt machines."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOptions({
        {QStringLiteral("peer"), QStringLiteral("Set the other machine: --peer NAME ADDRESS."), QStringLiteral("name")},
        {QStringLiteral("side"), QStringLiteral("Where the other screen sits: left, right, top, bottom."), QStringLiteral("side")},
        {QStringLiteral("name"), QStringLiteral("This machine's name (default: host name)."), QStringLiteral("name")},
        {QStringLiteral("enable"), QStringLiteral("Turn sharing on at the next start.")},
        {QStringLiteral("disable"), QStringLiteral("Turn sharing off at the next start.")},
        {QStringLiteral("new-secret"), QStringLiteral("Create a new shared secret and print it.")},
        {QStringLiteral("set-secret"), QStringLiteral("Store the shared secret printed by --new-secret."), QStringLiteral("hex")},
        {QStringLiteral("show"), QStringLiteral("Print the configuration.")},
    });
    parser.addPositionalArgument(QStringLiteral("address"), QStringLiteral("The peer's address, after --peer NAME."));
    parser.process(app);
    if (const int code = configure(parser); code >= 0)
        return code;

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        qCritical("qindabordersd needs the session bus.");
        return 1;
    }
    if (bus.interface()->isServiceRegistered(QString::fromLatin1(BordersBus::kService))) {
        qInfo("qindabordersd is already running.");
        return 0;
    }

    Injector injector;
    Outputs outputs;
    PeerLink link;
    PortalCapture capture;
    Controller controller(loadConfig(), &link, &capture, &injector, &outputs);

    QObject host;
    new BordersBus(&host, &controller);
    if (!bus.registerObject(QString::fromLatin1(BordersBus::kPath), &host)
        || !bus.registerService(QString::fromLatin1(BordersBus::kService))) {
        qCritical("Could not publish %s on the session bus.", BordersBus::kService);
        return 1;
    }

    // Leave cleanly on SIGTERM/SIGINT so held keys are released, the uinput
    // devices vanish and the portal session closes. signalfd keeps the
    // handler out of async-signal context.
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGINT);
    pthread_sigmask(SIG_BLOCK, &mask, nullptr);
    const int signalFd = signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK);
    QSocketNotifier signalNotifier(signalFd, QSocketNotifier::Read);
    QObject::connect(&signalNotifier, &QSocketNotifier::activated, &app, &QCoreApplication::quit);

    controller.start();
    return app.exec();
}
