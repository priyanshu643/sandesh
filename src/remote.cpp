#include "remote.h"

#include "live.h"
#include "protocol.h"
#include "screengrab.h"
#include "virtualinput.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QProcess>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QUuid>
#include <QVideoFrame>
#include <QtConcurrent>
#include <QtEndian>

#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <pty.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

static constexpr int PictureWidth = 1600;

static QByteArray framed(int type, const QByteArray &data) {
    QByteArray out(5, Qt::Uninitialized);
    out[0] = char(type);
    qToBigEndian(quint32(data.size()), out.data() + 1);
    return out + data;
}

Remote::Remote(const QSslConfiguration &tls, const Hooks &hooks, QObject *parent)
    : QObject(parent), m_tls(tls), m_hooks(hooks) {
    m_askTimeout.setSingleShot(true);
    connect(&m_askTimeout, &QTimer::timeout, this, [this] {
        if (m_state == "asking")
            finishAsking(tr("%1 didn't answer").arg(peerName()), true);
    });
    m_requestTimeout.setSingleShot(true);
    connect(&m_requestTimeout, &QTimer::timeout, this, &Remote::deny);
    // Mouse moves are sent at most 60 times a second.
    m_moveTimer.setInterval(16);
    connect(&m_moveTimer, &QTimer::timeout, this, [this] {
        if (m_move.x() < 0) {
            m_moveTimer.stop();
            return;
        }
        sendInput({{"k", "move"}, {"x", m_move.x()}, {"y", m_move.y()}});
        m_move = {-1, -1};
    });
    connect(&m_encoder, &QFutureWatcher<QByteArray>::finished, this, [this] {
        m_encoding = false;
        const QByteArray jpeg = m_encoder.result();
        if (m_toGuest && !jpeg.isEmpty())
            m_toGuest->send(Picture, jpeg, 1024 * 1024);
        if (!m_nextPicture.isNull())
            picture(m_nextPicture);
    });
}

Remote::~Remote() {
    finishAsking({}, true);
    finishHosting({}, true);
    m_encoder.waitForFinished();
}

// Inside Flatpak there's no shell of yours to open, and no terminal to open
// one in, so the terminal needs the regular package.
bool Remote::terminalAvailable() { return !qEnvironmentVariableIsSet("FLATPAK_ID"); }
bool Remote::controlAvailable() { return ScreenGrab::available(); }

void Remote::dismissMessage() {
    m_message.clear();
    emit changed();
}

MediaStream *Remote::openStream(const QString &peer, const QString &id) {
    QHostAddress address;
    quint16 port = 0;
    if (!m_hooks.address(peer, &address, &port))
        return nullptr;
    auto *stream = new MediaStream(m_tls, peer, address, port, id,
                                   {{"t", "hello"}, {"name", m_hooks.myName()}, {"port", int(m_hooks.myPort())}}, this);
    return stream;
}

// --- Asking ------------------------------------------------------------------

void Remote::ask(const QString &peer, const QString &what) {
    if (m_state != "idle" || (what != "screen" && what != "control" && what != "terminal"))
        return;
    if (what == "terminal" && !terminalAvailable()) {
        m_message = tr("Opening someone's terminal needs the regular Sandesh package, not the Flatpak");
        emit changed();
        return;
    }
    m_id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_peer = peer;
    m_what = what;
    m_picture = false;
    m_message.clear();
    if (!m_hooks.send(peer, {{"t", "remote"}, {"remote", m_id}, {"what", what}})) {
        m_message = tr("%1 isn't around right now").arg(m_hooks.name(peer));
        m_peer.clear();
        m_id.clear();
        emit changed();
        return;
    }
    m_state = "asking";
    m_askTimeout.start(65000);
    emit changed();
}

void Remote::end() {
    if (m_state != "idle")
        finishAsking({}, true);
}

