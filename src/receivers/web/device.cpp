#include "serialize.h"
#include "reports/devices/builders.h"
#include "reports/devices/pcie.h"
#include "reports/valueformat.h"
#include <QCoreApplication>
#include <QJsonArray>

namespace WebReport {
QJsonObject Serializer::device(int index, const DeviceProperties &snapshot) const
{
    using namespace DeviceReport;
    if (!selection_.valid() || index < 0 || index >= selection_.devices().size()) return {};
    const auto &expected = selection_.devices().at(index);
    auto out = envelope(deviceId(index));
    if (expected.path != snapshot.device.path || expected.generation != snapshot.device.generation
        || expected.incarnation != snapshot.device.incarnation) {
        out.insert("error", QStringLiteral("stale"));
        return out;
    }
    if (snapshot.state != ReadState::Available) {
        out.insert("error", QStringLiteral("missing"));
        out.insert("message", propertyReadValue({snapshot.state, {}, snapshot.error}));
        return out;
    }
    const auto common = commonReports(snapshot, false);
    const bool efiDevice = (snapshot.device.subsystem == "efivarfs");
    const auto extra = (efiDevice && !includeLocalEfi_) ? QVector<Tab>{}
        : tabs(snapshot, QCoreApplication::translate("HardwareBrowser", "Unavailable"));
    QJsonArray pages;
    pages.append(page(DeviceText::tr("General"), common.general));
    pages.append(page(DeviceText::tr("Driver"), common.driver));
    const auto append = [&](const Tab &tab) {
        if (tab.id == "efi") {
            if (!includeLocalEfi_) return;
            Document efiDoc = tab.document;
            for (auto &val : efiDoc.values) val.disclosure = Disclosure::Include;
            pages.append(page(tab.title, efiDoc));
            return;
        }
        pages.append(page(tab.title, tab.document));
    };
    const auto appendPcie = [&] {
        if (snapshot.device.subsystem == "pci" && snapshot.pcie.applicable)
            pages.append(page(DeviceText::tr("PCIe"), pcieReport(snapshot.device, snapshot.pcie, {})));
    };
    visitTabsAfterDriver(extra, append, appendPcie, [&] {
        pages.append(page(DeviceText::tr("Details"), common.details));
    });
    out.insert("pages", pages);
    return out;
}

} // namespace WebReport
