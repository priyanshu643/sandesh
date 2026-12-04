// Sandesh — chat and send files to people on the same Wi-Fi, no internet needed.

#include <QCommandLineParser>
#include <QCryptographicHash>
#include <QDir>
#include <QGuiApplication>
#include <QIcon>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include "attach.h"
#include "backend.h"
#include "background.h"
#include "identity.h"
#include "portalfilepicker.h"
#include "theme.h"
#include "translator.h"
#include "updater.h"

static quint16 portFromEnvironment(const char *name, quint16 fallback) {
    bool ok = false;
    const int value = qEnvironmentVariableIntValue(name, &ok);
    return ok && value >= 0 && value <= 65535 ? quint16(value) : fallback;
}

// Brings the window forward. Wayland won't let an app steal focus, so on
// Hyprland ask the compositor directly.
static void raise(QQuickWindow *window) {
    if (!window)
        return;
    window->show();
    window->raise();
    window->requestActivate();
    // A window that was hidden needs a moment to be mapped again first.
    if (!qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE"))
        QTimer::singleShot(200, [] {
            QProcess::startDetached("hyprctl", {"dispatch", QStringLiteral("hl.dsp.focus({ window = \"pid:%1\" })")
                                                                .arg(QCoreApplication::applicationPid())});
        });
}

int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    app.setApplicationName("sandesh");
    app.setApplicationVersion(SANDESH_VERSION);

    // Matches the window to its .desktop file (named after the app ID), so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon.
    app.setDesktopFileName(SANDESH_APP_ID);
    app.setWindowIcon(QIcon::fromTheme(SANDESH_APP_ID));

    QCommandLineParser parser;
    parser.setApplicationDescription("Chat and send files to people on the same Wi-Fi.");
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption openOption("open", "Open the chat with this person.", "id");
    parser.addOption(openOption);
    const QCommandLineOption backgroundOption("background", "Start without showing the window.");
    parser.addOption(backgroundOption);
    const QCommandLineOption quitOption("quit", "Quit the Sandesh that is running.");
    parser.addOption(quitOption);
    const QCommandLineOption attachOption("attach", "Show someone's terminal you've been given (used internally).", "id");
    parser.addOption(attachOption);
    parser.process(app);

    // One Sandesh per data folder: a second launch (a notification click, the
    // launcher) hands its request to the running one and exits.
    const QString dataDirectory = Identity::defaultDataDirectory();
    QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtime.isEmpty())
        runtime = QDir::tempPath();
    const QString socketPath = runtime + "/sandesh-" +
        QCryptographicHash::hash(dataDirectory.toUtf8(), QCryptographicHash::Sha1).toHex().left(12) + ".sock";
    // A terminal window for someone else's computer: no window of our own.
    if (parser.isSet(attachOption))
        return runAttach(socketPath, parser.value(attachOption));

    const QByteArray request = parser.isSet(quitOption)       ? QByteArray("quit\n")
                               : parser.isSet(openOption)     ? "open " + parser.value(openOption).toUtf8() + "\n"
                               : parser.isSet(backgroundOption) ? QByteArray("stay\n")
                                                              : QByteArray("raise\n");
    {
        QLocalSocket probe;
        probe.connectToServer(socketPath);
        if (probe.waitForConnected(300)) {
            probe.write(request);
            probe.waitForBytesWritten(1000);
            probe.disconnectFromServer();
            return 0;
        }
    }
    if (parser.isSet(quitOption))
        return 0;

    // Closing the window only hides it, so messages, calls and files keep
    // arriving. Ctrl+Q (or "sandesh --quit") really quits.
    app.setQuitOnLastWindowClosed(false);

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    PortalFilePicker picker;
    Backend::Options options;
    options.dataDirectory = dataDirectory;
    options.downloadDirectory = qEnvironmentVariable("SANDESH_DOWNLOADS");
    options.discoveryPort = portFromEnvironment("SANDESH_DISCOVERY_PORT", Protocol::DefaultPort);
    if (qEnvironmentVariableIsSet("SANDESH_PORT"))
        options.ports = {portFromEnvironment("SANDESH_PORT", 0)};
    Backend backend(options, &picker);
    backend.start();

    Updater updater(SANDESH_VERSION, dataDirectory + "/update.json");
    QObject::connect(&updater, &Updater::found, &backend, &Backend::announceUpdate);
    updater.start();

    Background background(dataDirectory + "/background.json", !qEnvironmentVariableIsSet("SANDESH_HOME"));
    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("updater", &updater);
    engine.rootContext()->setContextProperty("keepAlive", &background);
    engine.rootContext()->setContextProperty("startHidden", parser.isSet(backgroundOption));
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());

    QLocalServer::removeServer(socketPath);
    QLocalServer server;
    server.listen(socketPath);
    QObject::connect(&server, &QLocalServer::newConnection, &server, [&server, &backend] {
        QLocalSocket *client = server.nextPendingConnection();
        QObject::connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);
        QObject::connect(client, &QLocalSocket::readyRead, client, [client, &backend] {
            while (client->canReadLine()) {
                const QString line = QString::fromUtf8(client->readLine(256)).trimmed();
                if (line.startsWith("attach ")) {
                    // From here on it's a terminal window's keys and output.
                    QObject::disconnect(client, &QLocalSocket::readyRead, client, nullptr);
                    backend.attachTerminal(line.mid(7), client);
                    return;
                }
                if (line.startsWith("open "))
                    backend.open(line.mid(5));
                else if (line == "quit")
                    QCoreApplication::quit();
                else if (line == "stay")
                    continue;
                else
                    emit backend.raiseRequested();
            }
        });
    });
    QObject::connect(&backend, &Backend::raiseRequested, window, [window] { raise(window); });
    if (parser.isSet(openOption))
        backend.open(parser.value(openOption));

    return app.exec();
}
