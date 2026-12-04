#pragma once

#include <QList>
#include <QPair>

// Transfer speed over the last two seconds: steady enough to read, quick
// enough to show a stall. Fed with a running byte count a few times a second.
class SpeedMeter {
public:
    void sample(qint64 milliseconds, qint64 bytes) {
        m_samples.append({milliseconds, bytes});
        while (m_samples.size() > 2 && milliseconds - m_samples.first().first > 2000)
            m_samples.removeFirst();
    }

    double bytesPerSecond() const {
        if (m_samples.size() < 2)
            return 0;
        const auto &first = m_samples.first();
        const auto &last = m_samples.last();
        const qint64 elapsed = last.first - first.first;
        return elapsed <= 0 ? 0 : double(last.second - first.second) * 1000.0 / double(elapsed);
    }

private:
    QList<QPair<qint64, qint64>> m_samples;
};
