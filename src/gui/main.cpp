// speechfit-gui — a window over speechfit-ctl: the two chains (output and
// microphone), the presets, and what the chain is currently attached to.
//
// Everything it does is one `speechfit-ctl …` call, so the terminal and the
// window can never disagree about the state of the system.
//
// Modes:
//   speechfit-gui            the window (raises the running one)
//   speechfit-gui --status   one line, rc 0
//   speechfit-gui --json     the same as JSON
//   speechfit-gui --shot F   render the window offscreen to F and exit (dev aid)

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTextStream>
#include <QTimer>

#include <unistd.h>

#include "ctl.h"
#include "meter.h"
#include "theme.h"

namespace {

struct Options {
    QString ctlPath;
    QString binPath;
    QString shotPath;
    bool shotUser = false;
    bool status = false;
    bool json = false;
    bool help = false;
    bool version = false;
    bool unknown = false;
    bool showLog = false;
};

Options parseOptions(int argc, char *argv[])
{
    Options options;
    for (int i = 1; i < argc; ++i) {
        const QString argument = QString::fromLocal8Bit(argv[i]);
        if (argument == QLatin1String("--status"))
            options.status = true;
        else if (argument == QLatin1String("--json"))
            options.json = true;
        else if (argument == QLatin1String("--help") || argument == QLatin1String("-h"))
            options.help = true;
        else if (argument == QLatin1String("--version"))
            options.version = true;
        else if (argument == QLatin1String("--shot") && i + 1 < argc)
            options.shotPath = QString::fromLocal8Bit(argv[++i]);
        else if (argument == QLatin1String("--shot-user") && i + 1 < argc) {
            options.shotPath = QString::fromLocal8Bit(argv[++i]);
            options.shotUser = true;
        }
        else if (argument == QLatin1String("--log"))
            options.showLog = true;
        else if (argument == QLatin1String("--ctl") && i + 1 < argc)
            options.ctlPath = QString::fromLocal8Bit(argv[++i]);
        else if (argument == QLatin1String("--bin") && i + 1 < argc)
            options.binPath = QString::fromLocal8Bit(argv[++i]);
        // A typo must not fall through to the window: an unknown argument is a
        // usage error, exactly as it is for the other apps here.
        else
            options.unknown = true;
    }
    return options;
}

void printUsage()
{
    QTextStream out(stdout);
    out << "Usage: speechfit-gui [options]\n\n"
           "  (no options)     the window\n"
           "  --status         one line: chains, preset, routing\n"
           "  --json           the same state as JSON, for scripts\n"
           "  --shot FILE      render the window offscreen to FILE and exit\n"
           "  --shot-user FILE the same, with the user-preset editor open\n"
           "  --log            open with the command log showing\n"
           "  --ctl PATH       speechfit-ctl to use instead of the installed one\n"
           "  --bin PATH       speechfit to use instead of the installed one\n"
           "  --help, --version\n";
    out.flush();
}

QString stateLine(const Ctl &ctl)
{
    QStringList chains;
    if (ctl.sinkInstalled())
        chains << QStringLiteral("output");
    if (ctl.micInstalled())
        chains << QStringLiteral("mic");
    return QStringLiteral("%1 · preset %2 · routed %3 · default %4")
        .arg(chains.isEmpty() ? QStringLiteral("chain off") : chains.join(QLatin1Char('+')),
             ctl.preset(), ctl.routed() ? QStringLiteral("yes") : QStringLiteral("no"),
             ctl.defaultSink().isEmpty() ? QStringLiteral("(none)") : ctl.defaultSink());
}

int runStatus(int argc, char *argv[], const Options &options, bool json)
{
    // The one-shot modes own their QCoreApplication: without one, a QProcess has
    // no event dispatcher and the wait below would never be woken.
    QCoreApplication app(argc, argv);
    Ctl ctl(options.ctlPath, options.binPath);

    // The window reads its state in the background so that a wedged session
    // cannot freeze it. A one-shot command has to wait for that same read, or it
    // prints the state of a Ctl that has not read anything yet.
    if (ctl.scanning()) {
        QEventLoop loop;
        QObject::connect(&ctl, &Ctl::changed, &loop, [&ctl, &loop]() {
            if (!ctl.scanning())
                loop.quit();
        });
        QTimer::singleShot(15000, &loop, &QEventLoop::quit);
        loop.exec();
    }

    QTextStream out(stdout);
    if (!json) {
        out << stateLine(ctl) << '\n';
        if (!ctl.binaryPresent())
            out << "speechfit binary missing — run `make install` in the repo\n";
        out.flush();
        return 0;
    }

    QJsonObject object;
    object.insert(QStringLiteral("plugin"), ctl.pluginPath());
    object.insert(QStringLiteral("pluginPresent"), ctl.pluginPresent());
    object.insert(QStringLiteral("binary"), ctl.binary());
    object.insert(QStringLiteral("binaryPresent"), ctl.binaryPresent());
    object.insert(QStringLiteral("sinkInstalled"), ctl.sinkInstalled());
    object.insert(QStringLiteral("micInstalled"), ctl.micInstalled());
    object.insert(QStringLiteral("preset"), ctl.preset());
    object.insert(QStringLiteral("routed"), ctl.routed());
    object.insert(QStringLiteral("defaultSink"), ctl.defaultSink());
    object.insert(QStringLiteral("nodes"), ctl.nodes());
    object.insert(QStringLiteral("params"), ctl.params());

    // The same verdict the window shows, for a terminal: which preset the chain is
    // running against the config file on disk.
    Meter meter;
    object.insert(QStringLiteral("meterPath"), meter.path());
    object.insert(QStringLiteral("meterState"), meter.state());
    object.insert(QStringLiteral("configPath"), meter.configPath());
    object.insert(QStringLiteral("configPresent"), meter.configPresent());
    object.insert(QStringLiteral("configCompared"), meter.configCompared());
    object.insert(QStringLiteral("configMatches"), meter.configMatches());
    object.insert(QStringLiteral("configDetail"), meter.configDetail());

    QJsonArray presets;
    for (const QVariant &entry : ctl.presets()) {
        const QVariantMap row = entry.toMap();
        QJsonObject preset;
        preset.insert(QStringLiteral("name"), row.value(QStringLiteral("name")).toString());
        preset.insert(QStringLiteral("summary"), row.value(QStringLiteral("summary")).toString());
        presets.append(preset);
    }
    object.insert(QStringLiteral("presets"), presets);
    out << QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Indented));
    out.flush();
    return 0;
}

