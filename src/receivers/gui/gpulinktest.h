#pragma once
#include "collectors/inventory/device.h"
#include <QString>
class QObject;
class QProcess;

// No renderer or driver is loaded in the device manager process.
bool gpuLinkTestBuilt();
QProcess *prepareGpuLinkTest(const Device &device, QObject *owner, bool shaderOnly);
int runGpuLinkTest(const QString &path, const QString &incarnation, bool shaderOnly);