void Remote::finishAsking(const QString &message, bool tell) {
    if (m_state == "idle")
        return;
    if (tell)
        m_hooks.send(m_peer, {{"t", "remote-end"}, {"remote", m_id}});
    m_askTimeout.stop();
    m_moveTimer.stop();
    if (m_toHost) {
        m_toHost->disconnect(this);
        m_toHost->deleteLater();
        m_toHost = nullptr;
    }
    if (m_attached) {
        m_attached->write(framed(7, message.isEmpty() ? tr("Closed").toUtf8() : message.toUtf8()));
        m_attached->flush();
        m_attached->disconnectFromServer();
        m_attached = nullptr;
    }
    m_attachBuffer.clear();
    m_attachIn.clear();
    if (m_sink)
        m_sink->setVideoFrame({});
    m_state = "idle";
    m_id.clear();
    m_peer.clear();
    m_what.clear();
    m_picture = false;
    m_message = message;
    emit changed();
}

void Remote::setSink(QObject *sink) { m_sink = qobject_cast<QVideoSink *>(sink); }

void Remote::sendInput(const QJsonObject &event) {
    if (m_toHost && m_what == "control")
        m_toHost->send(Input, QJsonDocument(event).toJson(QJsonDocument::Compact));
}

void Remote::pointer(qreal x, qreal y) {
    m_move = {qBound(0.0, x, 1.0), qBound(0.0, y, 1.0)};
    if (!m_moveTimer.isActive()) {
        sendInput({{"k", "move"}, {"x", m_move.x()}, {"y", m_move.y()}});
        m_move = {-1, -1};
        m_moveTimer.start();
    }
}

void Remote::button(int which, bool down) {
    if (m_move.x() >= 0) {
        sendInput({{"k", "move"}, {"x", m_move.x()}, {"y", m_move.y()}});
        m_move = {-1, -1};
    }
    sendInput({{"k", "button"}, {"b", which}, {"down", down}});
}

void Remote::scroll(qreal notches) { sendInput({{"k", "scroll"}, {"dy", notches}}); }

// Keys go across as names wtype understands, or as plain text.
void Remote::key(int key, int modifiers, const QString &text) {
    static const QHash<int, QString> names{
        {Qt::Key_Return, "Return"}, {Qt::Key_Enter, "Return"}, {Qt::Key_Backspace, "BackSpace"},
        {Qt::Key_Tab, "Tab"}, {Qt::Key_Backtab, "Tab"}, {Qt::Key_Escape, "Escape"}, {Qt::Key_Delete, "Delete"},
        {Qt::Key_Insert, "Insert"}, {Qt::Key_Home, "Home"}, {Qt::Key_End, "End"}, {Qt::Key_PageUp, "Prior"},
        {Qt::Key_PageDown, "Next"}, {Qt::Key_Left, "Left"}, {Qt::Key_Right, "Right"}, {Qt::Key_Up, "Up"},
        {Qt::Key_Down, "Down"}, {Qt::Key_Space, "space"},
    };
    if (key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_Meta ||
        key == Qt::Key_Super_L || key == Qt::Key_Super_R || key == Qt::Key_AltGr)
        return;
    QJsonArray mods;
    if (modifiers & Qt::ControlModifier)
        mods.append("ctrl");
    if (modifiers & Qt::AltModifier)
        mods.append("alt");
    if (modifiers & Qt::MetaModifier)
        mods.append("logo");
    QString name = names.value(key);
    if (name.isEmpty() && key >= Qt::Key_F1 && key <= Qt::Key_F12)
        name = QStringLiteral("F%1").arg(key - Qt::Key_F1 + 1);
    if (name.isEmpty() && !mods.isEmpty()) {
        if ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9))
            name = QChar(key).toLower();
    }
    if (!name.isEmpty()) {
        if (modifiers & Qt::ShiftModifier)
            mods.append("shift");
        sendInput({{"k", "key"}, {"name", name}, {"mods", mods}});
    } else if (!text.isEmpty() && text.at(0).isPrint()) {
        sendInput({{"k", "text"}, {"text", text.left(64)}});
    }
}

void Remote::openTerminalWindow() {
    const QString self = QCoreApplication::applicationFilePath();
    // Omarchy opens your terminal with xdg-terminal-exec; otherwise try
    // the usual ones.
    if (QProcess::startDetached("xdg-terminal-exec", {self, "--attach", m_id}))
        return;
    for (const char *terminal : {"alacritty", "kitty", "foot", "ghostty", "konsole", "gnome-terminal", "xterm"})
        if (!QStandardPaths::findExecutable(terminal).isEmpty() &&
            QProcess::startDetached(terminal, {"-e", self, "--attach", m_id}))
            return;
    finishAsking(tr("Couldn't open a terminal window"), true);
}

