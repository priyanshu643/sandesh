#pragma once

#include <QJsonObject>
#include <QList>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>

class Backend;

// A small HTTP API on 127.0.0.1 for your own scripts, bots and tools. Every
// request needs the token from Connections (Authorization: Bearer <token>).
//
//   GET  /v1/peers                         people and groups, and who's online
//   GET  /v1/messages?chat=<name|id>&limit=50
//   POST /v1/send   {"to": "<name|id>", "text": "..."}
//   POST /v1/files  {"to": "<name|id>", "paths": ["/home/me/file.pdf"]}
//   GET  /v1/events                        a stream (Server-Sent Events) of
//                                          messages as they arrive
class Api : public QObject {
    Q_OBJECT

public:
    static constexpr quint16 Port = 53380;

    Api(Backend *backend, QObject *parent = nullptr);
    bool start(const QString &token, QString *error);
    void stop();
    bool running() const { return m_server.isListening(); }
    void publish(const QJsonObject &event);

private:
    void accept();
    void read(QTcpSocket *socket);
    void respond(QTcpSocket *socket, int status, const QJsonDocument &body);
    void handle(QTcpSocket *socket, const QByteArray &method, const QString &path, const QByteArray &body);

    Backend *m_backend;
    QTcpServer m_server;
    QString m_token;
    QList<QPointer<QTcpSocket>> m_streams;
};
