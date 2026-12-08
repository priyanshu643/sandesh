#include "api.h"

#include "backend.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>
#include <QUrlQuery>

namespace {

const char *reason(int status) {
    switch (status) {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 413: return "Payload Too Large";
    default: return "Error";
    }
}

QJsonDocument error(const QString &why) { return QJsonDocument(QJsonObject{{"ok", false}, {"error", why}}); }

} // namespace

Api::Api(Backend *backend, QObject *parent) : QObject(parent), m_backend(backend) {
    connect(&m_server, &QTcpServer::newConnection, this, &Api::accept);
}

bool Api::start(const QString &token, QString *message) {
    m_token = token;
    if (m_server.isListening())
        return true;
    if (!m_server.listen(QHostAddress::LocalHost, Port)) {
        *message = tr("Port %1 is in use, so the API is off").arg(Port);
        return false;
    }
    return true;
}

void Api::stop() {
    m_server.close();
    for (const QPointer<QTcpSocket> &socket : std::as_const(m_streams))
        if (socket)
            socket->disconnectFromHost();
    m_streams.clear();
}

void Api::accept() {
    while (QTcpSocket *socket = m_server.nextPendingConnection()) {
        connect(socket, &QAbstractSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QIODevice::readyRead, this, [this, socket] { read(socket); });
    }
}

// One request per connection: headers, then a body of Content-Length bytes.
void Api::read(QTcpSocket *socket) {
    QByteArray data = socket->property("data").toByteArray() + socket->readAll();
    if (data.size() > 2 * 1024 * 1024) {
        respond(socket, 413, error("too big"));
        return;
    }
    socket->setProperty("data", data);
    const qsizetype end = data.indexOf("\r\n\r\n");
    if (end < 0)
        return;
    const QList<QByteArray> lines = data.left(end).split('\n');
    const QList<QByteArray> request = lines.value(0).trimmed().split(' ');
    if (request.size() < 2) {
        respond(socket, 400, error("bad request"));
        return;
    }
    qsizetype length = 0;
    QByteArray authorization;
    for (const QByteArray &raw : lines.mid(1)) {
        const QByteArray header = raw.trimmed();
        const qsizetype colon = header.indexOf(':');
        if (colon < 0)
            continue;
        const QByteArray name = header.left(colon).trimmed().toLower();
        const QByteArray value = header.mid(colon + 1).trimmed();
        if (name == "content-length")
            length = value.toLongLong();
        else if (name == "authorization")
            authorization = value;
    }
    if (data.size() < end + 4 + length)
        return;
    socket->setProperty("data", QByteArray());
    socket->disconnect(this);
    if (m_token.isEmpty() || authorization != "Bearer " + m_token.toUtf8()) {
        respond(socket, 401, error("send the token from Sandesh → Connections as: Authorization: Bearer <token>"));
        return;
    }
    handle(socket, request[0], QString::fromUtf8(request[1]), data.mid(end + 4, length));
}

void Api::respond(QTcpSocket *socket, int status, const QJsonDocument &body) {
    const QByteArray json = body.toJson(QJsonDocument::Compact);
    socket->write("HTTP/1.1 " + QByteArray::number(status) + " " + reason(status) +
                  "\r\nContent-Type: application/json\r\nContent-Length: " + QByteArray::number(json.size()) +
                  "\r\nConnection: close\r\n\r\n" + json);
    socket->disconnectFromHost();
}

void Api::handle(QTcpSocket *socket, const QByteArray &method, const QString &target, const QByteArray &body) {
    const QUrl url(target);
    const QString path = url.path();
    const QUrlQuery query(url);
    const QJsonObject json = QJsonDocument::fromJson(body).object();

    if (path == "/v1/peers" && method == "GET") {
        respond(socket, 200, QJsonDocument(QJsonObject{{"ok", true}, {"peers", m_backend->apiPeers()}}));
    } else if (path == "/v1/messages" && method == "GET") {
        const QString chat = m_backend->apiChat(query.queryItemValue("chat", QUrl::FullyDecoded));
        if (chat.isEmpty())
            return respond(socket, 404, error("no such person or group"));
        const int limit = qBound(1, query.queryItemValue("limit").toInt() ?: 50, 1000);
        respond(socket, 200, QJsonDocument(QJsonObject{{"ok", true}, {"chat", chat}, {"messages", m_backend->apiMessages(chat, limit)}}));
    } else if (path == "/v1/send" && method == "POST") {
        const QString chat = m_backend->apiChat(json.value("to").toString());
        if (chat.isEmpty())
            return respond(socket, 404, error("no such person or group"));
        QString id;
        const QString problem = m_backend->apiSend(chat, json.value("text").toString(), &id);
        if (!problem.isEmpty())
            return respond(socket, 400, error(problem));
        respond(socket, 200, QJsonDocument(QJsonObject{{"ok", true}, {"chat", chat}, {"id", id}}));
    } else if (path == "/v1/files" && method == "POST") {
        const QString chat = m_backend->apiChat(json.value("to").toString());
        if (chat.isEmpty())
            return respond(socket, 404, error("no such person or group"));
        QStringList paths;
        for (const QJsonValue &v : json.value("paths").toArray())
            paths.append(v.toString());
        const QString problem = m_backend->apiSendFiles(chat, paths);
        if (!problem.isEmpty())
            return respond(socket, 400, error(problem));
        respond(socket, 200, QJsonDocument(QJsonObject{{"ok", true}, {"chat", chat}}));
    } else if (path == "/v1/events" && method == "GET") {
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-cache\r\n"
                      "Connection: keep-alive\r\n\r\n: connected\n\n");
        m_streams.append(socket);
    } else {
        respond(socket, 404, error("see the list of endpoints in the README"));
    }
}

void Api::publish(const QJsonObject &event) {
    const QByteArray line = "data: " + QJsonDocument(event).toJson(QJsonDocument::Compact) + "\n\n";
    for (qsizetype i = m_streams.size() - 1; i >= 0; --i) {
        if (!m_streams[i] || m_streams[i]->state() != QAbstractSocket::ConnectedState)
            m_streams.removeAt(i);
        else
            m_streams[i]->write(line);
    }
}
