#include "core/commonproperties.h"
#include "devices/devicelabel.h"
#include <QCoreApplication>
#include <QLocale>
#include <QStringList>
#include <cmath>
#include <cerrno>
#include <unistd.h>

namespace {
struct Text { Q_DECLARE_TR_FUNCTIONS(PropertiesDialog) };
}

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
        return a.value.isEmpty() ? Text::tr("Empty value") : a.value;
    case ReadState::Unavailable: return Text::tr("Unavailable");
    case ReadState::PermissionDenied: return Text::tr("Permission denied");
    case ReadState::Removed: return Text::tr("Device removed");
    case ReadState::Unsupported: return Text::tr("Unsupported");
    case ReadState::NotApplicable: return Text::tr("Not applicable");
    case ReadState::Error:
        switch (a.error) {
        case ETIMEDOUT: return Text::tr("Query timed out (errno %1)").arg(a.error);
        case EOVERFLOW: return Text::tr("Data exceeds supported limits (errno %1)").arg(a.error);
        case EAGAIN: return Text::tr("Temporarily unavailable; retry the query (errno %1)").arg(a.error);
        case EINVAL:
        case EPROTO: return Text::tr("Invalid data or query (errno %1)").arg(a.error);
        case ECANCELED: return Text::tr("Query cancelled (errno %1)").arg(a.error);
        default: return Text::tr("Read error (errno %1)").arg(a.error);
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
        ? Text::tr("⚠️ Requires root access")
        : propertyReadValue(attribute);
}

QString administrativeReadHint(const Attribute &attribute)
{
    if (suggestRootForRead(attribute))
        return Text::tr(
            "To read this property, run the application as root (for example, with sudo).");
    if (attribute.state == ReadState::PermissionDenied)
        return Text::tr(
            "Access is blocked even as root. Check the system's access policy.");
    return {};
}

QString propertyGroupTitle(PropertyGroup group)
{
    switch (group) {
    case PropertyGroup::KernelDriver: return Text::tr("Kernel driver");
    case PropertyGroup::InstalledModule: return Text::tr("Installed module");
    case PropertyGroup::Inventory: return Text::tr("Inventory");
    case PropertyGroup::Firmware: return Text::tr("Firmware");
    default: return {};
    }
}

