#include "reports/valueformat.h"
#include "collectors/devices/devicematch.h"
#include "propertytext.h"
#include "efitext.h"
#include <QCoreApplication>
#include <QStringList>

QString detailsPropertyStatus(const PropertyEntry &entry)
{
    if (entry.state == ReadState::Available)
        return entry.value.isEmpty() ? QCoreApplication::translate("PropertiesDialog", "Empty value").toLower() : QString();
    return propertyReadValue({entry.state, {}, entry.error}).toLower();
}

QVector<PropertyEntry> propertyEntries(const DeviceProperties &snapshot, bool removed)
{
    auto entries = commonPropertyEntries(snapshot, removed);
    const Device &d = snapshot.device;
    const bool efi = DeviceMatch::efi(d);
    const auto add = [&](const QString &id, const QString &label, const QString &value,
                           const QString &source = QString(), bool advanced = false,
                           ReadState state = ReadState::Available, int error = 0) {
        entries.append({id, label, value, source, advanced, PropertyGroup::Detail, state, error});
    };
    const auto raw = [&](const QString &id) { return snapshot.values.value(id); };
    // Interpreted facts plus curated raw values, keeping provenance beside each.
    appendIdentity(entries, d);
    if (!efi) add("driver/path", QCoreApplication::translate("PropertiesDialog", "Direct driver path"), propertyReadValue(raw("driver/path")),
        snapshot.sources.value("driver/path"), true, raw("driver/path").state, raw("driver/path").error);
    QStringList keys = snapshot.values.keys();
    keys.sort();
    for (const QString &key : keys) {
        if (!key.startsWith("udev/") && !key.startsWith("sysfs/")) continue;
        if (key == "sysfs/firmware_rev") continue; // Already exposed on the Driver tab.
        add(key, key, propertyReadValue(raw(key)), snapshot.sources.value(key), true, raw(key).state, raw(key).error);
    }
    appendInventory(entries, d, &snapshot);
    if (efi) {
        const Attribute hex = raw("efi/hex");
        const QString dump = efiSnapshotText(hex, snapshot.efiBytes, snapshot.efiTruncated);
        add("efi/hex", QCoreApplication::translate("PropertiesDialog", "UEFI variable — hex dump"), dump,
            QCoreApplication::translate("PropertiesDialog", "Complete efivarfs file bytes, including the attribute prefix; contents are not decoded."), false, hex.state, hex.error);
    }
    return entries;
}

// Storage identity and content belong to the storage tabs even in advanced mode.
// Generic device/bus/driver facts remain available for all device classes.
bool isDetailsProperty(const PropertyEntry &entry, const Device &device)
{
    if (device.subsystem != "block" && device.subsystem != "nvme") return true;
    QString key = entry.id;
    for (const QString &prefix : {QStringLiteral("inventory/sysfs/"), QStringLiteral("inventory/"),
                                  QStringLiteral("udev/"), QStringLiteral("sysfs/")}) {
        if (key.startsWith(prefix)) { key.remove(0, prefix.size()); break; }
    }
    for (const QString &prefix : {QStringLiteral("ID_FS_"), QStringLiteral("ID_PART_"),
                                  QStringLiteral("ID_ATA"), QStringLiteral("ID_NVME"),
                                  QStringLiteral("ID_SCSI"), QStringLiteral("ID_DRIVE_"), QStringLiteral("ID_CDROM"),
                                  QStringLiteral("DM_"), QStringLiteral("MD_"),
                                  QStringLiteral("queue/"), QStringLiteral("dm/"), QStringLiteral("md/")})
        if (key.startsWith(prefix)) return false;
    const QStringList keys {"ID_MODEL", "ID_MODEL_ENC", "ID_VENDOR", "ID_VENDOR_ENC",
        "ID_SERIAL", "ID_SERIAL_SHORT", "ID_REVISION", "ID_BUS", "ID_WWN", "ID_WWN_WITH_EXTENSION",
        "DEVNAME", "DISKSEQ", "size", "dev", "partition", "start", "ro", "removable",
        "model", "vendor", "serial", "rev", "firmware_rev", "wwid"};
    return !keys.contains(key);
}