// One window per user session: a second launch raises the first instead of
// stacking an identical window, and writes the request to a socket we own.
QString instanceSocketPath()
{
    const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtime.isEmpty())
        return {};
    return runtime + QStringLiteral("/speechfit-gui-%1.sock").arg(QString::number(::getuid()));
}

bool raiseRunningInstance(const QString &path)
{
    QLocalSocket socket;
    socket.connectToServer(path);
    if (!socket.waitForConnected(300))
        return false;
    socket.write("raise\n");
    socket.flush();
    socket.waitForBytesWritten(300);
    socket.disconnectFromServer();
    return true;
}

}  // namespace

int main(int argc, char *argv[])
{
    const Options options = parseOptions(argc, argv);

    // Every non-window mode builds a QCoreApplication: a QGuiApplication with no
    // display aborts inside its own constructor, before anything can explain why.
    if (options.help || options.unknown) {
        QCoreApplication app(argc, argv);
        // stderr first: two separate QTextStream statics flush at destruction in
        // reverse order, so the error would otherwise land after the usage blurb.
        if (options.unknown)
            QTextStream(stderr) << "speechfit-gui: unknown argument\n";
        QTextStream(stderr).flush();
        printUsage();
        return options.unknown ? 2 : 0;
    }
    if (options.version) {
        QCoreApplication app(argc, argv);
        QTextStream(stdout) << "speechfit-gui " << SPEECHFIT_GUI_VERSION << '\n';
        return 0;
    }
    if (options.status || options.json)
        return runStatus(argc, argv, options, options.json);

    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("speechfit-gui"));
    QGuiApplication::setApplicationVersion(QStringLiteral(SPEECHFIT_GUI_VERSION));
    // Matches the .desktop file, the icon, and the Hyprland window class.
    app.setDesktopFileName(QStringLiteral("speechfit-gui"));

    // --shot renders offscreen: it must never raise or create the user's own
    // window, so the socket is left alone in that mode.
    const QString socketPath = instanceSocketPath();
    QLocalServer server;
    if (options.shotPath.isEmpty() && !socketPath.isEmpty()) {
        if (server.listen(socketPath)) {
            QObject::connect(&server, &QLocalServer::newConnection, &app, [&server, &app]() {
                while (QLocalSocket *socket = server.nextPendingConnection()) {
                    QObject::connect(socket, &QLocalSocket::disconnected, socket,
                                     &QLocalSocket::deleteLater);
                    QObject::connect(socket, &QLocalSocket::readyRead, socket,
                                     [&app, socket]() {
                                         socket->readAll();
                                         socket->disconnectFromServer();
                                         for (QObject *root : app.topLevelWindows()) {
                                             if (auto *window = qobject_cast<QQuickWindow *>(root)) {
                                                 window->show();
                                                 window->raise();
                                                 window->requestActivate();
                                             }
                                         }
                                     });
                }
            });
        } else if (raiseRunningInstance(socketPath)) {
            return 0;
        } else {
            QLocalServer::removeServer(socketPath);
            server.listen(socketPath);
        }
    }

    Theme theme;
    Ctl ctl(options.ctlPath, options.binPath);
    // Where the plugin publishes what the chain is doing; the window only reads
    // it, so a missing file is a state, not an error.
    Meter meter;

    QQmlApplicationEngine engine;
    // A QML file that fails to load exits 1 with no output; say what happened.
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, &app,
                     [](const QList<QQmlError> &warnings) {
                         for (const QQmlError &warning : warnings)
                             QTextStream(stderr) << "qml: " << warning.toString() << '\n';
                     });
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
    engine.rootContext()->setContextProperty(QStringLiteral("ctl"), &ctl);
    engine.rootContext()->setContextProperty(QStringLiteral("meter"), &meter);
    engine.rootContext()->setContextProperty(QStringLiteral("initialShowLog"), options.showLog);
    engine.loadFromModule("SpeechFit", "Main");
    if (engine.rootObjects().isEmpty()) {
        QTextStream(stderr) << "error: the window failed to load (see the QML errors above)\n";
        return 1;
    }

    if (!options.shotPath.isEmpty()) {
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
        window->setVisible(true);
        if (options.shotUser) {
            QTimer::singleShot(400, window, [window]() {
                QMetaObject::invokeMethod(window, "openUserEditor");
            });
        }
        QTimer::singleShot(1500, &app, [window, shot = options.shotPath]() {
            const bool saved = window->grabWindow().save(shot);
            QTextStream(stderr) << (saved ? "saved " : "could not save ") << shot << '\n';
            QGuiApplication::quit();
        });
    }

    return app.exec();
}
