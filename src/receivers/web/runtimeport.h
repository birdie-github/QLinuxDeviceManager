#pragma once
#include "core/fileread.h"
#include <sys/types.h>

namespace WebReport {
// Keep the descriptor open for the server lifetime. Only the owner publishes
// or removes the port record. Other launchers may read it atomically.
enum class InstanceLock { Acquired, Busy, Failed };
InstanceLock lockRuntimePort(const QString &path, PropertyRead::Descriptor &lock);

bool readPortRecord(const QString &path, pid_t &pid, quint16 &port);
bool writeRuntimePortFile(const QString &path, quint16 port);
}
