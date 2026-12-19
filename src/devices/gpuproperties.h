#pragma once

#include "device.h"
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

struct GpuDrmNode {
    QString name;      // e.g. card0, renderD128
    QString devNode;   // e.g. /dev/dri/renderD128
    QString devNumber; // e.g. 226:128
    QString sysPath;
};

struct GpuVaapiSummary {
    QStringList decodeCodecs;
    QStringList encodeCodecs;
    bool videoProcessing = false;
    bool protectedContent = false;
};

struct GpuProperties {
    bool applicable = false;
    QVector<GpuDrmNode> drmNodes;
    Attribute helperState;
    QJsonObject report; // Structured JSON from --gpu-query child (vulkan + vaapi sub-objects)
    QHash<QString, QString> sources;
};

// Parent-side worker-thread collector. Spawns a short-lived read-only child
// helper (--gpu-query) so Vulkan/VA-API drivers never load into the GUI process.
GpuProperties collectGpuProperties(int fd, const Device &device);

// Child-side entry point invoked from main() for --gpu-query.
int runGpuQueryHelper(const QString &pciBdf, const QString &renderNode, const QString &renderDevNum);

// Pure formatting and summarization helpers (unit-tested directly).
QString formatGpuBytes(quint64 bytes);
QString formatVulkanApiVersion(quint32 raw);
QString formatVulkanDeviceType(int deviceType);
QString formatVulkanMsaa(quint32 sampleCountsMask);
GpuVaapiSummary summarizeVaapiProfiles(const QVector<QPair<int, QVector<int>>> &profileEntrypoints);
