#pragma once
#include "core/propertyreadhelpers.h"

#include "systemproperties.h"
#include <QByteArray>
#include <QString>

namespace SystemInternal {
// Shared sysfs / number helpers (properties.cpp)
using PropertyRead::available;
using PropertyRead::systemFailure;
Attribute readSystemBytes(const QString &path, int limit, QByteArray &bytes);
Attribute readText(const QString &path, int limit = 4096);
bool unsignedDecimal(const QString &text, qulonglong &value);

// A formatted structure and its own double-NUL-terminated string set.
// An empty body indicates malformed input. Offsets include the four-byte header.
struct SmbiosFrame {
    QByteArray body;
    QStringList strings;
    qsizetype nextOffset = 0;
    bool is(quint8 type, int minimumLength) const;
    quint8 byte(int offset) const;
    quint16 word(int offset) const;
    QString stringAt(int offset) const;
};
SmbiosFrame readSmbiosFrame(const QByteArray &raw, qsizetype offset = 0);

// Processor, power, vulnerabilities & NUMA (cpu.cpp)
void cpuTopology(SystemProperties &result);
void collectCpuPower(SystemProperties &result);
void collectCpuVulnerabilities(SystemProperties &result);
void collectNumaTopology(SystemProperties &result);
CpuSmbiosSockets collectCpuSmbiosSockets();

// Installed RAM, firmware memory devices & EDAC (memory.cpp)
void installedMemory(SystemProperties &result);
void collectMemoryEdac(SystemProperties &result);

// Platform, TPM, expansion slots, GPU ReBAR & BIOS ROM (platform.cpp)
Attribute kernelTpmIdentity();
Attribute firmwareTpmIdentity();
ExpansionSlots collectExpansionSlots();
void gpuResizableBar(SystemProperties &result);
Attribute collectBiosSmbiosRom();
void collectPlatformCapabilities(SystemProperties &result);
} // namespace SystemInternal
