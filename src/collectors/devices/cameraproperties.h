#pragma once
#include "collectors/inventory/device.h"
#include <QJsonObject>
#include <QStringList>

struct CameraProperties {
    bool applicable = false;
    Attribute state;
    QString node;
    // Owned, bounded helper report: each mode retains its queue/format/size/interval relation.
    QJsonObject report;
};
CameraProperties collectCameraProperties(int directory, const Device &device, const QString &node);
// Private headless entry point, before QApplication; never captures or sets a format.
int runCameraQueryHelper(int directory, const QString &path, const QString &node, qint64 parentPid);

// Pure decoding and formatting helpers for VIDIOC_QUERYCAP and VIDIOC_QUERY_EXT_CTRL metadata.
QStringList formatV4l2Capabilities(quint32 caps);
QString formatV4l2Version(quint32 version);
QString cameraControlCategory(quint32 id);
QString formatCameraControl(const QJsonObject &ctrl);
