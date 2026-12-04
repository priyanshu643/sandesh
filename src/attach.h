#pragma once

#include <QString>

// Runs in the terminal window opened for someone's terminal: connects to
// the Sandesh that's running and passes keys and output through.
int runAttach(const QString &socketPath, const QString &id);
