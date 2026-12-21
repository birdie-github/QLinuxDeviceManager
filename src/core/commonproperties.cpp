#include "commonproperties.h"
#include "devicelabel.h"
#include <QCoreApplication>
#include <QLocale>
#include <QStringList>
#include <cmath>
#include <cerrno>
#include <unistd.h>

QString formatMemorySize(quint64 bytes)
{
    constexpr quint64 KiB = 1024, MiB = KiB * 1024, GiB = MiB * 1024;
    const QLocale locale;
    if (bytes < KiB) return locale.toString(bytes) + " B";
    if (bytes >= GiB) return locale.toString(double(bytes) / GiB, 'f', 1) + " GiB";

    const auto unit = bytes < MiB ? KiB : MiB;
    const double value = double(bytes) / unit;
    const bool whole = bytes % unit == 0 || bytes >= 100 * MiB;
    return (whole ? locale.toString(std::llround(value)) : locale.toString(value, 'f', 1))
        + (unit == KiB ? " KiB" : " MiB");
}

QString combineSources(const QStringList &sources)
{
    QStringList lines;
    for (const auto &source : sources)
        if (!source.trimmed().isEmpty() && !lines.contains(source))
            lines.append(source);
    return lines.join('\n');
}

QString propertyReadValue(const Attribute &a)
{
    switch (a.state) {
    case ReadState::Available:
        return a.value.isEmpty() ? QCoreApplication::translate("PropertiesDialog", "Empty value") : a.value;
    case ReadState::Unavailable: return QCoreApplication::translate("PropertiesDialog", "Unavailable");
    case ReadState::PermissionDenied: return QCoreApplication::translate("PropertiesDialog", "Permission denied");
    case ReadState::Removed: return QCoreApplication::translate("PropertiesDialog", "Device removed");
    case ReadState::Unsupported: return QCoreApplication::translate("PropertiesDialog", "Unsupported");
    case ReadState::NotApplicable: return QCoreApplication::translate("PropertiesDialog", "Not applicable");
    case ReadState::Error:
        switch (a.error) {
        case ETIMEDOUT: return QCoreApplication::translate("PropertiesDialog", "Query timed out (errno %1)").arg(a.error);
        case EOVERFLOW: return QCoreApplication::translate("PropertiesDialog", "Data exceeds supported limits (errno %1)").arg(a.error);
        case EAGAIN: return QCoreApplication::translate("PropertiesDialog", "Temporarily unavailable; retry the query (errno %1)").arg(a.error);
        case EINVAL:
        case EPROTO: return QCoreApplication::translate("PropertiesDialog", "Invalid data or query (errno %1)").arg(a.error);
        case ECANCELED: return QCoreApplication::translate("PropertiesDialog", "Query cancelled (errno %1)").arg(a.error);
        default: return QCoreApplication::translate("PropertiesDialog", "Read error (errno %1)").arg(a.error);
        }
    }
    return {};
}
static bool suggestRootForRead(const Attribute &attribute)
{
    return attribute.state == ReadState::PermissionDenied && geteuid() != 0;
}

QString administrativeReadValue(const Attribute &attribute)
{
    return suggestRootForRead(attribute)
        ? QCoreApplication::translate("PropertiesDialog", "⚠️ Requires root access")
        : propertyReadValue(attribute);
}

QString administrativeReadHint(const Attribute &attribute)
{
    if (suggestRootForRead(attribute))
        return QCoreApplication::translate("PropertiesDialog",
            "To read this property, run the application as root (for example, with sudo).");
    if (attribute.state == ReadState::PermissionDenied)
        return QCoreApplication::translate("PropertiesDialog",
            "Access is blocked even as root. Check the system's access policy.");
    return {};
}

QString propertyGroupTitle(PropertyGroup group)
{
    switch (group) {
    case PropertyGroup::KernelDriver: return QCoreApplication::translate("PropertiesDialog", "Kernel driver");
    case PropertyGroup::InstalledModule: return QCoreApplication::translate("PropertiesDialog", "Installed module");
    case PropertyGroup::Inventory: return QCoreApplication::translate("PropertiesDialog", "Inventory");
    case PropertyGroup::Firmware: return QCoreApplication::translate("PropertiesDialog", "Firmware");
    default: return {};
    }
}

QString PropertyEntry::qualifiedLabel() const
{
    if (group == PropertyGroup::Inventory) return label;
    const auto title = propertyGroupTitle(group);
    return title.isEmpty() ? label : title + " " + label;
}

