#pragma once

#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QTimer>
#include <QUdpSocket>

// Finds other Sandesh users on the same network. Every two seconds each
// install broadcasts a small beacon with its id, name, and port; a peer that
// goes quiet for seven seconds is gone. Addresses stay in here and in the
// Link: the window only ever shows names.
class Discovery : public QObject {
    Q_OBJECT

public:
    Discovery(const QString &id, quint16 port, QObject *parent = nullptr);

    bool start(QString *error);
    void stop();
    void setName(const QString &name);
    void setTcpPort(quint16 port);
    void announce();

signals:
    void seen(const QString &id, const QString &name, const QHostAddress &address, quint16 port);
    void gone(const QString &id);

private:
    struct Sighting {
        QString name;
        QHostAddress address;
        quint16 port = 0;
        qint64 last = 0;          // heard at all
        qint64 addressLast = 0;   // heard on the chosen address
        int rank = 0;
    };

    static int pathRank(const QHostAddress &address);

    void read();
    void expire();
    QByteArray packet(const QString &type) const;
    void broadcast(const QByteArray &packet);

    QString m_id;
    QString m_name;
    quint16 m_port;
    quint16 m_tcpPort = 0;
    QUdpSocket m_socket;
    QTimer m_beacon;
    QTimer m_expiry;
    QHash<QString, Sighting> m_sightings;
};
