#pragma once

#include <QString>

// How sizes, speeds, and times read in the window, in the user's language.
namespace Format {
QString bytes(qint64 bytes);
// "118 MB/s · 945 Mbps": bytes for comparing with file sizes, bits for
// comparing with what the router promises.
QString speed(double bytesPerSecond);
QString duration(qint64 seconds);
QString clock(qint64 msecsSinceEpoch);
}
