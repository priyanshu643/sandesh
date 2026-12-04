#pragma once

#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QHostAddress>
#include <QJsonObject>
#include <QList>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QTcpServer>
#include <QThread>
#include <QTimer>

#include "protocol.h"
#include "speedmeter.h"

// The files we've offered, readable from the threads that serve them.
class OfferRegistry {
public:
    struct Offer {
        QString peer;
        QList<Protocol::Entry> entries;
        QStringList sources;
    };

    void add(const QString &id, const Offer &offer);
    void remove(const QString &id);
    bool contains(const QString &id) const;
    bool find(const QString &id, Offer *offer) const;

private:
    mutable QMutex m_mutex;
    QHash<QString, Offer> m_offers;
};

class Listener : public QTcpServer {
    Q_OBJECT
signals:
    void socketReady(qintptr descriptor);

protected:
    void incomingConnection(qintptr descriptor) override { emit socketReady(descriptor); }
};

// One incoming connection, on its own thread so a 100 GB upload never stalls
// the window. It either carries chat envelopes (acknowledged one by one) or,
// after a "get", streams the offered files.
class InboundSession : public QObject {
    Q_OBJECT

public:
    InboundSession(qintptr descriptor, const QSslConfiguration &tls, OfferRegistry *registry);

public slots:
    void start();
    void stop();

signals:
    void envelope(const QString &peer, const QString &name, const QHostAddress &address, quint16 port,
                  const QJsonObject &object);
    void serveProgress(const QString &offer, qint64 done, double speed);
    void serveFinished(const QString &offer, bool ok, const QString &error);
    void mediaFrame(const QString &peer, const QString &call, int type, const QByteArray &data);
    void mediaClosed(const QString &peer, const QString &call);
    void closed();

private:
    void readLines();
    void readMedia();
    void handle(const QJsonObject &object);
    void beginServe(const QJsonObject &object);
    void pump();
    void tick();
    void fail(const QString &error);
    void finish();
    qint64 served() const;

    qintptr m_descriptor;
    QSslConfiguration m_tls;
    OfferRegistry *m_registry;
    QSslSocket *m_socket = nullptr;
    QString m_peer, m_name;
    quint16 m_port = 0;
    bool m_hello = false;
    bool m_finished = false;

    bool m_serving = false;
    QString m_call;   // set once this connection carries a call's audio and video
    QString m_offer;
    OfferRegistry::Offer m_data;
    int m_index = 0;
    qint64 m_offset = 0, m_base = 0, m_queued = 0;
    QFile m_file;
    QByteArray m_buffer;
    QTimer *m_ticker = nullptr;
    QElapsedTimer m_clock;
    SpeedMeter m_meter;
    QString m_error;
};

// Delivers chat envelopes to peers over one TLS connection each, and accepts
// every incoming connection into an InboundSession thread.
class Link : public QObject {
    Q_OBJECT

public:
    Link(const QSslConfiguration &tls, const QString &id, OfferRegistry *registry, QObject *parent = nullptr);
    ~Link() override;

    bool listen(const QList<quint16> &ports, QString *error);
    quint16 port() const { return m_server.serverPort(); }
    void setName(const QString &name) { m_name = name; }

    void setAddress(const QString &peer, const QHostAddress &address, quint16 port);
    void forget(const QString &peer);
    bool hasAddress(const QString &peer) const { return m_addresses.contains(peer); }
    QHostAddress address(const QString &peer) const { return m_addresses.value(peer).first; }
    quint16 peerPort(const QString &peer) const { return m_addresses.value(peer).second; }

    // Queues an envelope; if it has an "id", the peer acknowledges it and
    // delivered() fires. Returns false when the peer's address isn't known.
    bool send(const QString &peer, const QJsonObject &envelope);
    bool isQueued(const QString &peer, const QString &id) const;

signals:
    void received(const QString &peer, const QString &name, const QHostAddress &address, quint16 port,
                  const QJsonObject &envelope);
    void delivered(const QString &peer, const QString &id);
    void serveProgress(const QString &offer, qint64 done, double speed);
    void serveFinished(const QString &offer, bool ok, const QString &error);
    void mediaFrame(const QString &peer, const QString &call, int type, const QByteArray &data);
    void mediaClosed(const QString &peer, const QString &call);

private:
    struct Outbound {
        QSslSocket *socket = nullptr;
        bool ready = false;
        QList<QJsonObject> queue;
        QHash<QString, qint64> waiting;   // id -> when it was queued
    };

    void accept(qintptr descriptor);
    void connectTo(const QString &peer, Outbound *out);
    void drop(const QString &peer);
    void checkTimeouts();

    QSslConfiguration m_tls;
    QString m_id, m_name;
    OfferRegistry *m_registry;
    Listener m_server;
    QHash<QString, QPair<QHostAddress, quint16>> m_addresses;
    QHash<QString, Outbound *> m_out;
    QList<QPointer<QThread>> m_threads;
    QTimer m_timeouts;
};
