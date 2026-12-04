#pragma once

#include <QElapsedTimer>
#include <QFile>
#include <QHostAddress>
#include <QObject>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QTimer>

#include "protocol.h"
#include "speedmeter.h"

// Downloads one offer on its own thread, straight from the sender's disk to
// ours. Each file is written as "<name>.part" and renamed when complete, so a
// dropped connection resumes from exactly the byte it stopped at.
class DownloadWorker : public QObject {
    Q_OBJECT

public:
    struct Job {
        QString offer, peer, myName;
        QHostAddress address;
        quint16 port = 0, myPort = 0;
        QList<Protocol::Entry> entries;
        QStringList targets;
        QSslConfiguration tls;
    };

    explicit DownloadWorker(const Job &job);

    // Where a download starts: the first file not fully on disk, how much of
    // it is there, and how many bytes of the whole offer are already done.
    static void resumePoint(const QList<Protocol::Entry> &entries, const QStringList &targets,
                            int *index, qint64 *offset, qint64 *done);

public slots:
    void start();
    void stop();

signals:
    void progress(const QString &offer, qint64 done, double speed);
    void finished(const QString &offer, bool ok, const QString &error);

private:
    bool openCurrent();
    void consume();
    void tick();
    void end(bool ok, const QString &error);

    Job m_job;
    QSslSocket *m_socket = nullptr;
    QTimer *m_ticker = nullptr;
    int m_index = 0;
    qint64 m_offset = 0, m_done = 0;
    QFile m_file;
    QByteArray m_buffer;
    QElapsedTimer m_clock;
    SpeedMeter m_meter;
    bool m_ended = false;
};
