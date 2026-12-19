#pragma once

#include "device.h"
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

struct AccelNodeInfo {
    QString name;      // e.g. accel0
    QString devNode;   // e.g. /dev/accel/accel0
    QString devNumber; // e.g. 261:0
    QString sysPath;
};

struct AccelSensorReading {
    QString label;
    double value = 0.0;
    QString units;
    QString status;
};

struct AccelIoctlInfo {
    Attribute status; // Available if device node was opened and queried
    QString driverName;
    QString driverVersion;
    QString driverDescription;

    // Intel NPU (intel_vpu)
    bool hasCoreClockHz = false;
    quint64 coreClockHz = 0;
    bool hasPlatformType = false;
    quint64 platformType = 0;
    bool hasNumContexts = false;
    quint64 numContexts = 0;
    bool hasPreemptBufferBytes = false;
    quint64 preemptBufferBytes = 0;
    bool hasTileConfig = false;
    quint64 tileConfig = 0;
    bool hasSku = false;
    quint64 sku = 0;
    QString fwApiVersion;
    QStringList capabilities;

    // AMD Ryzen AI / XDNA (amdxdna)
    bool hasAieMetadata = false;
    quint32 aieMajor = 0;
    quint32 aieMinor = 0;
    quint16 aieCols = 0;
    quint16 aieRows = 0;
    quint16 aieCoreRows = 0;
    quint16 aieMemRows = 0;
    quint16 aieShimRows = 0;
    QString firmwareVersion;
    bool hasPowerMode = false;
    int powerMode = -1;
    bool hasClockMetadata = false;
    quint32 mpNpuClockMhz = 0;
    quint32 hClockMhz = 0;
    bool hasResourceInfo = false;
    quint64 npuClkMaxMhz = 0;
    quint64 npuTopsMax = 0;
    quint64 npuTopsCurr = 0;
    quint64 npuTaskMax = 0;
    quint64 npuTaskCurr = 0;
    QVector<AccelSensorReading> sensors;
};

// Owned raw snapshot for a Linux compute accelerator / NPU device.
struct AccelProperties {
    bool applicable = false;
    QVector<AccelNodeInfo> nodes;
    QHash<QString, Attribute> sysfs;
    QHash<QString, QString> sources;
    AccelIoctlInfo ioctl;
};

// Worker-thread collector reading unprivileged sysfs and optional read-only
// /dev/accel/accel* DRM ioctls.
AccelProperties collectAccelProperties(int fd, const Device &device);

// Pure formatting and parsing helpers (unit-tested directly).
bool parseAccelDevNumbers(const QString &raw, unsigned int &majorOut, unsigned int &minorOut);
QString formatIvpuApiVersion(quint64 raw);
QString formatAccelPowerMode(int mode);
QString formatAccelBusyTime(quint64 busyUs);
QString formatAccelBytes(quint64 bytes);
