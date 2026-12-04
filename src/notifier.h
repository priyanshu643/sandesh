#pragma once

#include <QHash>
#include <QObject>

// Desktop notifications through org.freedesktop.Notifications, which the
// Omarchy shell serves. Clicking one runs "sandesh --open <peer>", the way
// Omarchy's own notifications run commands, which brings this window to that
// chat. A new message from someone replaces their previous card.
class Notifier : public QObject {
    Q_OBJECT

public:
    explicit Notifier(QObject *parent = nullptr);

    void show(const QString &key, const QString &summary, const QString &body, const QString &glyph,
              const QString &peer);
    void dismiss(const QString &key);

signals:
    void activated(const QString &peer);

private slots:
    void actionInvoked(uint id, const QString &action);
    void closed(uint id, uint reason);

private:
    QHash<QString, uint> m_ids;
    QHash<uint, QString> m_peers;
};
