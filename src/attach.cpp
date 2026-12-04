#include "attach.h"

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <termios.h>
#include <unistd.h>

// The terminal window you opened for someone else's computer: your keys go
// to the Sandesh that's running (and from there to theirs), and what their
// shell prints comes back here. Frames are [type][length][payload]:
// 5 = terminal bytes, 6 = this window's size, 7 = it ended (with why).

static volatile sig_atomic_t resized = 1;
static void onResize(int) { resized = 1; }

static bool writeAll(int fd, const char *data, size_t size) {
    while (size > 0) {
        const ssize_t n = ::write(fd, data, size);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN)
                continue;
            return false;
        }
        data += n;
        size -= size_t(n);
    }
    return true;
}

static bool sendFrame(int fd, int type, const QByteArray &data) {
    char header[5];
    header[0] = char(type);
    const quint32 n = quint32(data.size());
    header[1] = char(n >> 24);
    header[2] = char(n >> 16);
    header[3] = char(n >> 8);
    header[4] = char(n);
    return writeAll(fd, header, 5) && writeAll(fd, data.constData(), size_t(data.size()));
}

int runAttach(const QString &socketPath, const QString &id) {
    const int sock = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const QByteArray path = socketPath.toLocal8Bit();
    if (sock < 0 || size_t(path.size()) >= sizeof address.sun_path) {
        std::fprintf(stderr, "Sandesh isn't running.\n");
        return 1;
    }
    std::memcpy(address.sun_path, path.constData(), size_t(path.size()));
    if (::connect(sock, reinterpret_cast<sockaddr *>(&address), sizeof address) != 0) {
        std::fprintf(stderr, "Sandesh isn't running.\n");
        return 1;
    }
    const QByteArray hello = "attach " + id.toUtf8() + "\n";
    writeAll(sock, hello.constData(), size_t(hello.size()));

    termios saved{};
    const bool tty = isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &saved) == 0;
    if (tty) {
        termios raw = saved;
        cfmakeraw(&raw);
        tcsetattr(STDIN_FILENO, TCSANOW, &raw);
    }
    std::signal(SIGWINCH, onResize);

    QByteArray in;
    QString why;
    char buffer[16384];
    bool open = true;
    while (open) {
        if (resized && tty) {
            resized = 0;
            winsize size{};
            if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0)
                sendFrame(sock, 6, QJsonDocument(QJsonObject{{"cols", size.ws_col}, {"rows", size.ws_row}}).toJson(QJsonDocument::Compact));
        }
        pollfd fds[2] = {{STDIN_FILENO, POLLIN, 0}, {sock, POLLIN, 0}};
        if (::poll(fds, 2, 500) < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (fds[0].revents & (POLLIN | POLLHUP)) {
            const ssize_t n = ::read(STDIN_FILENO, buffer, sizeof buffer);
            if (n <= 0 || !sendFrame(sock, 5, QByteArray(buffer, int(n))))
                break;
        }
        if (fds[1].revents & (POLLIN | POLLHUP | POLLERR)) {
            const ssize_t n = ::read(sock, buffer, sizeof buffer);
            if (n <= 0)
                break;
            in.append(buffer, int(n));
            while (in.size() >= 5) {
                const quint32 length = (quint32(quint8(in[1])) << 24) | (quint32(quint8(in[2])) << 16) |
                                       (quint32(quint8(in[3])) << 8) | quint32(quint8(in[4]));
                if (in.size() < 5 + qsizetype(length))
                    break;
                const int type = quint8(in[0]);
                const QByteArray payload = in.mid(5, length);
                in.remove(0, 5 + length);
                if (type == 5) {
                    writeAll(STDOUT_FILENO, payload.constData(), size_t(payload.size()));
                } else if (type == 7) {
                    why = QString::fromUtf8(payload);
                    open = false;
                    break;
                }
            }
        }
    }
    if (tty)
        tcsetattr(STDIN_FILENO, TCSANOW, &saved);
    ::close(sock);
    std::fprintf(stderr, "\r\n[Sandesh] %s\r\n", why.isEmpty() ? "The terminal session ended." : qPrintable(why));
    // Leave the message up for a moment before the window closes.
    ::sleep(2);
    return 0;
}
