#include "events.h"
#include "builders.h"

namespace DeviceReport {
namespace {
QString eventDescription(const DeviceEvent &event)
{
    if (event.action == "add") return DeviceText::tr("Device addition observed");
    if (event.action == "remove") return DeviceText::tr("Device removal observed");
    if (event.action == "change") return DeviceText::tr("Device change reported");
    if (event.action == "bind") return DeviceText::tr("Driver binding reported");
    if (event.action == "unbind") return DeviceText::tr("Driver unbinding reported");
    if (event.action == "move") return DeviceText::tr("Device path move reported");
    if (event.action == "online") return DeviceText::tr("Device online event reported");
    if (event.action == "offline") return DeviceText::tr("Device offline event reported");
    return DeviceText::tr("udev action: %1").arg(event.action);
}
QString eventText(const DeviceEvent &event)
{
    const auto value = [](const QString &text) {
        return text.isEmpty() ? DeviceText::tr("Unavailable in event payload") : text;
    };
    // Format each field once so a literal "%9" in a device string cannot
    // become a later QString::arg placeholder.
    return QStringList {
        DeviceText::tr("Observed: %1").arg(event.observed.toString(Qt::ISODateWithMs)),
        DeviceText::tr("Elapsed since monitor startup: %1 ms").arg(event.elapsedMs),
        DeviceText::tr("Source: live udev observation"),
        DeviceText::tr("Action: %1").arg(value(event.action)),
        DeviceText::tr("Description: %1").arg(eventDescription(event)),
        DeviceText::tr("Kernel path: %1").arg(event.path),
        DeviceText::tr("Subsystem: %1").arg(value(event.subsystem)),
        DeviceText::tr("Device type: %1").arg(value(event.devtype)),
        DeviceText::tr("Driver in event payload: %1").arg(value(event.driver)),
        DeviceText::tr("udev sequence: %1").arg(event.sequence ? QString::number(event.sequence) : value(QString())),
        DeviceText::tr("Initialization stamp: %1").arg(value(event.initialized)),
        DeviceText::tr("Local instance token: %1").arg(event.instance),
        DeviceText::tr("Previous path: %1").arg(value(event.oldPath))
    }.join('\n');
}
}

Document EventReport::report() const
{
    Document doc;
    doc.mode = Document::Mode::Rows;
    doc.notice = DeviceText::tr("Live udev events since the application started");
    doc.hint = scope_;
    if (removed_) doc.hint += '\n' + DeviceText::tr("Removed/replaced device: retained events are a read-only instance snapshot.");
    if (rows_.isEmpty()) doc.hint += '\n' + DeviceText::tr("No retained live events for this instance. This does not establish that the device has had no errors.");
    doc.copyPreamble.append(doc.hint);
    doc.summaryHeaders = {DeviceText::tr("Observed time"), DeviceText::tr("Event type"), DeviceText::tr("Description")};
    doc.copySelected = DeviceText::tr("Copy selection");
    doc.hasRowDetails = true;
    doc.rows = rows_;
    return doc;
}

Document EventReport::markRemoved()
{
    removed_ = true;
    return report();
}

Document EventReport::update(const Device &device, const DeviceEventsSnapshot &history, const QString &monitorNote)
{
    // A late removal observation may arrive after a property read detected removal.
    // Accept only the old token, retaining its rows even after global eviction.
    scope_ = DeviceText::tr("Live udev events since %1. Receipt times; exact device instance only. "
        "Latest %3 events per device; %2 retained globally. Historical logs are not queried.")
        .arg(history.started.isValid() ? history.started.toString(Qt::ISODate) : DeviceText::tr("monitor startup"))
        .arg(DeviceEventsSnapshot::Limit).arg(DeviceEventsSnapshot::PerDeviceLimit);
    if (history.evicted) scope_ += '\n' + DeviceText::tr("%1 older events evicted from the global history.").arg(history.evicted);
    if (history.unassociated) scope_ += '\n' + DeviceText::tr("%1 events could not be associated safely with an inventory instance.").arg(history.unassociated);
    if (history.gaps) scope_ += '\n' + DeviceText::tr("%1 event-identity resets after monitor failures/losses; coverage is incomplete.").arg(history.gaps);
    if (!history.monitoring) scope_ += '\n' + DeviceText::tr("Live event monitoring is unavailable. Viewing and retained events remain available.");
    if (!monitorNote.isEmpty()) scope_ += '\n' + monitorNote;
    if (!device.eventInstance) scope_ += '\n' + DeviceText::tr("No safe live-event association is available for this instance.");
    if (device.subsystem == "efivarfs") scope_ += '\n' + DeviceText::tr("EFI variables are reconciled by inventory scans; libudev does not supply their value-change history.");
    QVector<DeviceEvent> next;
    for (auto it = history.records.crbegin(); it != history.records.crend(); ++it) {
        if (!device.eventInstance || it->instance != device.eventInstance || it->path != device.path) continue;
        next.append(*it);
        if (next.size() == DeviceEventsSnapshot::PerDeviceLimit) break;
    }
    if (removed_) {
        for (const DeviceEvent &old : displayed_) {
            bool retained = false;
            for (const DeviceEvent &event : next)
                if (event.sequence == old.sequence && event.elapsedMs == old.elapsedMs
                    && event.observed == old.observed && event.action == old.action) { retained = true; break; }
            if (!retained && next.size() < DeviceEventsSnapshot::PerDeviceLimit) next.append(old);
        }
    }
    bool unchanged = next.size() == displayed_.size();
    for (int i = 0; unchanged && i < next.size(); ++i) {
        const DeviceEvent &a = next.at(i);
        const DeviceEvent &b = displayed_.at(i);
        unchanged = a.sequence == b.sequence && a.elapsedMs == b.elapsedMs && a.observed == b.observed
            && a.action == b.action && a.path == b.path && a.instance == b.instance;
    }
    if (unchanged) return report();
    displayed_ = std::move(next);
    rows_ = {};
    rows_.reserve(displayed_.size());
    for (const auto &event : std::as_const(displayed_)) {
        Row entry;
        entry.id = QStringLiteral("%1:%2:%3:%4:%5").arg(event.instance).arg(event.sequence)
            .arg(event.elapsedMs).arg(event.observed.toMSecsSinceEpoch()).arg(event.action);
        entry.cells = {event.observed.toString(Qt::ISODateWithMs), event.action, eventDescription(event)};
        entry.copyText = eventText(event);
        rows_.append(std::move(entry));
    }
    return report();
}
}
