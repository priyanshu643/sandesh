#pragma once

#include <QByteArray>
#include <QThread>
#include <atomic>

// What this computer is playing (a movie, a game, music), read from the
// speaker's monitor, as 20 ms chunks of 48 kHz stereo 16-bit audio.
class SystemAudio : public QThread {
    Q_OBJECT

public:
    explicit SystemAudio(QObject *parent = nullptr);
    ~SystemAudio() override;
    void stop();

    static constexpr int ChunkBytes = 48000 / 50 * 2 * 2;

signals:
    void chunk(const QByteArray &pcm);
    void failed(const QString &why);

protected:
    void run() override;

private:
    std::atomic<bool> m_stop{false};
};