void Remote::attach(const QString &id, QLocalSocket *socket) {
    if (m_state != "open" || m_what != "terminal" || id != m_id || m_attached) {
        socket->write(framed(7, tr("That terminal has closed").toUtf8()));
        socket->disconnectFromServer();
        return;
    }
    m_attached = socket;
    connect(socket, &QLocalSocket::readyRead, this, &Remote::readAttached);
    connect(socket, &QLocalSocket::disconnected, this, [this, socket] {
        if (m_attached == socket)
            finishAsking({}, true);
    });
    socket->write(framed(Terminal, m_attachBuffer));
    m_attachBuffer.clear();
    readAttached();
}

// From the terminal window: keystrokes and size changes, framed.
void Remote::readAttached() {
    if (!m_attached)
        return;
    m_attachIn.append(m_attached->readAll());
    while (m_attachIn.size() >= 5) {
        const quint32 length = qFromBigEndian<quint32>(m_attachIn.constData() + 1);
        if (length > 1024 * 1024) {
            finishAsking({}, true);
            return;
        }
        if (m_attachIn.size() < 5 + qsizetype(length))
            return;
        const int type = quint8(m_attachIn[0]);
        const QByteArray payload = m_attachIn.mid(5, length);
        m_attachIn.remove(0, 5 + length);
        if ((type == Terminal || type == Resize) && m_toHost)
            m_toHost->send(type, payload);
    }
}

// --- Being helped ------------------------------------------------------------

void Remote::allow() {
    if (m_request.peer.isEmpty())
        return;
    m_requestTimeout.stop();
    const Request request = m_request;
    m_request = {};
    m_hostId = request.id;
    m_guest = request.peer;
    m_hosting = request.what;
    m_message.clear();
    m_hooks.send(m_guest, {{"t", "remote-ok"}, {"remote", m_hostId}});
    m_toGuest = openStream(m_guest, m_hostId);
    if (!m_toGuest) {
        finishHosting(tr("Couldn't reach %1").arg(m_hooks.name(request.peer)), true);
        return;
    }
    connect(m_toGuest, &MediaStream::closed, this, [this] { finishHosting({}, true); });
    if (m_hosting == "terminal") {
        startShell();
    } else {
        m_grab = new ScreenGrab(12, PictureWidth, this);
        connect(m_grab, &ScreenGrab::frame, this, [this](const QImage &image, const QSize &) { picture(image); });
        connect(m_grab, &ScreenGrab::failed, this, [this](const QString &why) { finishHosting(why, true); });
        m_grab->start();
        if (m_hosting == "control")
            m_input = new VirtualInput(this);
    }
    emit changed();
}

void Remote::deny() {
    if (m_request.peer.isEmpty())
        return;
    m_requestTimeout.stop();
    m_hooks.send(m_request.peer, {{"t", "remote-no"}, {"remote", m_request.id}});
    m_request = {};
    emit changed();
}

void Remote::stopHosting() {
    if (!m_hosting.isEmpty())
        finishHosting({}, true);
}

void Remote::finishHosting(const QString &message, bool tell) {
    if (m_hosting.isEmpty())
        return;
    if (tell)
        m_hooks.send(m_guest, {{"t", "remote-end"}, {"remote", m_hostId}});
    if (m_grab) {
        m_grab->disconnect(this);
        m_grab->stop();
        m_grab->wait(2000);
        delete m_grab;
        m_grab = nullptr;
    }
    delete m_input;
    m_input = nullptr;
    if (m_toGuest) {
        m_toGuest->disconnect(this);
        QTimer::singleShot(300, m_toGuest, &QObject::deleteLater);
        m_toGuest = nullptr;
    }
    if (m_shellNotifier) {
        delete m_shellNotifier;
        m_shellNotifier = nullptr;
    }
    if (m_shell >= 0) {
        ::close(m_shell);
        m_shell = -1;
    }
    if (m_shellPid > 0) {
        ::kill(pid_t(m_shellPid), SIGHUP);
        const pid_t pid = pid_t(m_shellPid);
        // Reap it without blocking the window.
        QTimer::singleShot(1000, [pid] {
            if (::waitpid(pid, nullptr, WNOHANG) == 0) {
                ::kill(pid, SIGKILL);
                ::waitpid(pid, nullptr, 0);
            }
        });
        m_shellPid = 0;
    }
    m_nextPicture = {};
    m_hostId.clear();
    m_guest.clear();
    m_hosting.clear();
    m_message = message;
    emit changed();
}

