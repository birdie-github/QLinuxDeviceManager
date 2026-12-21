#include "builders.h"
#include "shared.h"
#include "propertytext.h"

#include <initializer_list>
#include <utility>

namespace DeviceReport {
namespace {
Document driverReport(const QVector<PropertyEntry> &entries, const DeviceProperties &snapshot)
{
    QHash<QString, const PropertyEntry *> properties;
    for (const auto &entry : entries)
        if (entry.tab == 1) properties.insert(entry.id, &entry);

    Document doc;
    struct RowSpec { const char *id; QString label; };
    const auto group = [&](const QString &title, std::initializer_list<RowSpec> rows,
                           const QString &hint = {}) {
        Section section;
        section.title = title;
        section.hint = hint;
        bool useful = false;
        for (const auto &row : rows) {
            const auto *entry = properties.value(QString::fromLatin1(row.id));
            if (!entry || entry->state == ReadState::NotApplicable) continue;

            auto state = entry->state;
            QString value = entry->value;
            QString source = entry->source;
            if (entry->id == "module/type" && entry->state == ReadState::Available) {
                // The common entry includes the explanation in its display text.
                const auto type = snapshot.values.value(entry->id);
                state = type.state;
                if (state == ReadState::Removed || state == ReadState::Unsupported) {
                    value = propertyReadValue(type);
                } else {
                    value = state == ReadState::Available ? tr("Modular") : tr("Undetermined");
                    source = combineSources({entry->value, source});
                }
            }
            section.field(row.label, value, source);
            // Keep partial results and failures, including permission errors.
            if (state != ReadState::Unavailable) useful = true;
        }
        if (useful) doc.sections.push_back(std::move(section));
    };

    group(tr("Kernel driver"), {
        {"driver/binding", tr("Driver")},
        {"driver/bus", tr("Bus")},
        {"module/name", tr("Module")},
        {"module/type", tr("Type")},
        {"module/runtime_version", tr("Running version")}
    });
    group(tr("Installed module"), {
        {"module/filename", tr("Filename")},
        {"module/version", tr("Version")},
        {"module/description", tr("Description")},
        {"module/author", tr("Author")},
        {"module/license", tr("License")}
    }, tr("After an update, the installed module may differ from the one currently loaded."));
    group(tr("Firmware"), {
        {"module/firmware", tr("Declared files")},
        {"sysfs/firmware_rev", tr("Device revision")}
    }, tr("Declared filenames do not indicate which firmware is loaded or its version."));

    if (doc.sections.empty())
        doc.group(tr("Kernel driver"))->field({}, tr("No driver information available."));
    return doc;
}
} // namespace

CommonReports commonReports(const DeviceProperties &snapshot, bool removed)
{
    CommonReports pages;
    const auto entries = propertyEntries(snapshot, removed);
    pages.general = propertyForm(entries, 0);
    pages.driver = driverReport(entries, snapshot);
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
