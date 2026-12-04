#pragma once

#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QHostAddress>
#include <QImage>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSslConfiguration>
#include <QTimer>
#include <QVideoSink>
#include <functional>

class MediaStream;
class QLocalSocket;
class QSocketNotifier;
class ScreenGrab;
class VirtualInput;

// Seeing, controlling, or opening a terminal on a friend's computer, only
// ever after they press Allow, and only until either of you ends it. The
// one being helped sees a red bar saying who has access, with Stop.
//
//   remote     asker -> host   {remote, what: screen|control|terminal}
//   remote-ok  host -> asker   {remote}
//   remote-no  host -> asker   {remote}
//   remote-end either way      {remote}
//
// Then over media connections (the same frames as calls and streams):
//   2 = a picture of the host's screen         (host -> asker)
//   4 = a mouse or key event, as JSON           (asker -> host)
//   5 = terminal bytes                          (both ways)
//   6 = the terminal's size, {cols, rows}       (asker -> host)
class Remote : public QObject {
    Q_OBJECT
    // Asking: idle, asking, open.
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString what READ what NOTIFY changed)
    Q_PROPERTY(QString peerName READ peerName NOTIFY changed)
    Q_PROPERTY(bool picture READ picture NOTIFY changed)
    // Being helped: what they asked for, and what they have now.
    Q_PROPERTY(QString request READ request NOTIFY changed)
    Q_PROPERTY(QString requestName READ requestName NOTIFY changed)
    Q_PROPERTY(QString hosting READ hosting NOTIFY changed)
    Q_PROPERTY(QString guestName READ guestName NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(bool terminalAvailable READ terminalAvailable CONSTANT)
    Q_PROPERTY(bool controlAvailable READ controlAvailable CONSTANT)

public:
    enum Frame { Picture = 2, Input = 4, Terminal = 5, Resize = 6 };

    struct Hooks {
        std::function<bool(const QString &peer, const QJsonObject &envelope)> send;
        std::function<bool(const QString &peer, QHostAddress *address, quint16 *port)> address;
        std::function<QString(const QString &peer)> name;
        std::function<QString()> myName;
        std::function<quint16()> myPort;
        std::function<void(const QString &peer, const QString &what)> asked;
    };

    Remote(const QSslConfiguration &tls, const Hooks &hooks, QObject *parent = nullptr);
    ~Remote() override;
    void setTls(const QSslConfiguration &tls) { m_tls = tls; }

    QString state() const { return m_state; }
    QString what() const { return m_what; }
    QString peerName() const { return m_peer.isEmpty() ? QString() : m_hooks.name(m_peer); }
    bool picture() const { return m_picture; }
    QString request() const { return m_request.what; }
    QString requestName() const { return m_request.peer.isEmpty() ? QString() : m_hooks.name(m_request.peer); }
    QString hosting() const { return m_hosting; }
    QString guestName() const { return m_guest.isEmpty() ? QString() : m_hooks.name(m_guest); }
    QString message() const { return m_message; }
    QString sessionId() const { return m_id; }
    static bool terminalAvailable();
    static bool controlAvailable();

    // Asking.
    Q_INVOKABLE void ask(const QString &peer, const QString &what);
    Q_INVOKABLE void end();
    Q_INVOKABLE void setSink(QObject *sink);
    Q_INVOKABLE void pointer(qreal x, qreal y);
    Q_INVOKABLE void button(int which, bool down);
    Q_INVOKABLE void scroll(qreal notches);
    Q_INVOKABLE void key(int key, int modifiers, const QString &text);
    // Being helped.
    Q_INVOKABLE void allow();
    Q_INVOKABLE void deny();
    Q_INVOKABLE void stopHosting();
    Q_INVOKABLE void dismissMessage();

    // The terminal window this computer opened, once it's connected.
    void attach(const QString &id, QLocalSocket *socket);

    void signal(const QString &peer, const QJsonObject &envelope);
    void frame(const QString &peer, const QString &id, int type, const QByteArray &data);
    void mediaClosed(const QString &peer, const QString &id);
    void peerGone(const QString &peer);

signals:
    void changed();

private:
    struct Request {
        QString id, peer, what;
    };

    void finishAsking(const QString &message, bool tell);
    void finishHosting(const QString &message, bool tell);
    void openTerminalWindow();
    void sendInput(const QJsonObject &event);
    void hostInput(const QByteArray &data);
    void startShell();
    void readShell();
    void resizeShell(const QByteArray &data);
    void readAttached();
    void picture(const QImage &image);
    MediaStream *openStream(const QString &peer, const QString &id);

    QSslConfiguration m_tls;
    Hooks m_hooks;
    QString m_message;

    // Asking.
    QString m_state = "idle";
    QString m_id, m_peer, m_what;
    bool m_picture = false;
    MediaStream *m_toHost = nullptr;
    QPointer<QVideoSink> m_sink;
    QPointer<QLocalSocket> m_attached;
    QByteArray m_attachBuffer;   // their terminal's output, until the window connects
    QByteArray m_attachIn;
    QTimer m_askTimeout;
    QTimer m_moveTimer;
    QPointF m_move{-1, -1};

    // Being helped.
    Request m_request;
    QTimer m_requestTimeout;
    QString m_hostId, m_guest, m_hosting;
    MediaStream *m_toGuest = nullptr;
    ScreenGrab *m_grab = nullptr;
    VirtualInput *m_input = nullptr;
    QFutureWatcher<QByteArray> m_encoder;
    QImage m_nextPicture;
    bool m_encoding = false;
    int m_shell = -1;      // the terminal's pty
    qint64 m_shellPid = 0;
    QSocketNotifier *m_shellNotifier = nullptr;
};
