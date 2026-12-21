#include "builders.h"
#include "propertytext.h"

namespace DeviceReport {
CommonReports commonReports(const DeviceProperties &snapshot, bool removed)
{
    CommonReports pages;
    pages.general.mode = pages.driver.mode = Document::Mode::Form;
    auto &details = pages.details;
    details.mode = Document::Mode::Values;
    details.selectorLabel = tr("&Property:");
    details.advancedCaption = tr("Show &advanced properties");
    details.copySelected = tr("Copy selection");
    details.copyValue = tr("Copy value");
    details.copyCaption = tr("Copy all values");
    if (snapshot.device.subsystem == "efivarfs") details.preferredId = QStringLiteral("efi/hex");

    for (const auto &entry : propertyEntries(snapshot, removed)) {
        if (entry.tab == 0 || entry.tab == 1) {
            auto &form = entry.tab == 0 ? pages.general : pages.driver;
            form.values.append(Value{entry.id, entry.label + ':', entry.value, entry.source, {}});
        }
        if (!isDetailsProperty(entry, snapshot.device)) continue;
        const QString source = entry.source.isEmpty() ? QString() : tr("Source: %1").arg(entry.source);
        details.values.append(Value{entry.id, entry.label, entry.value, source, detailsPropertyStatus(entry),
                                    entry.advanced, entry.id == "efi/hex"});
    }
    return pages;
}
}