void Remote::picture(const QImage &image) {
    m_nextPicture = image;
    if (m_encoding || !m_toGuest || !m_toGuest->ready())
        return;
    const QImage next = m_nextPicture;
    m_nextPicture = {};
    m_encoding = true;
    m_encoder.setFuture(QtConcurrent::run([next] {
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        buffer.open(QIODevice::WriteOnly);
        next.save(&buffer, "JPEG", 72);
        return jpeg;
    }));
}

void Remote::startShell() {
    struct winsize size{};
    size.ws_row = 30;
    size.ws_col = 100;
    int master = -1;
    const QByteArray home = QDir::homePath().toLocal8Bit();
    QByteArray shell = qgetenv("SHELL");
    if (shell.isEmpty())
        shell = "/bin/bash";
    const pid_t pid = forkpty(&master, nullptr, nullptr, &size);
    if (pid < 0) {
        finishHosting(tr("Couldn't start a terminal"), true);
        return;
    }
    if (pid == 0) {
        // The child: your login shell, in your home folder.
        setenv("TERM", "xterm-256color", 1);
        if (chdir(home.constData()) != 0)
            _exit(127);
        execl(shell.constData(), shell.constData(), "-l", static_cast<char *>(nullptr));
        _exit(127);
    }
    m_shell = master;
    m_shellPid = pid;
    fcntl(master, F_SETFL, fcntl(master, F_GETFL) | O_NONBLOCK);
    m_shellNotifier = new QSocketNotifier(master, QSocketNotifier::Read, this);
    connect(m_shellNotifier, &QSocketNotifier::activated, this, &Remote::readShell);
}

void Remote::readShell() {
    char buffer[16384];
    while (m_shell >= 0) {
        const ssize_t got = ::read(m_shell, buffer, sizeof buffer);
        if (got > 0) {
            if (m_toGuest)
                m_toGuest->send(Terminal, QByteArray(buffer, int(got)));
            continue;
        }
        if (got < 0 && (errno == EAGAIN || errno == EINTR))
            return;
        // The shell exited (they typed exit).
        finishHosting({}, true);
        return;
    }
}

void Remote::resizeShell(const QByteArray &data) {
    const QJsonObject size = QJsonDocument::fromJson(data).object();
    struct winsize ws{};
    ws.ws_col = quint16(qBound(10, size.value("cols").toInt(), 1000));
    ws.ws_row = quint16(qBound(4, size.value("rows").toInt(), 1000));
    if (m_shell >= 0)
        ioctl(m_shell, TIOCSWINSZ, &ws);
}

void Remote::hostInput(const QByteArray &data) {
    if (!m_input)
        return;
    const QJsonObject event = QJsonDocument::fromJson(data).object();
    const QString kind = event.value("k").toString();
    if (kind == "move") {
        m_input->move(event.value("x").toDouble(), event.value("y").toDouble());
    } else if (kind == "button") {
        m_input->button(event.value("b").toInt(), event.value("down").toBool());
    } else if (kind == "scroll") {
        m_input->scroll(qBound(-20.0, event.value("dy").toDouble(), 20.0));
    } else if (kind == "key") {
        QStringList mods;
        for (const QJsonValue &v : event.value("mods").toArray())
            mods.append(v.toString());
        const QString name = event.value("name").toString();
        static const QRegularExpression safe("^[A-Za-z0-9_]{1,32}$");
        if (safe.match(name).hasMatch())
            m_input->key(name, mods);
    } else if (kind == "text") {
        m_input->text(event.value("text").toString().left(64));
    }
}