QVector<PropertyEntry> commonPropertyEntries(const CommonProperties &snapshot, bool removed)
{
    using Group = PropertyGroup;
    QVector<PropertyEntry> entries;
    const Device &d = snapshot.device;
    const bool efi = d.subsystem == "efivarfs";
    const Attribute notApplicable {ReadState::NotApplicable, {}, 0};
    const auto raw = [&](const QString &id) { return snapshot.values.value(id); };
    const auto general = [&](const QString &id, const QString &label, const QString &value,
                             const QString &source, ReadState state = ReadState::Available, int error = 0) {
        entries.append({id, label, value, source, false, Group::General, state, error});
    };
    general("name", QCoreApplication::translate("PropertiesDialog", "Device name"), deviceDisplayName(d), d.nameSource);
    general("category", QCoreApplication::translate("PropertiesDialog", "Category"), categoryLabel(d.category), QCoreApplication::translate("PropertiesDialog", "Application grouping"));
    Attribute manufacturer;
    QString manufacturerSource;
    if (efi) manufacturer = notApplicable;
    else {
        for (const QString &id : {QStringLiteral("sysfs/manufacturer"), QStringLiteral("sysfs/vendor_name"),
                                 QStringLiteral("acpi/vendor"),
                                 QStringLiteral("udev/ID_VENDOR_FROM_DATABASE"), QStringLiteral("udev/ID_VENDOR")}) {
            const Attribute candidate = raw(id);
            if (candidate.state == ReadState::Available && !candidate.value.isEmpty()) {
                manufacturer = candidate; manufacturerSource = snapshot.sources.value(id); break;
            }
            if (candidate.state == ReadState::PermissionDenied || candidate.state == ReadState::Error) {
                manufacturer = candidate; manufacturerSource = snapshot.sources.value(id); break;
            }
        }
        if (manufacturer.state == ReadState::Unavailable) {
            for (const QString &key : {QStringLiteral("ID_VENDOR_FROM_DATABASE"), QStringLiteral("ID_VENDOR")}) {
                if (d.properties.value(key).isEmpty()) continue;
                manufacturer = {ReadState::Available, d.properties.value(key), 0};
                manufacturerSource = d.propertySources.value(key, QStringLiteral("udev: %1 (%2)").arg(key, d.path));
                break;
            }
        }
    }
    general("manufacturer", QCoreApplication::translate("PropertiesDialog", "Manufacturer"), propertyReadValue(manufacturer), manufacturerSource, manufacturer.state, manufacturer.error);
    Attribute bus = raw("udev/ID_BUS");
    if (bus.state != ReadState::Available) bus = raw("driver/bus");
    if (efi) bus = notApplicable;
    general("bus", QCoreApplication::translate("PropertiesDialog", "Bus / subsystem"), efi ? propertyReadValue(bus)
        : bus.state == ReadState::Available ? bus.value + " / " + d.subsystem : d.subsystem,
        QCoreApplication::translate("PropertiesDialog", "Device udev metadata and direct driver bus"), efi ? ReadState::NotApplicable : ReadState::Available);
    general("location", QCoreApplication::translate("PropertiesDialog", "Location"), efi ? d.parentPath : d.path, QCoreApplication::translate("PropertiesDialog", "Kernel path"));
    QString status;
    if (removed) status = QCoreApplication::translate("PropertiesDialog", "Removed or replaced; showing a snapshot.");
    else if (snapshot.state != ReadState::Available) status = QCoreApplication::translate("PropertiesDialog", "Inventory snapshot; properties unverified.");
    else {
        status = QCoreApplication::translate("PropertiesDialog", "Present at last property read.");
        if (!efi) {
            const Attribute binding = raw("driver/name");
            status += '\n' + (binding.state == ReadState::Available
                ? binding.value.isEmpty() ? QCoreApplication::translate("PropertiesDialog", "No driver bound; not necessarily a fault.") : QCoreApplication::translate("PropertiesDialog", "Driver bound: %1").arg(binding.value)
                : QCoreApplication::translate("PropertiesDialog", "Driver binding: %1").arg(propertyReadValue(binding)));
            const Attribute authorization = raw("sysfs/authorized");
            if (authorization.state == ReadState::Available && authorization.value == "0") status += '\n' + QCoreApplication::translate("PropertiesDialog", "USB device/interface is unauthorized.");
            else if (authorization.state == ReadState::Available && authorization.value == "1") status += '\n' + QCoreApplication::translate("PropertiesDialog", "USB device/interface is authorized.");
            else if (authorization.state == ReadState::PermissionDenied || authorization.state == ReadState::Error)
                status += '\n' + QCoreApplication::translate("PropertiesDialog", "USB authorization: %1").arg(propertyReadValue(authorization));
        }
    }
    general("status", QCoreApplication::translate("PropertiesDialog", "Device status"), status, QCoreApplication::translate("PropertiesDialog", "Observed presence, binding and USB authorization only"));
    Attribute binding = snapshot.values.value("driver/name", d.driver.isEmpty() ? Attribute()
        : Attribute{ReadState::Available, d.driver, 0});
    if (efi) binding = notApplicable;
    const QString driverName = !efi && binding.state == ReadState::Available && binding.value.isEmpty()
        ? QCoreApplication::translate("PropertiesDialog", "No driver bound") : propertyReadValue(binding);
    general("driver/name", QCoreApplication::translate("PropertiesDialog", "Kernel driver"), driverName, efi ? QString() : d.path + "/driver", binding.state, binding.error);
    QStringList identifiers;
    // Keep the raw modalias in advanced Details. Only expose decoded ACPI IDs here.
    if (d.subsystem == "acpi" || d.subsystem == "platform" || d.subsystem == "i2c") {
        const Attribute alias = snapshot.values.value("udev/MODALIAS",
            d.properties.contains("MODALIAS")
                ? Attribute{ReadState::Available, d.properties.value("MODALIAS"), 0} : Attribute());
        if (alias.state == ReadState::Available && alias.value.startsWith("acpi:")) {
            const QStringList ids = alias.value.mid(5).split(':', Qt::SkipEmptyParts);
            if (!ids.isEmpty()) identifiers.append(
                QCoreApplication::translate("PropertiesDialog", "ACPI identifiers: %1").arg(ids.join(", ")));
        }
    }
    for (const QString &key : {QStringLiteral("PCI_ID"), QStringLiteral("PCI_SUBSYS_ID"), QStringLiteral("PRODUCT"),
                             QStringLiteral("ID_VENDOR_ID"), QStringLiteral("ID_MODEL_ID"), QStringLiteral("ID_SERIAL_SHORT")}) {
        const Attribute a = snapshot.values.value("udev/" + key,
            d.properties.contains(key) ? Attribute{ReadState::Available, d.properties.value(key), 0} : Attribute());
        if (a.state == ReadState::Available && !a.value.isEmpty()) identifiers.append(key + ": " + a.value);
    }
    for (const QString &key : {QStringLiteral("vendor"), QStringLiteral("device"), QStringLiteral("idVendor"),
                             QStringLiteral("idProduct"), QStringLiteral("serial"), QStringLiteral("hid"), QStringLiteral("uid")}) {
        const Attribute a = raw("sysfs/" + key);
        if (a.state != ReadState::Unavailable && !(a.state == ReadState::Available && a.value.isEmpty()))
            identifiers.append(key + ": " + propertyReadValue(a));
    }
    general("identifiers", QCoreApplication::translate("PropertiesDialog", "Hardware identifiers"), efi ? propertyReadValue(notApplicable)
        : identifiers.isEmpty() ? QCoreApplication::translate("PropertiesDialog", "Unavailable") : identifiers.join('\n'), QCoreApplication::translate("PropertiesDialog", "Selected udev and direct sysfs identifiers"),
        efi ? ReadState::NotApplicable : identifiers.isEmpty() ? ReadState::Unavailable : ReadState::Available);
    const Attribute fallback = efi || (binding.state == ReadState::Available && binding.value.isEmpty())
        ? notApplicable : Attribute();
    const auto field = [&](Group group, const QString &id, const QString &label) {
        const auto a = snapshot.values.value(id, fallback);
        entries.append({id, label, propertyReadValue(a), snapshot.sources.value(id), false, group, a.state, a.error});
    };

    entries.append({"driver/binding", QCoreApplication::translate("PropertiesDialog", "Driver"), driverName, efi ? QString() : d.path + "/driver",
                    false, Group::KernelDriver, binding.state, binding.error});
    field(Group::KernelDriver, "driver/bus", QCoreApplication::translate("PropertiesDialog", "Bus"));
    field(Group::KernelDriver, "module/name", QCoreApplication::translate("PropertiesDialog", "Module"));
    const auto type = snapshot.values.value("module/type", fallback);
    QString value = propertyReadValue(type);
    QString explanation;
    if (type.state == ReadState::Available) {
        value = QCoreApplication::translate("PropertiesDialog", "Modular");
        explanation = QCoreApplication::translate("PropertiesDialog", "The kernel reports a module initialization state.");
    } else if (type.state == ReadState::Unavailable) {
        value = QCoreApplication::translate("PropertiesDialog", "Undetermined");
        explanation = QCoreApplication::translate("PropertiesDialog", "A missing module link or version does not prove a built-in driver.");
    }
    entries.append({"module/type", QCoreApplication::translate("PropertiesDialog", "Type"), value, snapshot.sources.value("module/type"), false,
                    Group::KernelDriver, type.state, type.error, explanation});
    field(Group::KernelDriver, "module/runtime_version", QCoreApplication::translate("PropertiesDialog", "Running version"));

    field(Group::InstalledModule, "module/filename", QCoreApplication::translate("PropertiesDialog", "Filename"));
    field(Group::InstalledModule, "module/version", QCoreApplication::translate("PropertiesDialog", "Version"));
    field(Group::InstalledModule, "module/description", QCoreApplication::translate("PropertiesDialog", "Description"));
    field(Group::InstalledModule, "module/author", QCoreApplication::translate("PropertiesDialog", "Author"));
    field(Group::InstalledModule, "module/license", QCoreApplication::translate("PropertiesDialog", "License"));

    field(Group::Firmware, "module/firmware", QCoreApplication::translate("PropertiesDialog", "Declared files"));
    const auto revision = snapshot.values.value("sysfs/firmware_rev",
        d.subsystem == "nvme" ? Attribute() : notApplicable);
    entries.append({"sysfs/firmware_rev", QCoreApplication::translate("PropertiesDialog", "Device revision"), propertyReadValue(revision),
                    snapshot.sources.value("sysfs/firmware_rev"), false, Group::Firmware, revision.state, revision.error});
    return entries;
}

