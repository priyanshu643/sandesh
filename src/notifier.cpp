#include "notifier.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QJsonArray>
#include <QJsonDocument>

static const char *Service = "org.freedesktop.Notifications";
static const char *Path = "/org/freedesktop/Notifications";

Notifier::Notifier(QObject *parent) : QObject(parent) {
    auto bus = QDBusConnection::sessionBus();
    bus.connect(Service, Path, Service, "ActionInvoked", this, SLOT(actionInvoked(uint,QString)));
    bus.connect(Service, Path, Service, "NotificationClosed", this, SLOT(closed(uint,uint)));
}

void Notifier::show(const QString &key, const QString &summary, const QString &body, const QString &glyph,
                    const QString &peer) {
    // The shell runs this on the host, so from inside Flatpak it has to go
    // through `flatpak run`.
    const QString flatpak = qEnvironmentVariable("FLATPAK_ID");
    const QStringList argv = flatpak.isEmpty()
        ? QStringList{QCoreApplication::applicationFilePath(), "--open", peer}
        : QStringList{"flatpak", "run", flatpak, "--open", peer};
    QVariantMap hints{
        {"urgency", QVariant::fromValue<uchar>(1)},
        {"desktop-entry", QStringLiteral(SANDESH_APP_ID)},
        {"omarchy-glyph", glyph},
        {"omarchy-exec-argv", QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(argv)).toJson(QJsonDocument::Compact))},
    };
    QDBusMessage message = QDBusMessage::createMethodCall(Service, Path, Service, "Notify");
    message << QStringLiteral("Sandesh") << m_ids.value(key, 0u) << QStringLiteral(SANDESH_APP_ID) << summary
            << body.left(300) << QStringList{"default", QCoreApplication::translate("Sandesh", "Open")} << hints
            << int(-1);
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, key, peer] {
        QDBusPendingReply<uint> reply = *watcher;
        if (!reply.isError()) {
            m_ids.insert(key, reply.value());
            m_peers.insert(reply.value(), peer);
        }
        watcher->deleteLater();
    });
}

void Notifier::dismiss(const QString &key) {
    const uint id = m_ids.take(key);
    if (!id)
        return;
    QDBusMessage message = QDBusMessage::createMethodCall(Service, Path, Service, "CloseNotification");
    message << id;
    QDBusConnection::sessionBus().asyncCall(message);
}

void Notifier::actionInvoked(uint id, const QString &) {
    if (m_peers.contains(id))
        emit activated(m_peers.value(id));
}

void Notifier::closed(uint id, uint) {
    const QString peer = m_peers.take(id);
    for (auto it = m_ids.begin(); it != m_ids.end(); ++it)
        if (it.value() == id) {
            m_ids.erase(it);
            break;
        }
}
