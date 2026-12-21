#include "builders.h"
#include "shared.h"
#include "propertytext.h"

namespace DeviceReport {
CommonReports commonReports(const DeviceProperties &snapshot, bool removed)
{
    CommonReports pages;
    const auto entries = propertyEntries(snapshot, removed);
    pages.general = propertyForm(entries, 0);
    pages.driver = propertyForm(entries, 1);
    auto &details = pages.details;
    details.mode = Document::Mode::Values;
    details.selectorLabel = tr("&Property:");
    details.advancedCaption = tr("Show &advanced properties");
    details.copySelected = tr("Copy selection");
    details.copyValue = tr("Copy value");
    if (snapshot.device.subsystem == "efivarfs") details.preferredId = QStringLiteral("efi/hex");

    for (const auto &entry : entries) {
        if (!isDetailsProperty(entry, snapshot.device)) continue;
        const QString source = entry.source.isEmpty() ? QString() : tr("Source: %1").arg(entry.source);
        details.values.append(Value{entry.id, entry.label, entry.value, source, detailsPropertyStatus(entry),
                                    entry.advanced, entry.id == "efi/hex"});
    }
    return pages;
}
}
