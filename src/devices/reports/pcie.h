#pragma once
#include "document.h"
#include "pcieproperties.h"

namespace DeviceReport {
struct LinkTestState {
    QString text, rate, time;
    bool built = false;
    bool privileged = false;
    bool busy = false;
    bool removed = false;
};

bool canSampleLink(const Device &device, const PcieProperties &pcie);
Document pcieReport(const Device &device, const PcieProperties &pcie, const LinkTestState &test);
}