QString PropertyEntry::qualifiedLabel(const QString &separator) const
{
    if (group == PropertyGroup::Binding) return propertyGroupTitle(PropertyGroup::KernelDriver);
    if (group == PropertyGroup::Inventory) return label;
    const auto title = propertyGroupTitle(group);
    return title.isEmpty() ? label : title + separator + label;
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
    general("name", Text::tr("Device name"), deviceDisplayName(d), d.nameSource);
    general("category", Text::tr("Category"), categoryLabel(d.category), Text::tr("Application grouping"));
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
    general("manufacturer", Text::tr("Manufacturer"), propertyReadValue(manufacturer), manufacturerSource, manufacturer.state, manufacturer.error);
    Attribute bus = raw("udev/ID_BUS");
    if (bus.state != ReadState::Available) bus = raw("driver/bus");
    if (efi) bus = notApplicable;
    general("bus", Text::tr("Bus / subsystem"), efi ? propertyReadValue(bus)
        : bus.state == ReadState::Available ? bus.value + " / " + d.subsystem : d.subsystem,
        Text::tr("Device udev metadata and direct driver bus"), efi ? ReadState::NotApplicable : ReadState::Available);
    general("location", Text::tr("Location"), efi ? d.parentPath : d.path, Text::tr("Kernel path"));
    QString status;
    if (removed) status = Text::tr("Removed or replaced; showing a snapshot.");
    else if (snapshot.state != ReadState::Available) status = Text::tr("Inventory snapshot; properties unverified.");
    else {
        status = Text::tr("Present at last property read.");
        if (!efi) {
            const Attribute binding = raw("driver/name");
            status += '\n' + (binding.state == ReadState::Available
                ? binding.value.isEmpty() ? Text::tr("No driver bound; not necessarily a fault.") : Text::tr("Driver bound: %1").arg(binding.value)
                : Text::tr("Driver binding: %1").arg(propertyReadValue(binding)));
            const Attribute authorization = raw("sysfs/authorized");
            if (authorization.state == ReadState::Available && authorization.value == "0") status += '\n' + Text::tr("USB device/interface is unauthorized.");
            else if (authorization.state == ReadState::Available && authorization.value == "1") status += '\n' + Text::tr("USB device/interface is authorized.");
            else if (authorization.state == ReadState::PermissionDenied || authorization.state == ReadState::Error)
                status += '\n' + Text::tr("USB authorization: %1").arg(propertyReadValue(authorization));
        }
    }
    general("status", Text::tr("Device status"), status, Text::tr("Observed presence, binding and USB authorization only"));
    Attribute binding = snapshot.values.value("driver/name", d.driver.isEmpty() ? Attribute()
        : Attribute{ReadState::Available, d.driver, 0});
    if (efi) binding = notApplicable;
    const QString driverName = !efi && binding.state == ReadState::Available && binding.value.isEmpty()
        ? Text::tr("No driver bound") : propertyReadValue(binding);
    entries.append({"driver/name", Text::tr("Driver"), driverName,
                    efi ? QString() : d.path + "/driver", false, Group::Binding, binding.state, binding.error});
    QStringList identifiers;
    // Keep the raw modalias in advanced Details. Only expose decoded ACPI IDs here.
    if (d.subsystem == "acpi" || d.subsystem == "platform" || d.subsystem == "i2c") {
        const Attribute alias = snapshot.values.value("udev/MODALIAS",
            d.properties.contains("MODALIAS")
                ? Attribute{ReadState::Available, d.properties.value("MODALIAS"), 0} : Attribute());
        if (alias.state == ReadState::Available && alias.value.startsWith("acpi:")) {
            const QStringList ids = alias.value.mid(5).split(':', Qt::SkipEmptyParts);
            if (!ids.isEmpty()) identifiers.append(
                Text::tr("ACPI identifiers: %1").arg(ids.join(", ")));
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
    general("identifiers", Text::tr("Hardware identifiers"), efi ? propertyReadValue(notApplicable)
        : identifiers.isEmpty() ? Text::tr("Unavailable") : identifiers.join('\n'), Text::tr("Selected udev and direct sysfs identifiers"),
        efi ? ReadState::NotApplicable : identifiers.isEmpty() ? ReadState::Unavailable : ReadState::Available);
    const Attribute fallback = efi || (binding.state == ReadState::Available && binding.value.isEmpty())
        ? notApplicable : Attribute();
    const auto field = [&](Group group, const QString &id, const QString &label) {
        const auto a = snapshot.values.value(id, fallback);
        entries.append({id, label, propertyReadValue(a), snapshot.sources.value(id), false, group, a.state, a.error});
    };

    field(Group::KernelDriver, "driver/bus", Text::tr("Bus"));
    field(Group::KernelDriver, "module/name", Text::tr("Module"));
    const auto type = snapshot.values.value("module/type", fallback);
    QString value = propertyReadValue(type);
    QString explanation;
    if (type.state == ReadState::Available) {
        value = Text::tr("Modular");
        explanation = Text::tr("The kernel reports a module initialization state.");
    } else if (type.state == ReadState::Unavailable) {
        value = Text::tr("Undetermined");
        explanation = Text::tr("A missing module link or version does not prove a built-in driver.");
    }
    entries.append({"module/type", Text::tr("Type"), value, snapshot.sources.value("module/type"), false,
                    Group::KernelDriver, type.state, type.error, explanation});
    field(Group::KernelDriver, "module/runtime_version", Text::tr("Running version"));

    field(Group::InstalledModule, "module/filename", Text::tr("Filename"));
    field(Group::InstalledModule, "module/version", Text::tr("Version"));
    field(Group::InstalledModule, "module/description", Text::tr("Description"));
    field(Group::InstalledModule, "module/author", Text::tr("Author"));
    field(Group::InstalledModule, "module/license", Text::tr("License"));

    field(Group::Firmware, "module/firmware", Text::tr("Declared files"));
    const auto revision = snapshot.values.value("sysfs/firmware_rev",
        d.subsystem == "nvme" ? Attribute() : notApplicable);
    entries.append({"sysfs/firmware_rev", Text::tr("Device revision"), propertyReadValue(revision),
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
    add("path", Text::tr("Full kernel path"), d.path, {}, true);
    add("parent", Text::tr("Parent device path"),
        d.parentPath.isEmpty() ? Text::tr("Unavailable") : d.parentPath,
        Text::tr("Recorded ancestry"), efi,
        d.parentPath.isEmpty() ? ReadState::Unavailable : ReadState::Available);
    add("raw_name", Text::tr("Original name"), d.name, d.nameSource, true);
    add("name_source", Text::tr("Name source"), d.nameSource, {}, true);
    add("sysname", Text::tr("Kernel name"), d.sysname, {}, true);
    add("devtype", Text::tr("Device type"), d.devtype, {}, true);
}

void appendInventory(QVector<PropertyEntry> &entries, const Device &d, const CommonProperties *current)
{
    QStringList keys = d.properties.keys();
    keys.sort();
    for (const auto &key : keys) {
        // A fresh read, even a failed one, supersedes inventory metadata.
        if (current && current->values.contains("udev/" + key)) continue;
        const auto label = current ? Text::tr("Inventory: %1").arg(key) : key;
        entries.append({"inventory/" + key, label, d.properties.value(key),
                        d.propertySources.value(key, QStringLiteral("inventory udev metadata")),
                        true, PropertyGroup::Inventory});
    }
    keys = d.attributes.keys();
    keys.sort();
    for (const auto &key : keys) {
        const auto value = d.attributes.value(key);
        const auto label = current ? Text::tr("Inventory attribute: %1").arg(key) : key;
        entries.append({"inventory/sysfs/" + key, label, propertyReadValue(value),
                        Text::tr("Last inventory; see name source for derived naming metadata"),
                        true, PropertyGroup::Inventory, value.state, value.error});
    }
}
