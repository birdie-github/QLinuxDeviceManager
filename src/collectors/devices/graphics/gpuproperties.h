#pragma once

#include "collectors/inventory/device.h"
#include "drmnode.h"
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

using GpuDrmNode = DrmNodeInfo;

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
int runGpuQueryHelper(const QString &pciBdf, const QString &renderNode, const QString &renderDevNum, qint64 parentPid);

// Pure formatting and summarization helpers (unit-tested directly).
QString formatVulkanApiVersion(quint32 raw);
QString formatVulkanDeviceType(int deviceType);
QString formatVulkanMsaa(quint32 sampleCountsMask);
GpuVaapiSummary summarizeVaapiProfiles(const QVector<QPair<int, QVector<int>>> &profileEntrypoints);