void appendIdentity(QVector<PropertyEntry> &entries, const Device &d)
{
    const bool efi = d.subsystem == "efivarfs";
    const auto add = [&](const QString &id, const QString &label, const QString &value,
                         const QString &source, bool advanced, ReadState state = ReadState::Available, int error = 0) {
        entries.append({id, label, value, source, advanced, PropertyGroup::Detail, state, error});
    };
    add("path", QCoreApplication::translate("PropertiesDialog", "Full kernel path"), d.path, {}, true);
    add("parent", QCoreApplication::translate("PropertiesDialog", "Parent device path"),
        d.parentPath.isEmpty() ? QCoreApplication::translate("PropertiesDialog", "Unavailable") : d.parentPath,
        QCoreApplication::translate("PropertiesDialog", "Recorded ancestry"), efi,
        d.parentPath.isEmpty() ? ReadState::Unavailable : ReadState::Available);
    add("raw_name", QCoreApplication::translate("PropertiesDialog", "Original name"), d.name, d.nameSource, true);
    add("name_source", QCoreApplication::translate("PropertiesDialog", "Name source"), d.nameSource, {}, true);
    add("sysname", QCoreApplication::translate("PropertiesDialog", "Kernel name"), d.sysname, {}, true);
    add("devtype", QCoreApplication::translate("PropertiesDialog", "Device type"), d.devtype, {}, true);
}

void appendInventory(QVector<PropertyEntry> &entries, const Device &d, const CommonProperties *current)
{
    QStringList keys = d.properties.keys();
    keys.sort();
    for (const auto &key : keys) {
        // A fresh read, even a failed one, supersedes inventory metadata.
        if (current && current->values.contains("udev/" + key)) continue;
        const auto label = current ? QCoreApplication::translate("PropertiesDialog", "Inventory: %1").arg(key) : key;
        entries.append({"inventory/" + key, label, d.properties.value(key),
                        d.propertySources.value(key, QStringLiteral("inventory udev metadata")),
                        true, PropertyGroup::Inventory});
    }
    keys = d.attributes.keys();
    keys.sort();
    for (const auto &key : keys) {
        const auto value = d.attributes.value(key);
        const auto label = current ? QCoreApplication::translate("PropertiesDialog", "Inventory attribute: %1").arg(key) : key;
        entries.append({"inventory/sysfs/" + key, label, propertyReadValue(value),
                        QCoreApplication::translate("PropertiesDialog", "Last inventory; see name source for derived naming metadata"),
                        true, PropertyGroup::Inventory, value.state, value.error});
    }
}
