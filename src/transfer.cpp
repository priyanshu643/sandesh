#include "transfer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>


static constexpr qint64 Chunk = 1024 * 1024;

DownloadWorker::DownloadWorker(const Job &job) : m_job(job) {}

void DownloadWorker::resumePoint(const QList<Protocol::Entry> &entries, const QStringList &targets,
                                 int *index, qint64 *offset, qint64 *done) {
    *done = 0;
    for (int i = 0; i < entries.size(); ++i) {
        const QFileInfo final(targets[i]);
        if (final.exists() && final.size() == entries[i].size) {
            *done += entries[i].size;
            continue;
        }
        const QString part = targets[i] + ".part";
        qint64 have = QFileInfo::exists(part) ? QFileInfo(part).size() : 0;
        if (have > entries[i].size) {
            QFile::remove(part);
            have = 0;
        }
        *index = i;
        *offset = have;
        *done += have;
        return;
    }
    *index = entries.size();
    *offset = 0;
}

void DownloadWorker::start() {
    resumePoint(m_job.entries, m_job.targets, &m_index, &m_offset, &m_done);
    m_buffer.resize(Chunk);
    m_clock.start();
    m_ticker = new QTimer(this);
    m_ticker->setInterval(250);
    connect(m_ticker, &QTimer::timeout, this, &DownloadWorker::tick);
    m_ticker->start();
    tick();

    if (!openCurrent())
        return;
    if (m_index >= m_job.entries.size()) {
        end(true, {});
        return;
    }

    m_socket = new QSslSocket(this);
    m_socket->setSslConfiguration(m_job.tls);
    // Bounded, so a slow disk pushes back on the sender through TCP instead
    // of filling memory.
    m_socket->setReadBufferSize(16 * 1024 * 1024);
    connect(m_socket, &QSslSocket::sslErrors, m_socket, [this](const QList<QSslError> &) { m_socket->ignoreSslErrors(); });
    connect(m_socket, &QSslSocket::encrypted, this, [this] {
        if (Protocol::fingerprint(m_socket->peerCertificate()) != m_job.peer) {
            end(false, tr("Someone else answered for this person; not downloading"));
            return;
        }
        m_socket->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
        m_socket->write(Protocol::encode({{"t", "hello"}, {"name", m_job.myName}, {"port", int(m_job.myPort)}}));
        m_socket->write(Protocol::encode({{"t", "get"}, {"offer", m_job.offer}, {"index", m_index},
                                          {"offset", double(m_offset)}}));
    });
    connect(m_socket, &QSslSocket::readyRead, this, &DownloadWorker::consume);
    connect(m_socket, &QSslSocket::disconnected, this, [this] {
        consume();
        if (m_index >= m_job.entries.size())
            end(true, {});
        else
            end(false, tr("Connection lost"));
    });
    connect(m_socket, &QAbstractSocket::errorOccurred, this, [this](QAbstractSocket::SocketError error) {
        if (error == QAbstractSocket::RemoteHostClosedError)
            return; // disconnected() decides
        end(false, error == QAbstractSocket::ConnectionRefusedError || error == QAbstractSocket::SocketTimeoutError
                       ? tr("Couldn't reach them") : m_socket->errorString());
    });
    m_socket->connectToHostEncrypted(m_job.address.toString(), m_job.port);
    QTimer::singleShot(15000, this, [this] {
        if (!m_ended && m_socket && !m_socket->isEncrypted())
            end(false, tr("Couldn't reach them"));
    });
}

void DownloadWorker::stop() { end(false, tr("Paused")); }

// Opens the .part file for the current entry, finishing any that are
// already complete on disk (empty files, or a .part a crash left whole).
bool DownloadWorker::openCurrent() {
    while (m_index < m_job.entries.size()) {
        const Protocol::Entry &entry = m_job.entries[m_index];
        const QString target = m_job.targets[m_index];
        const QString part = target + ".part";
        if (!QDir().mkpath(QFileInfo(target).absolutePath())) {
            end(false, tr("Can't create the folder for %1").arg(target));
            return false;
        }
        if (m_offset == entry.size) {
            if (!QFile::exists(part)) {
                QFile empty(part);
                if (!empty.open(QIODevice::WriteOnly)) {
                    end(false, tr("Can't write %1: %2").arg(target, empty.errorString()));
                    return false;
                }
            }
            if (!QFile::rename(part, target)) {
                end(false, tr("Can't finish %1: something with that name is already there").arg(target));
                return false;
            }
            ++m_index;
            m_offset = 0;
            continue;
        }
        m_file.setFileName(part);
        const auto mode = QIODevice::WriteOnly | QIODevice::Unbuffered |
                          (m_offset > 0 ? QIODevice::Append : QIODevice::Truncate);
        if (!m_file.open(mode)) {
            end(false, tr("Can't write %1: %2").arg(target, m_file.errorString()));
            return false;
        }
        return true;
    }
    return true;
}

void DownloadWorker::consume() {
    while (!m_ended && m_socket && m_socket->bytesAvailable() > 0) {
        if (m_index >= m_job.entries.size()) {
            end(false, tr("They sent more than they offered"));
            return;
        }
        const Protocol::Entry &entry = m_job.entries[m_index];
        const qint64 want = qMin(qMin(m_socket->bytesAvailable(), entry.size - m_offset), Chunk);
        const qint64 got = m_socket->read(m_buffer.data(), want);
        if (got <= 0)
            break;
        if (m_file.write(m_buffer.constData(), got) != got) {
            end(false, tr("Can't write %1: %2").arg(m_job.targets[m_index], m_file.errorString()));
            return;
        }
        m_offset += got;
        m_done += got;
        if (m_offset == entry.size) {
            m_file.close();
            if (!openCurrent())
                return;
        }
    }
    if (!m_ended && m_index >= m_job.entries.size()) {
        m_socket->disconnectFromHost();
        end(true, {});
    }
}

void DownloadWorker::tick() {
    m_meter.sample(m_clock.elapsed(), m_done);
    emit progress(m_job.offer, m_done, m_meter.bytesPerSecond());
}

void DownloadWorker::end(bool ok, const QString &error) {
    if (m_ended)
        return;
    m_ended = true;
    m_file.close();
    if (m_ticker)
        m_ticker->stop();
    if (m_socket) {
        m_socket->disconnect(this);
        if (ok)
            m_socket->disconnectFromHost();
        else
            m_socket->abort();
    }
    emit progress(m_job.offer, m_done, 0);
    emit finished(m_job.offer, ok, error);
}
