#include "builders.h"
#include "reports/valueformat.h"
#include "collectors/devices/devicematch.h"
#include "commonpages.h"
#include "propertytext.h"

namespace DeviceReport {
CommonReports commonReports(const DeviceProperties &snapshot, bool removed)
{
    CommonReports pages;
    const auto entries = propertyEntries(snapshot, removed);
    pages.general = general(entries);
    pages.driver = driver(entries);
    auto &details = pages.details;
    details.mode = Document::Mode::Values;
    details.selectorLabel = tr("&Property:");
    details.advancedCaption = tr("Show &advanced properties");
    details.copySelected = tr("Copy selection");
    details.copyValue = tr("Copy value");
    if (DeviceMatch::efi(snapshot.device)) details.preferredId = QStringLiteral("efi/hex");

    for (const auto &entry : entries) {
        if (!isDetailsProperty(entry, snapshot.device)) continue;
        const QString source = combineSources({entry.explanation,
            entry.source.isEmpty() ? QString() : tr("Source: %1").arg(entry.source)});
        details.values.append(Value{entry.id, entry.qualifiedLabel(), entry.value, source, detailsPropertyStatus(entry),
                                    entry.advanced, entry.id == "efi/hex"});
    }
    return pages;
}
}
