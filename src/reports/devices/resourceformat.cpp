#include "resourceformat.h"
#include "reports/valueformat.h"
#include <QCoreApplication>
#include <QStringList>

namespace {
struct PropertiesDialogText { Q_DECLARE_TR_FUNCTIONS(PropertiesDialog) };
QString resourceKey(const DeviceResource &r)
{
    return QStringLiteral("%1:%2:%3:%4:%5:%6")
        .arg(r.source).arg(static_cast<int>(r.type)).arg(r.index).arg(r.start).arg(r.end).arg(r.mode);
}
}
QString pnpDisabledNotice(const QString &state)
{
    return state == "disabled" ? QCoreApplication::translate("PropertiesDialog", "PnP device disabled") : QString();
}

FormattedResource formatDeviceResource(const DeviceResource &resource, const QString &pnpState)
{
    FormattedResource out;
    out.group = QString::number(static_cast<int>(resource.type));
    switch (resource.type) {
    case DeviceResource::Type::Memory: out.type = PropertiesDialogText::tr("Memory range"); break;
    case DeviceResource::Type::Io: out.type = PropertiesDialogText::tr("I/O range"); break;
    case DeviceResource::Type::Irq: out.type = PropertiesDialogText::tr("IRQ"); break;
    case DeviceResource::Type::Dma: out.type = PropertiesDialogText::tr("DMA channel"); break;
    case DeviceResource::Type::Bus: out.type = PropertiesDialogText::tr("Bus range"); break;
    }
    switch (resource.allocation) {
    case DeviceResource::Allocation::Assigned:
        if (resource.type == DeviceResource::Type::Irq || resource.type == DeviceResource::Type::Dma)
            out.setting = QString::number(resource.start);
        else {
            const int width = resource.type == DeviceResource::Type::Memory ? 16 : 4;
            out.setting = QStringLiteral("%1 – %2").arg(resource.start, width, 16, QLatin1Char('0'))
                .arg(resource.end, width, 16, QLatin1Char('0')).toUpper();
        }
        break;
    case DeviceResource::Allocation::Unassigned: out.setting = PropertiesDialogText::tr("Unassigned"); break;
    case DeviceResource::Allocation::Disabled: out.setting = PropertiesDialogText::tr("Disabled"); break;
    case DeviceResource::Allocation::Unavailable: out.setting = PropertiesDialogText::tr("Address unavailable (zeroed or masked)"); break;
    }
    if (resource.pci) {
        if (resource.index < 6) out.details.append(PropertiesDialogText::tr("BAR %1").arg(resource.index));
        else if (resource.index == 6) out.details.append(PropertiesDialogText::tr("Expansion ROM"));
        else out.details.append(PropertiesDialogText::tr("PCI resource %1").arg(resource.index));
    }
    // Decode only stable flags; never interpret overlap or BUSY as a conflict.
    if (resource.flags & 0x00002000) out.details.append(PropertiesDialogText::tr("Prefetchable"));
    if (resource.flags & 0x00004000) out.details.append(PropertiesDialogText::tr("Read-only"));
    if (resource.flags & 0x00100000) out.details.append(PropertiesDialogText::tr("64-bit memory"));
    if (resource.flags & 0x00200000) out.details.append(PropertiesDialogText::tr("Bridge window"));
    if (resource.pci)
        out.details.append(PropertiesDialogText::tr("Flags: %1").arg(QStringLiteral("0x%1").arg(resource.flags, 0, 16)));
    if (resource.mode == "msi") out.details.append(QStringLiteral("MSI"));
    else if (resource.mode == "msix") out.details.append(QStringLiteral("MSI-X"));
    else if (resource.mode == "reported") out.details.append(PropertiesDialogText::tr("Reported irq attribute; active mode not established"));
    const auto notice = pnpDisabledNotice(pnpState);
    if (!notice.isEmpty()) out.details.append(notice);
    return out;
}
QVector<ResourceRow> resourceRows(const DeviceResources &data)
{
    QVector<ResourceRow> result;
    result.reserve(data.items.size() + data.issues.size());
    for (const DeviceResource &resource : data.items) {
        const FormattedResource formatted = formatDeviceResource(resource, data.pnpState);
        result.append({resourceKey(resource), formatted.type, formatted.setting,
                       formatted.details.join(QStringLiteral("; ")), resource.source, formatted.group});
    }
    for (const ResourceIssue &problem : data.issues)
        result.append({QStringLiteral("issue:") + problem.source, PropertiesDialogText::tr("Resource metadata"),
                       propertyReadValue(problem.error), PropertiesDialogText::tr("Read or parse failed"), problem.source, QStringLiteral("issues")});
    // Preserve multiple identical reported rows without colliding projection keys.
    QHash<QString, int> duplicates;
    for (ResourceRow &row : result) {
        const QString key = row.key;
        row.key += ':' + QString::number(duplicates[key]++);
    }
    return result;
}
bool sameDeviceResources(const std::shared_ptr<const DeviceResources> &a,
                         const std::shared_ptr<const DeviceResources> &b)
{
    if (a == b) return true;
    static const DeviceResources empty;
    const DeviceResources &left = a ? *a : empty;
    const DeviceResources &right = b ? *b : empty;
    if (left.pnpState != right.pnpState || left.items.size() != right.items.size()
        || left.issues.size() != right.issues.size()) return false;
    for (qsizetype i = 0; i < left.items.size(); ++i) {
        const auto &x = left.items.at(i), &y = right.items.at(i);
        if (x.type != y.type || x.allocation != y.allocation || x.start != y.start || x.end != y.end
            || x.flags != y.flags || x.index != y.index || x.pci != y.pci || x.mode != y.mode
            || x.source != y.source) return false;
    }
    for (qsizetype i = 0; i < left.issues.size(); ++i) {
        const auto &x = left.issues.at(i), &y = right.issues.at(i);
        if (x.source != y.source || x.error.state != y.error.state || x.error.value != y.error.value
            || x.error.error != y.error.error) return false;
    }
    return true;
}
