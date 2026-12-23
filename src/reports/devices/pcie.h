#pragma once
#include "reports/document.h"
#include "collectors/devices/pcieproperties.h"

namespace DeviceReport {
struct LinkTestState {
    QString text, rate, time, fps;
    bool shaderOnly = false;
    bool built = false;
    bool privileged = false;
    bool busy = false;
    bool removed = false;
};

bool hasGpuTest(const Device &device);
bool canSampleLink(const Device &device, const PcieProperties &pcie);
Document pcieReport(const Device &device, const PcieProperties &pcie, const LinkTestState &test);
}
