#pragma once
#include "reports/devices/pcie.h"
#include <QCoreApplication>
#include <QPointer>
#include <QProcess>

class DocumentPage;

// Only the active device and its PCIe readings are needed by the helper.
class PcieController final : public QObject {
    Q_DECLARE_TR_FUNCTIONS(PropertiesDialog)
public:
    explicit PcieController(DocumentPage *page);
    void setSnapshot(const Device &device, const PcieProperties &pcie);
    void markRemoved();
    void resetForDevice();

private:
    void rebuild();
    void testGpuLink();
    DocumentPage *page_;
    Device device_;
    PcieProperties pcie_;
    DeviceReport::LinkTestState test_;
    QPointer<QProcess> gpuTest_;
};
