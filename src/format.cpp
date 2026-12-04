#include "format.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QLocale>

namespace Format {

QString bytes(qint64 bytes) {
    return QLocale().formattedDataSize(bytes, bytes < 1024 * 1024 ? 0 : 1, QLocale::DataSizeTraditionalFormat);
}

QString speed(double bytesPerSecond) {
    const double megabits = bytesPerSecond * 8.0 / 1e6;
    return QCoreApplication::translate("Sandesh", "%1/s · %2 Mbps")
        .arg(bytes(qint64(bytesPerSecond)), QLocale().toString(megabits, 'f', megabits < 10 ? 1 : 0));
}

QString duration(qint64 seconds) {
    if (seconds < 60)
        return QCoreApplication::translate("Sandesh", "%n sec", "", int(qMax<qint64>(1, seconds)));
    if (seconds < 3600)
        return QCoreApplication::translate("Sandesh", "%n min", "", int((seconds + 30) / 60));
    const int hours = int(seconds / 3600), minutes = int((seconds % 3600) / 60);
    return QCoreApplication::translate("Sandesh", "%1 h %2 min").arg(hours).arg(minutes);
}

QString clock(qint64 msecsSinceEpoch) {
    const QDateTime when = QDateTime::fromMSecsSinceEpoch(msecsSinceEpoch);
    const QDate today = QDate::currentDate();
    if (when.date() == today)
        return QLocale().toString(when.time(), QLocale::ShortFormat);
    if (when.date() == today.addDays(-1))
        return QCoreApplication::translate("Sandesh", "Yesterday");
    if (when.date().daysTo(today) < 7)
        return QLocale().dayName(when.date().dayOfWeek(), QLocale::ShortFormat);
    return QLocale().toString(when.date(), QLocale::ShortFormat);
}

}
