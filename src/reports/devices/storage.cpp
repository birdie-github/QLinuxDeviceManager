#include "builders.h"
#include "storagepresentation.h"

namespace DeviceReport {
void appendStorageTabs(QVector<Tab> &result, const DeviceProperties &snapshot)
{
    const auto &path = snapshot.device.path;
    auto data = storagePresentation(snapshot.storage, path);
    const QString scope = DeviceText::tr("Read-only metadata snapshot. Each entity is a separate layer; capacities are not added. "
        "Kernel and UDisks2 block records are merged only by their exact device-number mapping. "
        "Source paths remain in tooltips and copied text. Deep search includes native metadata only.");
    Document overview;
    overview.hint = scope + "\n\n" + data.notes;
    appendStorageGroups(overview, data.overviewGroups);
    if (!data.notes.isEmpty()) overview.copyFooter = '\n' + data.notes;
    result.append(Tab{"storage", DeviceText::tr("Storage"), std::move(overview), Placement::Related});

    Document volumes;
    volumes.mode = Document::Mode::Summary;
    volumes.hint = scope + '\n' + DeviceText::tr("Related volumes may span several drives. Mount points cover only the application "
        "mount namespace. No filesystem is probed, mounted or unlocked.") + "\n\n" + data.notes;
    volumes.summaryHeaders = {DeviceText::tr("Device / label"), DeviceText::tr("Layer"), DeviceText::tr("Capacity"), DeviceText::tr("Content"), DeviceText::tr("Mount points")};
    volumes.headersDisclosure = Disclosure::Include;
    volumes.privateColumns = {0, 4};
    volumes.preferredId = path;
    volumes.detailsAction = DeviceText::tr("Volume details…");
    volumes.detailsTitle = DeviceText::tr("Volume details");
    volumes.detailsCopy = DeviceText::tr("Copy volume details");
    volumes.copySelected = DeviceText::tr("Copy selected volume");
    volumes.entries = std::move(data.volumes);
    for (auto &volume : volumes.entries) volume.disclosure = Disclosure::Private;
    result.append(Tab{"volumes", DeviceText::tr("Volumes"), std::move(volumes), Placement::Related});

    Document health;
    health.mode = Document::Mode::Selector;
    health.notice = DeviceText::tr("Cached drive health");
    health.hint = DeviceText::tr("UDisks2 supplies cached health data. Properties may also read raw ATA counters with smartctl. "
        "Reload does not request SMART updates or self-tests. Missing evidence is unavailable. "
        "A drive can fail without reporting a warning. Related drives are shown separately.") + "\n\n" + data.notes;
    health.selectorLabel = DeviceText::tr("&Drive:");
    health.preferredId = data.preferredHealthDrive;
    health.emptyText = DeviceText::tr("Cached health unavailable.");
    health.copySelected = DeviceText::tr("Copy selected drive health");
    health.noticeDisclosure = health.emptyDisclosure = Disclosure::Include;
    health.entries = std::move(data.health);
    for (auto &drive : health.entries) drive.disclosure = Disclosure::Private;
    result.append(Tab{"health", DeviceText::tr("Health"), std::move(health), Placement::Related});
}
}
