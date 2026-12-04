#include "portalfilepicker.h"

#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusObjectPath>
#include <QUrl>

static const char *Service = "org.freedesktop.portal.Desktop";

PortalFilePicker::PortalFilePicker(QObject *parent) : FilePicker(parent) {}

void PortalFilePicker::open(bool folders, const QString &title) {
    release();
    auto bus = QDBusConnection::sessionBus();
    // Subscribe to the request's Response before asking, at the path the
    // portal will use, so a fast answer can't be missed.
    const QString token = QStringLiteral("sandesh%1").arg(++m_counter);
    QString sender = bus.baseService().mid(1);
    sender.replace('.', '_');
    m_request = QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
    bus.connect(Service, m_request, "org.freedesktop.portal.Request", "Response", this,
                SLOT(response(uint,QVariantMap)));

    QDBusMessage message = QDBusMessage::createMethodCall(Service, "/org/freedesktop/portal/desktop",
                                                          "org.freedesktop.portal.FileChooser", "OpenFile");
    const QVariantMap options{{"handle_token", token}, {"multiple", true}, {"directory", folders}, {"modal", true}};
    message << QString() << title << options;
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(message), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        watcher->deleteLater();
        if (reply.isError()) {
            release();
            emit failed(QCoreApplication::translate("Sandesh", "The file chooser isn't available: %1")
                            .arg(reply.error().message()));
        }
    });
}

void PortalFilePicker::response(uint code, const QVariantMap &results) {
    release();
    if (code != 0)
        return; // cancelled
    QStringList uris;
    const QVariant value = results.value("uris");
    if (value.canConvert<QDBusArgument>())
        value.value<QDBusArgument>() >> uris;
    else
        uris = value.toStringList();
    QStringList paths;
    for (const QString &uri : uris) {
        const QUrl url(uri);
        if (url.isLocalFile())
            paths.append(url.toLocalFile());
    }
    if (!paths.isEmpty())
        emit picked(paths);
}

void PortalFilePicker::release() {
    if (m_request.isEmpty())
        return;
    QDBusConnection::sessionBus().disconnect(Service, m_request, "org.freedesktop.portal.Request", "Response", this,
                                             SLOT(response(uint,QVariantMap)));
    m_request.clear();
}
