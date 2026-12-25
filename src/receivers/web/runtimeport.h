#pragma once
#include <QString>
#include <sys/types.h>

namespace WebReport {
// Caller holds the discovery lock in a private runtime directory.
bool readPortRecord(const QString &path, pid_t &pid, quint16 &port);
bool writeRuntimePortFile(const QString &path, quint16 port);
}
