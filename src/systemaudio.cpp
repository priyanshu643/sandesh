#include "systemaudio.h"

#include <pulse/error.h>
#include <pulse/simple.h>

SystemAudio::SystemAudio(QObject *parent) : QThread(parent) {}

SystemAudio::~SystemAudio() {
    stop();
    wait(2000);
}

void SystemAudio::stop() { m_stop = true; }

void SystemAudio::run() {
    const pa_sample_spec spec{PA_SAMPLE_S16LE, 48000, 2};
    pa_buffer_attr attr;
    attr.maxlength = uint32_t(-1);
    attr.tlength = uint32_t(-1);
    attr.prebuf = uint32_t(-1);
    attr.minreq = uint32_t(-1);
    attr.fragsize = ChunkBytes;
    int error = 0;
    // "@DEFAULT_MONITOR@" is whatever the speakers are playing right now.
    pa_simple *stream = pa_simple_new(nullptr, "Sandesh", PA_STREAM_RECORD, "@DEFAULT_MONITOR@", "Sharing this computer's sound",
                                      &spec, nullptr, &attr, &error);
    if (!stream) {
        emit failed(tr("Couldn't share the sound: %1").arg(QString::fromUtf8(pa_strerror(error))));
        return;
    }
    QByteArray buffer(ChunkBytes, Qt::Uninitialized);
    while (!m_stop) {
        if (pa_simple_read(stream, buffer.data(), size_t(buffer.size()), &error) < 0) {
            emit failed(tr("Sound sharing stopped: %1").arg(QString::fromUtf8(pa_strerror(error))));
            break;
        }
        emit chunk(QByteArray(buffer.constData(), buffer.size()));
    }
    pa_simple_free(stream);
}