// --- Envelopes and frames ----------------------------------------------------

void Remote::signal(const QString &peer, const QJsonObject &envelope) {
    const QString type = envelope.value("t").toString();
    const QString id = envelope.value("remote").toString().left(64);
    if (id.isEmpty())
        return;
    if (type == "remote") {
        const QString what = envelope.value("what").toString();
        if (what != "screen" && what != "control" && what != "terminal")
            return;
        // One at a time; and a terminal can't be offered from inside Flatpak.
        if (!m_request.peer.isEmpty() || !m_hosting.isEmpty() || (what == "terminal" && !terminalAvailable()) ||
            (what != "terminal" && !ScreenGrab::available())) {
            m_hooks.send(peer, {{"t", "remote-no"}, {"remote", id}, {"reason", "busy"}});
            return;
        }
        m_request = {id, peer, what};
        m_requestTimeout.start(60000);
        emit changed();
        if (m_hooks.asked)
            m_hooks.asked(peer, what);
        return;
    }
    if (type == "remote-end") {
        if (id == m_request.id && peer == m_request.peer) {
            m_requestTimeout.stop();
            m_request = {};
            emit changed();
        }
        if (id == m_hostId && peer == m_guest)
            finishHosting(tr("%1 finished").arg(m_hooks.name(peer)), false);
        if (id == m_id && peer == m_peer)
            finishAsking(tr("%1 ended it").arg(m_hooks.name(peer)), false);
        return;
    }
    if (id != m_id || peer != m_peer || m_state != "asking")
        return;
    if (type == "remote-no") {
        finishAsking(envelope.value("reason").toString() == "busy" ? tr("%1 can't right now").arg(m_hooks.name(peer))
                                                                    : tr("%1 said no").arg(m_hooks.name(peer)),
                     false);
    } else if (type == "remote-ok") {
        m_askTimeout.stop();
        m_state = "open";
        if (m_what == "control" || m_what == "terminal") {
            m_toHost = openStream(m_peer, m_id);
            if (m_toHost)
                connect(m_toHost, &MediaStream::closed, this, [this] { finishAsking(tr("Connection lost"), true); });
        }
        if (m_what == "terminal")
            openTerminalWindow();
        emit changed();
    }
}

void Remote::frame(const QString &peer, const QString &id, int type, const QByteArray &data) {
    // Being helped: their mouse, keys and typing.
    if (!m_hosting.isEmpty() && id == m_hostId && peer == m_guest) {
        if (type == Input && m_hosting == "control")
            hostInput(data);
        else if (type == Terminal && m_hosting == "terminal" && m_shell >= 0)
            (void)::write(m_shell, data.constData(), size_t(data.size()));
        else if (type == Resize && m_hosting == "terminal")
            resizeShell(data);
        return;
    }
    // Asking: their screen, or their terminal.
    if (m_state != "open" || id != m_id || peer != m_peer)
        return;
    if (type == Picture && m_what != "terminal") {
        const QImage image = QImage::fromData(data, "JPEG");
        if (image.isNull())
            return;
        if (m_sink)
            m_sink->setVideoFrame(QVideoFrame(image));
        if (!m_picture) {
            m_picture = true;
            emit changed();
        }
    } else if (type == Terminal && m_what == "terminal") {
        if (m_attached)
            m_attached->write(framed(Terminal, data));
        else if (m_attachBuffer.size() < 1024 * 1024)
            m_attachBuffer.append(data);
    }
}

void Remote::mediaClosed(const QString &peer, const QString &id) {
    if (!m_hosting.isEmpty() && id == m_hostId && peer == m_guest)
        finishHosting({}, true);
    else if (m_state == "open" && id == m_id && peer == m_peer)
        finishAsking(tr("Connection lost"), true);
}

void Remote::peerGone(const QString &peer) {
    if (m_request.peer == peer) {
        m_requestTimeout.stop();
        m_request = {};
        emit changed();
    }
    if (m_guest == peer)
        finishHosting(tr("%1 went away").arg(m_hooks.name(peer)), false);
    if (m_peer == peer)
        finishAsking(tr("%1 went away").arg(m_hooks.name(peer)), false);
}
