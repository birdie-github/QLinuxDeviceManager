#include "builders.h"
#include "storagepresentation.h"

namespace DeviceReport {
namespace {
void fields(Content &content, const QVector<StorageDisplayField> &values)
{
    for (const auto &field : values) {
        const auto hint = field.tooltip.isEmpty() ? field.source : field.tooltip + "\n\n" + field.source;
        content.field(field.label, field.value, hint);
    }
}

void groups(Body &body, const QVector<StorageDisplayGroup> &sections)
{
    for (const auto &section : sections) fields(*body.group(section.title), section.fields);
}

Table attributes(const QVector<StorageDisplayAtaAttribute> &values)
{
    Table table({tr("ID"), tr("Name"), tr("Current"), tr("Worst"), tr("Threshold"), tr("Interpreted value"), tr("Flags")});
    table.numericColumns = {0, 2, 3, 4, 6};
    table.selectRows = true;
    table.noticeTitle = tr("SMART counter information");
    table.headerHints = {
        tr("Attribute ID; the drive-specific name is the authoritative identifier."),
        tr("UDisks2's drive-specific attribute identifier."),
        tr("Current normalized value; not necessarily a percentage."),
        tr("Worst normalized value reported by the drive."),
        tr("Drive-reported normalized threshold."),
        tr("UDisks2 interpreted value or smartctl raw counter, as labeled. See the value tooltip for its source and units."),
        tr("Raw attribute flags: bit 0 indicates pre-failure/old-age; bit 1 indicates online/offline collection.")
    };
    for (const auto &attr : values) {
        Row row;
        row.cells = {attr.id, attr.name, attr.current, attr.worst, attr.threshold, attr.interpreted, attr.flags};
        row.hint = attr.source;
        row.info.resize(row.cells.size());
        row.info[5] = {attr.interpretedTooltip, attr.counterNotice};
        table.rows.append(std::move(row));
    }
    return table;
}

Entry record(const StorageDisplayRow &row)
{
    Entry entry;
    entry.id = row.id;
    entry.title = row.name;
    entry.hint = row.source;
    entry.copyText = storageRowsText({row});
    return entry;
}
}

void appendStorageTabs(QVector<Tab> &result, const DeviceProperties &snapshot)
{
    const auto &path = snapshot.device.path;
    const auto data = storagePresentation(snapshot.storage, path);
    const QString scope = tr("Read-only metadata snapshot. Each entity is a separate layer; capacities are not added. "
        "Kernel and UDisks2 block records are merged only by their exact device-number mapping. "
        "Source paths remain in tooltips and copied text. Deep search includes native metadata only.");
    Document overview;
    overview.heading = tr("ℹ️ Storage snapshot for this device");
    overview.hint = scope + "\n\n" + data.notes;
    overview.copyCaption = tr("Copy storage overview");
    groups(overview, data.overviewGroups);
    overview.copyOverride = storageGroupsText(data.overviewGroups);
    if (!data.notes.isEmpty()) overview.copyOverride += "\n\n" + data.notes;
    result.append(Tab{"storage", tr("Storage"), std::move(overview), Placement::Related});

    Document volumes;
    volumes.mode = Document::Mode::Summary;
    volumes.heading = tr("ℹ️ Related volumes and mounts");
    volumes.hint = scope + '\n' + tr("Related volumes may span several drives. Mount points cover only the application "
        "mount namespace. No filesystem is probed, mounted or unlocked.") + "\n\n" + data.notes;
    volumes.summaryHeaders = {tr("Device / label"), tr("Layer"), tr("Capacity"), tr("Content"), tr("Mount points")};
    volumes.preferredId = path;
    volumes.detailsAction = tr("Volume details…");
    volumes.detailsTitle = tr("Volume details");
    volumes.detailsCopy = tr("Copy volume details");
    volumes.sizeKey = QStringLiteral("volume_details");
    volumes.copySelected = tr("Copy selected volume");
    volumes.copyCaption = tr("Copy all volumes");
    for (const auto &row : data.volumes) {
        auto entry = record(row);
        entry.cells = {row.name, row.kind, row.capacity, row.filesystem, row.mounts};
        fields(*entry.group(row.name), row.fields);
        volumes.entries.append(std::move(entry));
    }
    result.append(Tab{"volumes", tr("Volumes"), std::move(volumes), Placement::Related});

    Document health;
    health.mode = Document::Mode::Selector;
    health.heading = tr("ℹ️ Cached drive health");
    health.hint = tr("Cached UDisks2 health only, separate from device operational status. "
        "Reload does not request SMART updates or self-tests. Missing evidence is unavailable; "
        "no reported warning does not guarantee health. Related drives are shown separately.") + "\n\n" + data.notes;
    health.selectorLabel = tr("&Drive:");
    health.preferredId = data.preferredHealthDrive;
    health.emptyText = tr("Cached health unavailable.");
    health.copySelected = tr("Copy selected drive health");
    health.copyCaption = tr("Copy all drive health");
    for (const auto &row : data.health) {
        auto entry = record(row);
        if (!row.fields.isEmpty()) fields(*entry.group(tr("Health")), row.fields);
        groups(entry, row.healthGroups);
        if (!row.ataAttributes.isEmpty())
            entry.group(tr("ATA SMART attributes"))->table(attributes(row.ataAttributes));
        health.entries.append(std::move(entry));
    }
    result.append(Tab{"health", tr("Health"), std::move(health), Placement::Related});
}
}
