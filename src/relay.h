#pragma once

#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QPointer>
#include <QSslSocket>
#include <QTcpServer>
#include <QTimer>

#include "connections.h"

// Reaching people on other networks through a relay server (relay/). One
// connection stays open to say who's online. Everyone online there gets a
// small local listener ("bridge") on 127.0.0.1: connecting to it asks the
// relay to join us to that person, and then the bytes go both ways. So the
// rest of Sandesh treats them like anyone else at 127.0.0.1:<bridge port>,
// and its own TLS still runs end to end, through the relay. Their
// connections to us arrive the same way, on our own listening port.
class RelayClient : public QObject {
    Q_OBJECT

public:
    RelayClient(const QString &id, QObject *parent = nullptr);
    ~RelayClient() override;

    void configure(const Connections::RelayInfo &info, bool on);
    void setName(const QString &name);
    void setLocalPort(quint16 port) { m_localPort = port; }
    bool knows(const QString &peer) const { return m_bridges.contains(peer); }
    quint16 bridgePort(const QString &peer) const;
    QString nameOf(const QString &peer) const;

signals:
    void seen(const QString &id, const QString &name, const QHostAddress &address, quint16 port);
    void gone(const QString &id);
    void statusChanged(const QString &status);

private:
    struct Bridge {
        QTcpServer *server = nullptr;
        QString name;
    };

    QSslSocket *open(const QJsonObject &hello);
    void start();
    void stop(const QString &status);
    void controlRead();
    void controlLost();
    void online(const QString &peer, const QString &name);
    void offline(const QString &peer);
    void outgoing(const QString &peer, QTcpSocket *local);
    void incoming(const QString &session);
    void sendControl(const QJsonObject &object);
    void updateStatus();

    QString m_id;
    QString m_name;
    quint16 m_localPort = 0;
    Connections::RelayInfo m_info;
    bool m_on = false;
    bool m_registered = false;
    QPointer<QSslSocket> m_control;
    QHash<QString, Bridge> m_bridges;
    QTimer m_ping;
    QTimer m_retry;
    int m_backoff = 2;
    QString m_problem;
};
