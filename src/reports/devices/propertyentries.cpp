#include "propertyentries.h"
#include "collectors/inventory/devicelabel.h"
#include "reports/valueformat.h"
#include <QCoreApplication>
#include <QStringList>

namespace {
struct Text { Q_DECLARE_TR_FUNCTIONS(PropertiesDialog) };
}

QString propertyGroupTitle(PropertyGroup group)
{
    switch (group) {
    case PropertyGroup::KernelDriver: return Text::tr("Kernel driver");
    case PropertyGroup::InstalledModule: return Text::tr("Installed module");
    case PropertyGroup::Inventory: return Text::tr("Inventory");
    case PropertyGroup::Firmware: return Text::tr("Firmware");
    case PropertyGroup::General:
    case PropertyGroup::Binding:
    case PropertyGroup::Detail:
        return {};
    }
    return {};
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
    QStringList identifiers, uniqueIds;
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
        if (a.state == ReadState::Available && !a.value.isEmpty()) {
            auto &target = key == "ID_SERIAL_SHORT" ? uniqueIds : identifiers;
            target.append(key + ": " + a.value);
        }
    }
    for (const QString &key : {QStringLiteral("vendor"), QStringLiteral("device"), QStringLiteral("idVendor"),
                             QStringLiteral("idProduct"), QStringLiteral("serial"), QStringLiteral("hid"), QStringLiteral("uid")}) {
        const Attribute a = raw("sysfs/" + key);
        if (a.state != ReadState::Unavailable && !(a.state == ReadState::Available && a.value.isEmpty())) {
            auto &target = (key == "serial" || key == "uid") ? uniqueIds : identifiers;
            target.append(key + ": " + propertyReadValue(a));
        }
    }
    general("identifiers", Text::tr("Hardware identifiers"), efi ? propertyReadValue(notApplicable)
        : identifiers.isEmpty() ? Text::tr("Unavailable") : identifiers.join('\n'), Text::tr("Selected udev and direct sysfs identifiers"),
        efi ? ReadState::NotApplicable : identifiers.isEmpty() ? ReadState::Unavailable : ReadState::Available);
    if (!efi && !uniqueIds.isEmpty())
        general("unique_ids", Text::tr("Unique identifiers"), uniqueIds.join('\n'),
                Text::tr("Selected udev and direct sysfs identifiers"));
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
