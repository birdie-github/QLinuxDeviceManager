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
    details.selectorLabel = DeviceText::tr("&Property:");
    details.advancedCaption = DeviceText::tr("Show &advanced properties");
    details.copySelected = DeviceText::tr("Copy selection");
    details.copyValue = DeviceText::tr("Copy value");
    if (DeviceMatch::efi(snapshot.device)) details.preferredId = QStringLiteral("efi/hex");

    for (const auto &entry : entries) {
        if (!isDetailsProperty(entry, snapshot.device)) continue;
        const QString source = combineSources({entry.explanation,
            entry.source.isEmpty() ? QString() : DeviceText::tr("Source: %1").arg(entry.source)});
        details.values.append(Value{entry.id, entry.qualifiedLabel(), entry.value, source, detailsPropertyStatus(entry),
                                    entry.advanced, entry.id == "efi/hex"});
        if (DeviceMatch::efi(snapshot.device)) continue;
        if (entry.id == "category" || entry.id == "bus" || entry.id == "status"
            || entry.id == "driver/name" || entry.id == "devtype" || entry.id == "sysfs/class"
            || entry.id == "sysfs/vendor" || entry.id == "sysfs/device" || entry.id == "sysfs/revision")
            details.values.last().disclosure = Disclosure::Include;
        else if (entry.id == "sysname" || entry.id == "raw_name" || entry.id == "path"
                 || entry.id == "parent" || entry.id == "driver/path" || entry.id == "name")
            details.values.last().disclosure = Disclosure::Private;
    }
    return pages;
}
}
