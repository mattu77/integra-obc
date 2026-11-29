// obcctl: send commands to a running engine command port (6999) and print replies.
//
//   obcctl "MAIN VERSION" "MAIN*STARTUP_MODE GET"      pipelined, one reply per line
//   echo "MAIN VERSION" | obcctl                         REPL / batch from stdin
//   obcctl --icon BUILT_IN*GEOM*QUAD 64 64 quad.png       fetch an icon over 6998
//   obcctl plugin list | plugin enable <module id>        plugin modules of this machine (no engine)
//
// A command prefixed with "-1 " is sent fire-and-forget.
#include "engine/BinaryLink.h"
#include "engine/EngineLink.h"
#include "engine/SceneCloseSequence.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QEventLoop>
#include <QFile>
#include <QTimer>

#include <cstdio>
#include <unistd.h>
#include "pluginhost/PluginHost.h"
#include "render/Plugin.h"

#include <cstring>
#include <iostream>
#include <string>

using namespace obc;

namespace {

void out(const QString &s)
{
    std::fputs(s.toLocal8Bit().constData(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

bool waitFor(const std::function<bool()> &cond, int timeoutMs)
{
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    timer.start(timeoutMs);
    while (!cond()) {
        if (!timer.isActive())
            return false;
        loop.processEvents(QEventLoop::WaitForMoreEvents, 50);
    }
    return true;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("obcctl"));

    // Plugin modules of this machine (SK§3.4, §7.4.4): `obcctl plugin list` prints the registry
    // (loaded and refused modules, quarantined ones), `obcctl plugin enable <module id>` clears a
    // module's quarantine for the next start. There is no running-host reload yet (the renderer
    // has no control channel for it): reloading means restarting the renderer.
    if (argc >= 2 && std::strcmp(argv[1], "plugin") == 0) {
        const QString sub = argc >= 3 ? QString::fromLocal8Bit(argv[2]) : QString();
        if (sub == QLatin1String("list")) {
            obc::pluginhost::PluginHost &host = obc::render::pluginHost(); // with the render host's interfaces
            for (const QString &line : host.report())
                std::cout << qPrintable(line) << '\n';
            for (const QString &id : host.quarantinedModules())
                std::cout << "quarantined: " << qPrintable(id) << " (obcctl plugin enable " << qPrintable(id) << ")\n";
            return 0;
        }
        if (sub == QLatin1String("enable") && argc >= 4) {
            const QString id = QString::fromLocal8Bit(argv[3]);
            if (!obc::pluginhost::PluginHost::clearQuarantine(id)) {
                std::cerr << "obcctl: " << qPrintable(id) << " is not quarantined\n";
                return 1;
            }
            std::cout << "quarantine of " << qPrintable(id) << " cleared; it loads again at the next start\n";
            return 0;
        }
        std::cerr << "usage: obcctl plugin list | obcctl plugin enable <module id>\n";
        return 2;
    }

    QCommandLineParser p;
    p.setApplicationDescription(QStringLiteral("Send commands to an engine command port (6999)"));
    p.addHelpOption();
    p.addOption({{QStringLiteral("H"), QStringLiteral("host")}, QStringLiteral("Engine host"), QStringLiteral("host"),
                 QStringLiteral("127.0.0.1")});
    p.addOption({{QStringLiteral("p"), QStringLiteral("port")}, QStringLiteral("Command port"), QStringLiteral("port"),
                 QStringLiteral("6999")});
    p.addOption({{QStringLiteral("t"), QStringLiteral("timeout")}, QStringLiteral("Reply timeout (ms)"),
                 QStringLiteral("ms"), QStringLiteral("10000")});
    p.addOption({{QStringLiteral("v"), QStringLiteral("log")}, QStringLiteral("Log raw traffic to stderr")});
    p.addOption({QStringLiteral("handshake"), QStringLiteral("Run the startup handshake first and print engine info")});
    p.addOption({QStringLiteral("show-ids"), QStringLiteral("Prefix replies with their request id")});
    p.addOption({QStringLiteral("icon"),
                 QStringLiteral("Fetch an icon over the binary port: --icon <pluginId> plus args <w> <h> <out.png>"),
                 QStringLiteral("pluginId")});
    p.addOption({QStringLiteral("close-scene"),
                 QStringLiteral("Close a scene left behind by a crashed OBC Editor session, with the crash-safe "
                                "SceneCloseSequence (ids on every step, windows kept). Use with --editor / --unlock / --pop"),
                 QStringLiteral("#handle")});
    p.addOption({QStringLiteral("editor"), QStringLiteral("--close-scene: editor whose MAIN_LAYER shows the scene (EDITOR*N)"),
                 QStringLiteral("EDITOR*N")});
    p.addOption({QStringLiteral("unlock"), QStringLiteral("--close-scene: DATABASE UNLOCK this uuid after the close"),
                 QStringLiteral("uuid")});
    p.addOption({QStringLiteral("pop"), QStringLiteral("--close-scene: pop the scene's undo instance after the close")});
    p.addPositionalArgument(QStringLiteral("commands"), QStringLiteral("Commands to send (stdin if none)"),
                            QStringLiteral("[command...]"));
    p.process(app);

    const QString host = p.value(QStringLiteral("host"));
    const int timeout = p.value(QStringLiteral("timeout")).toInt();
    const bool showIds = p.isSet(QStringLiteral("show-ids"));

    if (p.isSet(QStringLiteral("icon"))) {
        const QStringList a = p.positionalArguments();
        if (a.size() < 3) {
            std::cerr << "usage: obcctl --icon <pluginId> <w> <h> <out.png>\n";
            return 2;
        }
        BinaryLink bin;
        bin.connectToEngine(host, 6998);
        if (!waitFor([&] { return bin.isConnected(); }, timeout)) {
            std::cerr << "cannot connect to binary port 6998\n";
            return 1;
        }
        bool done = false;
        int rc = 1;
        bin.requestIconPng(p.value(QStringLiteral("icon")), a[0].toInt(), a[1].toInt(), nullptr,
                           [&](const QByteArray &png, const QString &err) {
                               done = true;
                               if (png.isEmpty()) {
                                   std::cerr << "icon request failed: " << err.toStdString() << "\n";
                                   return;
                               }
                               QFile f(a[2]);
                               if (f.open(QIODevice::WriteOnly) && f.write(png) == png.size()) {
                                   out(QStringLiteral("wrote %1 bytes to %2").arg(png.size()).arg(a[2]));
                                   rc = 0;
                               }
                           });
        if (!waitFor([&] { return done; }, timeout))
            std::cerr << "timeout\n";
        return rc;
    }

    EngineLink link;
    link.setLoggingEnabled(p.isSet(QStringLiteral("log")));
    QObject::connect(&link, &EngineLink::unsolicited, [](const QString &m) { out(QStringLiteral("0 ") + m); });
    QObject::connect(&link, &EngineLink::connectionError,
                     [](const QString &m) { std::cerr << "connection: " << m.toStdString() << "\n"; });
    link.connectToEngine(host, quint16(p.value(QStringLiteral("port")).toUInt()));
    if (!waitFor([&] { return link.isConnected(); }, timeout)) {
        std::cerr << "cannot connect to " << host.toStdString() << "\n";
        return 1;
    }

    if (p.isSet(QStringLiteral("close-scene"))) {
        const QString scene = p.value(QStringLiteral("close-scene"));
        if (!reply::isHandle(scene)) {
            std::cerr << "--close-scene needs a scene handle like #4535\n";
            return 2;
        }
        SceneCloseSequence::Plan plan;
        if (p.isSet(QStringLiteral("editor")))
            plan.nullLayersOf << p.value(QStringLiteral("editor"));
        plan.scenes.append({scene, p.value(QStringLiteral("unlock")), p.isSet(QStringLiteral("pop")) ? scene : QString()});
        plan.barrier = true;
        // closeWindowOf stays empty: never touch editor windows from here.
        for (const QString &c : SceneCloseSequence::commands(plan))
            out(QStringLiteral("> ") + c);
        const auto r = SceneCloseSequence::runBlocking(&link, plan, timeout);
        out(r == SceneCloseSequence::Result::Done ? QStringLiteral("close sequence done")
                                                  : QStringLiteral("close sequence did NOT finish"));
        link.flush();
        return r == SceneCloseSequence::Result::Done ? 0 : 1;
    }

    if (p.isSet(QStringLiteral("handshake"))) {
        bool finished = false;
        QObject::connect(&link, &EngineLink::handshakeFinished, [&](const EngineInfo &i) {
            out(QStringLiteral("engine %1 mode %2, db %3 (%4@%5), output %6 %7x%8")
                    .arg(i.version, i.startupMode, i.dbState, i.dbUser, i.dbServer, i.videoOutput)
                    .arg(i.outputSize.width())
                    .arg(i.outputSize.height()));
            finished = true;
        });
        QObject::connect(&link, &EngineLink::handshakeFailed, [&](const QString &e) {
            std::cerr << "handshake failed: " << e.toStdString() << "\n";
            finished = true;
        });
        link.startHandshake();
        waitFor([&] { return finished; }, timeout);
    }

    int errors = 0;
    auto printReply = [&](const EngineReply &r) {
        if (r.error)
            ++errors;
        QString text = r.error && r.transportError ? QStringLiteral("TRANSPORT ERROR: ") + r.errorReason : r.payload;
        out(showIds ? QString::number(r.id) + u' ' + text : text);
    };

    const QStringList cmds = p.positionalArguments();
    if (!cmds.isEmpty()) {
        int outstanding = 0;
        for (const QString &c : cmds) {
            if (c.startsWith(QLatin1String("-1 "))) {
                link.post(c.mid(3));
                continue;
            }
            ++outstanding;
            link.send(c, [&](const EngineReply &r) {
                printReply(r);
                --outstanding;
            });
        }
        if (!waitFor([&] { return outstanding == 0; }, timeout)) {
            std::cerr << "timeout waiting for " << outstanding << " replies\n";
            return 1;
        }
        link.flush();
        return errors ? 3 : 0;
    }

    // Line mode (interactive or piped).
    std::string line;
    const bool tty = isatty(fileno(stdin));
    for (;;) {
        if (tty) {
            std::fputs("bc> ", stdout);
            std::fflush(stdout);
        }
        if (!std::getline(std::cin, line))
            break;
        QString c = QString::fromStdString(line).trimmed();
        if (c.isEmpty())
            continue;
        if (c == QLatin1String("quit") || c == QLatin1String("exit"))
            break;
        if (c.startsWith(QLatin1String("-1 "))) {
            link.post(c.mid(3));
            link.flush();
            continue;
        }
        bool done = false;
        link.send(c, [&](const EngineReply &r) {
            printReply(r);
            done = true;
        });
        if (!waitFor([&] { return done; }, timeout))
            std::cerr << "timeout\n";
        if (!link.isConnected()) {
            std::cerr << "disconnected\n";
            return 1;
        }
    }
    link.flush();
    return errors ? 3 : 0;
}
