#include "smbios.h"
#include "internal.h"

#include <QCoreApplication>
#include <QFile>
#include <QLocale>
#include <QStringList>
#include <algorithm>
#include <cerrno>

namespace {
constexpr int kMaxDmiBytes = 4 * 1024 * 1024;
constexpr int kMaxSmbiosRecords = 1024;

struct SystemDialogText { Q_DECLARE_TR_FUNCTIONS(SystemDialog) };

quint8 u8At(const QByteArray &b, int off)
{
    return (off >= 0 && off < b.size()) ? static_cast<quint8>(static_cast<unsigned char>(b.at(off))) : 0;
}

quint16 u16At(const QByteArray &b, int off)
{
    if (off < 0 || off + 2 > b.size()) return 0;
    return static_cast<quint16>(u8At(b, off) | (static_cast<quint16>(u8At(b, off + 1)) << 8));
}

quint32 u32At(const QByteArray &b, int off)
{
    if (off < 0 || off + 4 > b.size()) return 0;
    return static_cast<quint32>(u8At(b, off))
        | (static_cast<quint32>(u8At(b, off + 1)) << 8)
        | (static_cast<quint32>(u8At(b, off + 2)) << 16)
        | (static_cast<quint32>(u8At(b, off + 3)) << 24);
}

quint64 u64At(const QByteArray &b, int off)
{
    if (off < 0 || off + 8 > b.size()) return 0;
    return static_cast<quint64>(u32At(b, off))
        | (static_cast<quint64>(u32At(b, off + 4)) << 32);
}

QString formatIecBytes(quint64 bytes)
{
    const QLocale locale;
    if (bytes >= (1ULL << 30) && (bytes % (1ULL << 30)) == 0)
        return QStringLiteral("%1 GiB").arg(locale.toString(bytes >> 30));
    if (bytes >= (1ULL << 20) && (bytes % (1ULL << 20)) == 0)
        return QStringLiteral("%1 MiB").arg(locale.toString(bytes >> 20));
    if (bytes >= (1ULL << 10) && (bytes % (1ULL << 10)) == 0)
        return QStringLiteral("%1 KiB").arg(locale.toString(bytes >> 10));
    return QStringLiteral("%1 B").arg(locale.toString(bytes));
}

QString smbiosTypeName(quint8 type)
{
    switch (type) {
    case 0: return SystemDialogText::tr("BIOS Information");
    case 1: return SystemDialogText::tr("System Information");
    case 2: return SystemDialogText::tr("Baseboard Information");
    case 3: return SystemDialogText::tr("System Enclosure / Chassis");
    case 4: return SystemDialogText::tr("Processor");
    case 5: return SystemDialogText::tr("Memory Controller");
    case 6: return SystemDialogText::tr("Memory Module");
    case 7: return SystemDialogText::tr("Cache");
    case 8: return SystemDialogText::tr("Port Connector");
    case 9: return SystemDialogText::tr("System Slot");
    case 10: return SystemDialogText::tr("On Board Devices");
    case 11: return SystemDialogText::tr("OEM Strings");
    case 12: return SystemDialogText::tr("System Configuration Options");
    case 13: return SystemDialogText::tr("BIOS Language");
    case 14: return SystemDialogText::tr("Group Associations");
    case 15: return SystemDialogText::tr("System Event Log");
    case 16: return SystemDialogText::tr("Physical Memory Array");
    case 17: return SystemDialogText::tr("Memory Device");
    case 18: return SystemDialogText::tr("32-Bit Memory Error");
    case 19: return SystemDialogText::tr("Memory Array Mapped Address");
    case 20: return SystemDialogText::tr("Memory Device Mapped Address");
    case 21: return SystemDialogText::tr("Built-in Pointing Device");
    case 22: return SystemDialogText::tr("Portable Battery");
    case 23: return SystemDialogText::tr("System Reset");
    case 24: return SystemDialogText::tr("Hardware Security");
    case 25: return SystemDialogText::tr("System Power Controls");
    case 26: return SystemDialogText::tr("Voltage Probe");
    case 27: return SystemDialogText::tr("Cooling Device");
    case 28: return SystemDialogText::tr("Temperature Probe");
    case 29: return SystemDialogText::tr("Electrical Current Probe");
    case 30: return SystemDialogText::tr("Out-of-Band Remote Access");
    case 31: return SystemDialogText::tr("Boot Integrity Services");
    case 32: return SystemDialogText::tr("System Boot");
    case 33: return SystemDialogText::tr("64-Bit Memory Error");
    case 34: return SystemDialogText::tr("Management Device");
    case 35: return SystemDialogText::tr("Management Device Component");
    case 36: return SystemDialogText::tr("Management Device Threshold");
    case 37: return SystemDialogText::tr("Memory Channel");
    case 38: return SystemDialogText::tr("IPMI Device");
    case 39: return SystemDialogText::tr("System Power Supply");
    case 40: return SystemDialogText::tr("Additional Information");
    case 41: return SystemDialogText::tr("Onboard Device");
    case 42: return SystemDialogText::tr("Management Controller Host Interface");
    case 43: return SystemDialogText::tr("TPM Device");
    case 44: return SystemDialogText::tr("Processor Additional Information");
    case 45: return SystemDialogText::tr("Firmware Inventory");
    case 46: return SystemDialogText::tr("String Property");
    default:
        return type >= 128 ? SystemDialogText::tr("OEM-specific") : SystemDialogText::tr("SMBIOS Type %1").arg(type);
    }
}

QString smbiosPortConnectorName(quint8 code)
{
    switch (code) {
    case 0x00: return {};
    case 0x01: return QStringLiteral("Centronics");
    case 0x02: return QStringLiteral("Mini Centronics");
    case 0x03: return SystemDialogText::tr("Proprietary");
    case 0x04: return QStringLiteral("DB-25 (male)");
    case 0x05: return QStringLiteral("DB-25 (female)");
    case 0x06: return QStringLiteral("DB-15 (male)");
    case 0x07: return QStringLiteral("DB-15 (female)");
    case 0x08: return QStringLiteral("DB-9 (male)");
    case 0x09: return QStringLiteral("DB-9 (female)");
    case 0x0a: return QStringLiteral("RJ-11");
    case 0x0b: return QStringLiteral("RJ-45");
    case 0x0f: return QStringLiteral("PS/2");
    case 0x10: return QStringLiteral("Infrared");
    case 0x12: return QStringLiteral("USB");
    case 0x18: return QStringLiteral("IEEE 1394");
    case 0x1c: return QStringLiteral("DB-15 (VGA)");
    case 0x1d: return QStringLiteral("DB-15 (female)");
    case 0x1e: return QStringLiteral("Mini-DIN");
    case 0x1f: return QStringLiteral("3.5 mm Jack");
    case 0x20: return QStringLiteral("BNC");
    case 0x21: return QStringLiteral("IEEE 1394");
    case 0x22: return QStringLiteral("SAS / SATA");
    case 0x23: return QStringLiteral("USB Type-C");
    default: return {};
    }
}

QString smbiosPortTypeName(quint8 code)
{
    switch (code) {
    case 0x00: return {};
    case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: return SystemDialogText::tr("Parallel Port");
    case 0x06: case 0x07: case 0x08: case 0x09: return SystemDialogText::tr("Serial Port");
    case 0x0a: return QStringLiteral("MIDI");
    case 0x0b: return SystemDialogText::tr("Joystick");
    case 0x0c: return QStringLiteral("SCSI");
    case 0x0d: return SystemDialogText::tr("Keyboard");
    case 0x0e: return SystemDialogText::tr("Mouse");
    case 0x0f: return QStringLiteral("SSA");
    case 0x10: return QStringLiteral("USB");
    case 0x11: return QStringLiteral("FireWire");
    case 0x17: return QStringLiteral("Modem");
    case 0x18: return SystemDialogText::tr("Network");
    case 0x19: return QStringLiteral("SATA");
    case 0x1a: return QStringLiteral("SCSI");
    case 0x1b: return QStringLiteral("SAS");
    case 0x1c: return SystemDialogText::tr("Video Port");
    case 0x1d: return SystemDialogText::tr("Audio Port");
    case 0x1e: return SystemDialogText::tr("Modem");
    case 0x1f: return SystemDialogText::tr("Network");
    case 0x20: return QStringLiteral("SATA");
    case 0x21: return QStringLiteral("SAS");
    case 0x22: return SystemDialogText::tr("MFDP (Multi-Function DisplayPort)");
    case 0x23: return QStringLiteral("Thunderbolt / USB-C");
    default: return {};
    }
}

QString smbiosOnboardTypeName(quint8 code)
{
    switch (code & 0x7fu) {
    case 0x01: return SystemDialogText::tr("Other");
    case 0x02: return SystemDialogText::tr("Unknown");
    case 0x03: return SystemDialogText::tr("Video");
    case 0x04: return QStringLiteral("SCSI Controller");
    case 0x05: return QStringLiteral("Ethernet");
    case 0x06: return QStringLiteral("Token Ring");
    case 0x07: return SystemDialogText::tr("Sound");
    case 0x08: return QStringLiteral("PATA Controller");
    case 0x09: return QStringLiteral("SATA Controller");
    case 0x0a: return QStringLiteral("SAS Controller");
    case 0x0b: return SystemDialogText::tr("Wireless LAN");
    case 0x0c: return QStringLiteral("Bluetooth");
    case 0x0d: return QStringLiteral("WWAN");
    case 0x0e: return QStringLiteral("eMMC");
    case 0x0f: return QStringLiteral("NVMe Controller");
    case 0x10: return QStringLiteral("UFS Controller");
    default: return SystemDialogText::tr("Type 0x%1").arg(code & 0x7fu, 2, 16, QLatin1Char('0'));
    }
}

QString smbiosMemoryTypeName(quint8 code)
{
    switch (code) {
    case 0x12: return QStringLiteral("DDR");
    case 0x13: return QStringLiteral("DDR2");
    case 0x18: return QStringLiteral("DDR3");
    case 0x1a: return QStringLiteral("DDR4");
    case 0x1b: return QStringLiteral("LPDDR");
    case 0x1c: return QStringLiteral("LPDDR2");
    case 0x1d: return QStringLiteral("LPDDR3");
    case 0x1e: return QStringLiteral("LPDDR4");
    case 0x22: return QStringLiteral("DDR5");
    case 0x23: return QStringLiteral("LPDDR5");
    default: return {};
    }
}

QString smbiosEccName(quint8 code)
{
    switch (code) {
    case 0x03: return SystemDialogText::tr("None");
    case 0x04: return SystemDialogText::tr("Parity");
    case 0x05: return SystemDialogText::tr("Single-bit ECC");
    case 0x06: return SystemDialogText::tr("Multi-bit ECC");
    case 0x07: return QStringLiteral("CRC");
    default: return {};
    }
}

QString smbiosSlotUsageName(quint8 code)
{
    switch (code) {
    case 0x03: return SystemDialogText::tr("Available");
    case 0x04: return SystemDialogText::tr("In Use");
    case 0x05: return SystemDialogText::tr("Unavailable");
    default: return {};
    }
}

QString smbiosBatteryChemistry(quint8 code)
{
    switch (code) {
    case 0x03: return QStringLiteral("Lead Acid");
    case 0x04: return QStringLiteral("NiCd");
    case 0x05: return QStringLiteral("NiMH");
    case 0x06: return QStringLiteral("Li-ion");
    case 0x07: return QStringLiteral("Zinc-Air");
    case 0x08: return QStringLiteral("Li-Poly");
    default: return {};
    }
}

QString smbiosBootStatus(quint8 code)
{
    switch (code) {
    case 0: return SystemDialogText::tr("No errors detected");
    case 1: return SystemDialogText::tr("No bootable media");
    case 2: return SystemDialogText::tr("Operating system failed to load");
    case 3: return SystemDialogText::tr("Firmware-detected hardware failure");
    case 4: return SystemDialogText::tr("OS-detected hardware failure");
    case 5: return SystemDialogText::tr("User-requested boot");
    case 6: return SystemDialogText::tr("System security violation");
    case 7: return SystemDialogText::tr("Previously-requested image");
    case 8: return SystemDialogText::tr("System watchdog timer expired");
    default: return SystemDialogText::tr("Status 0x%1").arg(code, 2, 16, QLatin1Char('0'));
    }
}

QString smbiosFirmwareState(quint8 code)
{
    switch (code) {
    case 3: return SystemDialogText::tr("Disabled");
    case 4: return SystemDialogText::tr("Enabled");
    case 5: return SystemDialogText::tr("Absent");
    case 6: return SystemDialogText::tr("Standby Offline");
    case 7: return SystemDialogText::tr("Standby Spare");
    case 8: return SystemDialogText::tr("Unavailable Offline");
    default: return {};
    }
}

QString formatPciBdf(quint16 seg, quint8 bus, quint8 devfn)
{
    if (seg == 0xffff && bus == 0xff && devfn == 0xff)
        return {};
    return QStringLiteral("%1:%2:%3.%4")
        .arg(seg, 4, 16, QLatin1Char('0'))
        .arg(bus, 2, 16, QLatin1Char('0'))
        .arg(devfn >> 3, 2, 16, QLatin1Char('0'))
        .arg(devfn & 0x07);
}

quint64 biosRomBytes(const QByteArray &body)
{
    if (body.size() < 0x12 || u8At(body, 0) != 0) return 0;
    const quint8 size = u8At(body, 0x09);
    if (size != 0xff) return (size + 1ULL) << 16;
    if (body.size() < 0x1a) return 0;
    const quint16 extended = u16At(body, 0x18);
    const quint64 count = extended & 0x3fff;
    switch (extended >> 14) {
    case 0: return count << 20; // MiB
    case 1: return count << 30; // GiB
    default: return 0; // Reserved unit
    }
}

void decodeRecord(SmbiosRecord &rec, const SystemInternal::SmbiosFrame &frame)
{
    const auto &body = frame.body;
    const quint8 type = rec.type;
    QString &details = rec.details;
    const auto addPart = [&](const QString &text) {
        if (!text.isEmpty())
            rec.summarySegments.append({text, {}, false});
    };
    const auto addSensitiveValue = [&](const QString &value) {
        if (!value.isEmpty() && !rec.sensitiveValues.contains(value))
            rec.sensitiveValues.append(value);
    };
    const auto addSerial = [&](const QString &ser) {
        if (ser.isEmpty()) return;
        rec.summarySegments.append({SystemDialogText::tr("Serial %1"), ser, true});
        addSensitiveValue(ser);
    };
    const QLocale locale;

    switch (type) {
    case 0: { // BIOS Information
        const QString vendor = frame.stringAt(0x04);
        const QString ver = frame.stringAt(0x05);
        const QString date = frame.stringAt(0x08);
        if (!vendor.isEmpty()) addPart(vendor);
        if (!ver.isEmpty()) addPart(SystemDialogText::tr("Version %1").arg(ver));
        if (!date.isEmpty()) addPart(date);
        const quint64 romBytes = biosRomBytes(body);
        if (romBytes > 0) addPart(SystemDialogText::tr("%1 ROM").arg(formatIecBytes(romBytes)));
        if (body.size() >= 0x14 && (u8At(body, 0x13) & 0x08u))
            addPart(QStringLiteral("UEFI"));
        break;
    }
    case 1: { // System Information
        const QString mfg = frame.stringAt(0x04);
        const QString prod = frame.stringAt(0x05);
        const QString ver = frame.stringAt(0x06);
        const QString ser = frame.stringAt(0x07);
        const QString sku = body.size() >= 0x1a ? frame.stringAt(0x19) : QString();
        const QString fam = body.size() >= 0x1b ? frame.stringAt(0x1a) : QString();
        if (!mfg.isEmpty()) addPart(mfg);
        if (!prod.isEmpty()) addPart(prod);
        if (!ver.isEmpty()) addPart(ver);
        if (!sku.isEmpty()) addPart(SystemDialogText::tr("SKU %1").arg(sku));
        addSerial(ser);
        if (!fam.isEmpty()) details = SystemDialogText::tr("Family: %1").arg(fam);
        break;
    }
    case 2: { // Baseboard Information
        const QString mfg = frame.stringAt(0x04);
        const QString prod = frame.stringAt(0x05);
        const QString ver = frame.stringAt(0x06);
        const QString ser = frame.stringAt(0x07);
        if (!mfg.isEmpty()) addPart(mfg);
        if (!prod.isEmpty()) addPart(prod);
        if (!ver.isEmpty()) addPart(SystemDialogText::tr("Rev %1").arg(ver));
        addSerial(ser);
        addSensitiveValue(frame.stringAt(0x08)); // Asset tag
        break;
    }
    case 3: { // Chassis
        const QString mfg = frame.stringAt(0x04);
        const QString ch = decodeChassisType(u8At(body, 0x05));
        const QString ser = frame.stringAt(0x07);
        if (!mfg.isEmpty()) addPart(mfg);
        if (!ch.isEmpty()) addPart(ch);
        addSerial(ser);
        addSensitiveValue(frame.stringAt(0x08)); // Asset tag
        break;
    }
    case 4: { // Processor
        addSensitiveValue(frame.stringAt(0x20)); // Serial
        addSensitiveValue(frame.stringAt(0x21)); // Asset tag
        addSensitiveValue(frame.stringAt(0x22)); // Part number
        const QString ver = frame.stringAt(0x10);
        const QString sock = frame.stringAt(0x04);
        const QString sockType = body.size() >= 0x33 ? frame.stringAt(0x32) : QString();
        if (!ver.isEmpty()) addPart(ver);
        if (!sockType.isEmpty() && !sock.isEmpty() && sockType != sock)
            addPart(SystemDialogText::tr("Socket %1 (%2)").arg(sockType, sock));
        else if (!sockType.isEmpty())
            addPart(SystemDialogText::tr("Socket %1").arg(sockType));
        else if (!sock.isEmpty())
            addPart(SystemDialogText::tr("Socket %1").arg(sock));
        if (body.size() >= 0x26) {
            const quint16 cores = (u8At(body, 0x23) == 0xff && body.size() >= 0x2c)
                ? u16At(body, 0x2a) : u8At(body, 0x23);
            const quint16 threads = (u8At(body, 0x25) == 0xff && body.size() >= 0x30)
                ? u16At(body, 0x2e) : u8At(body, 0x25);
            if (cores > 0 && threads > 0)
                addPart(SystemDialogText::tr("%1 cores / %2 threads").arg(cores).arg(threads));
            else if (cores > 0)
                addPart(SystemDialogText::tr("%1 cores").arg(cores));
        }
        const quint16 maxMhz = u16At(body, 0x14);
        const quint16 curMhz = u16At(body, 0x16);
        if (maxMhz > 0) addPart(SystemDialogText::tr("Max %1 MHz").arg(locale.toString(maxMhz)));
        if (curMhz > 0) details = SystemDialogText::tr("Current speed: %1 MHz").arg(locale.toString(curMhz));
        break;
    }
    case 7: { // Cache
        const QString desig = frame.stringAt(0x04);
        if (!desig.isEmpty()) addPart(desig);
        if (body.size() >= 0x0b) {
            const quint16 cfg = u16At(body, 0x05);
            const int level = (cfg & 0x07u) + 1;
            if (desig.isEmpty()) addPart(QStringLiteral("L%1").arg(level));
            quint64 instBytes = 0;
            const quint16 inst16 = u16At(body, 0x09);
            if (inst16 == 0xffff && body.size() >= 0x1b) {
                const quint32 inst32 = u32At(body, 0x17);
                const quint64 gran = (inst32 & 0x80000000u) ? 65536ULL : 1024ULL;
                instBytes = static_cast<quint64>(inst32 & 0x7fffffffu) * gran;
            } else if (inst16 > 0) {
                const quint64 gran = (inst16 & 0x8000u) ? 65536ULL : 1024ULL;
                instBytes = static_cast<quint64>(inst16 & 0x7fffu) * gran;
            }
            if (instBytes > 0) addPart(formatIecBytes(instBytes));
        }
        break;
    }
    case 8: { // Port Connector
        const QString intRef = frame.stringAt(0x04);
        const QString extRef = frame.stringAt(0x06);
        const QString intConn = smbiosPortConnectorName(u8At(body, 0x05));
        const QString extConn = smbiosPortConnectorName(u8At(body, 0x07));
        const QString portType = smbiosPortTypeName(u8At(body, 0x08));
        if (!extRef.isEmpty() && !intRef.isEmpty() && extRef.compare(intRef, Qt::CaseInsensitive) != 0)
            addPart(QStringLiteral("%1 (%2)").arg(extRef, intRef));
        else if (!extRef.isEmpty())
            addPart(extRef);
        else if (!intRef.isEmpty())
            addPart(intRef);
        if (!portType.isEmpty()) addPart(portType);
        const QString conn = !extConn.isEmpty() ? extConn : intConn;
        if (!conn.isEmpty() && conn.compare(portType, Qt::CaseInsensitive) != 0)
            addPart(conn);
        break;
    }
    case 9: { // System Slot
        const QString desig = frame.stringAt(0x04);
        const QString usage = smbiosSlotUsageName(u8At(body, 0x07));
        if (!desig.isEmpty()) addPart(desig);
        if (!usage.isEmpty()) addPart(usage);
        if (body.size() >= 0x11) {
            const QString bdf = formatPciBdf(u16At(body, 0x0d), u8At(body, 0x0f), u8At(body, 0x10));
            if (!bdf.isEmpty()) addPart(QStringLiteral("PCI %1").arg(bdf));
        }
        break;
    }
    case 10: { // On Board Devices (legacy)
        const int count = (body.size() - 4) / 2;
        for (int idx = 0; idx < count; ++idx) {
            const quint8 dt = u8At(body, 4 + idx * 2);
            const QString desc = frame.stringAt(5 + idx * 2);
            const QString typeLabel = smbiosOnboardTypeName(dt);
            const QString state = (dt & 0x80u) ? SystemDialogText::tr("Enabled") : SystemDialogText::tr("Disabled");
            addPart(desc.isEmpty()
                        ? QStringLiteral("%1 (%2)").arg(typeLabel, state)
                        : QStringLiteral("%1 · %2 (%3)").arg(desc, typeLabel, state));
        }
        if (!rec.summarySegments.isEmpty())
            rec.multilineSummary = true;
        break;
    }
    case 13: { // BIOS Language
        const quint8 count = u8At(body, 0x04);
        const QString current = body.size() >= 0x16 ? frame.stringAt(0x15) : QString();
        if (!current.isEmpty()) addPart(SystemDialogText::tr("Active: %1").arg(current));
        if (count > 0) addPart(SystemDialogText::tr("%1 installed").arg(count));
        const auto &all = frame.strings;
        if (!all.isEmpty()) details = all.join(QStringLiteral(", "));
        break;
    }
    case 14: { // Group Associations
        const QString groupName = frame.stringAt(0x04);
        const int items = (body.size() >= 5) ? (body.size() - 5) / 3 : 0;
        if (!groupName.isEmpty()) addPart(groupName);
        if (items > 0) addPart(items == 1 ? SystemDialogText::tr("1 item") : SystemDialogText::tr("%1 items").arg(items));
        break;
    }
    case 16: { // Physical Memory Array
        const quint32 maxKb = u32At(body, 0x07);
        quint64 maxBytes = 0;
        if (maxKb == 0x80000000u && body.size() >= 0x17)
            maxBytes = u64At(body, 0x0f);
        else if (maxKb > 0)
            maxBytes = static_cast<quint64>(maxKb) * 1024ULL;
        if (maxBytes > 0) addPart(SystemDialogText::tr("Max %1").arg(formatIecBytes(maxBytes)));
        const quint16 ndev = u16At(body, 0x0d);
        if (ndev > 0) addPart(ndev == 1 ? SystemDialogText::tr("1 slot") : SystemDialogText::tr("%1 slots").arg(ndev));
        const QString ecc = smbiosEccName(u8At(body, 0x06));
        if (!ecc.isEmpty()) addPart(SystemDialogText::tr("ECC: %1").arg(ecc));
        break;
    }
    case 17: { // Memory Device
        const QString loc = frame.stringAt(0x10);
        const QString bank = frame.stringAt(0x11);
        if (!loc.isEmpty() && !bank.isEmpty())
            addPart(QStringLiteral("%1 (%2)").arg(loc, bank));
        else if (!loc.isEmpty())
            addPart(loc);
        else if (!bank.isEmpty())
            addPart(bank);
        const quint16 sizeWord = u16At(body, 0x0c);
        quint64 bytes = 0;
        if (sizeWord == 0x7fff && body.size() >= 0x20) {
            bytes = static_cast<quint64>(u32At(body, 0x1c) & 0x7fffffffu) * 1024ULL * 1024ULL;
        } else if (sizeWord > 0 && sizeWord != 0xffff) {
            const quint64 unit = (sizeWord & 0x8000u) ? 1024ULL : (1024ULL * 1024ULL);
            bytes = static_cast<quint64>(sizeWord & 0x7fffu) * unit;
        }
        const QString memType = smbiosMemoryTypeName(u8At(body, 0x12));
        if (bytes > 0) {
            addPart(memType.isEmpty()
                        ? formatIecBytes(bytes)
                        : QStringLiteral("%1 %2").arg(formatIecBytes(bytes), memType));
        } else if (sizeWord == 0) {
            addPart(SystemDialogText::tr("Empty slot"));
        }
        const QString mfg = frame.stringAt(0x17);
        if (!mfg.isEmpty()) rec.summarySegments.append({{}, mfg, true});
        addSensitiveValue(frame.stringAt(0x18)); // Serial
        addSensitiveValue(frame.stringAt(0x19)); // Asset tag
        addSensitiveValue(frame.stringAt(0x1a)); // Part number
        const quint16 cfgSpd = body.size() >= 0x22 ? u16At(body, 0x20) : 0;
        const quint16 spd = u16At(body, 0x15);
        const quint16 shownSpd = cfgSpd > 0 && cfgSpd != 0xffff ? cfgSpd : (spd > 0 && spd != 0xffff ? spd : 0);
        if (shownSpd > 0) addPart(QStringLiteral("%1 MT/s").arg(locale.toString(shownSpd)));
        break;
    }
    case 19:
    case 20: { // Memory Array / Device Mapped Address
        quint64 startB = 0, endB = 0;
        const quint32 s32 = u32At(body, 0x04);
        const quint32 e32 = u32At(body, 0x08);
        if (s32 == 0xffffffffu && e32 == 0xffffffffu) {
            const int extOff = (type == 19) ? 0x0f : 0x13;
            if (body.size() >= extOff + 16) {
                startB = u64At(body, extOff);
                endB = u64At(body, extOff + 8);
            }
        } else if (e32 >= s32) {
            startB = static_cast<quint64>(s32) * 1024ULL;
            endB = (static_cast<quint64>(e32) + 1ULL) * 1024ULL - 1ULL;
        }
        if (endB > startB) {
            addPart(QStringLiteral("0x%1–0x%2")
                        .arg(startB, 8, 16, QLatin1Char('0'))
                        .arg(endB, 8, 16, QLatin1Char('0')));
            addPart(formatIecBytes(endB - startB + 1ULL));
        }
        break;
    }
    case 22: { // Portable Battery
        const QString loc = frame.stringAt(0x04);
        const QString name = frame.stringAt(0x08);
        const QString mfg = frame.stringAt(0x05);
        if (body.size() > 0x07) addSensitiveValue(frame.stringAt(0x07));
        if (!loc.isEmpty()) addPart(loc);
        if (!name.isEmpty()) addPart(name);
        if (!mfg.isEmpty()) addPart(mfg);
        QString chem = smbiosBatteryChemistry(u8At(body, 0x09));
        if (chem.isEmpty() && body.size() >= 0x15)
            chem = frame.stringAt(0x14);
        if (!chem.isEmpty()) addPart(chem);
        const quint16 cap = u16At(body, 0x0a);
        const quint8 mult = (body.size() >= 0x16 && u8At(body, 0x15) > 0) ? u8At(body, 0x15) : 1;
        if (cap > 0) {
            const double wh = static_cast<double>(static_cast<quint64>(cap) * mult) / 1000.0;
            addPart(QStringLiteral("%1 Wh").arg(locale.toString(wh, 'f', 2)));
        }
        const quint16 mv = u16At(body, 0x0c);
        if (mv > 0)
            addPart(QStringLiteral("%1 V").arg(locale.toString(static_cast<double>(mv) / 1000.0, 'f', 1)));
        break;
    }
    case 32: { // System Boot
        if (body.size() >= 0x0b)
            addPart(smbiosBootStatus(u8At(body, 0x0a)));
        break;
    }
    case 41: { // Onboard Device Extended
        const QString ref = frame.stringAt(0x04);
        const quint8 dt = u8At(body, 0x05);
        const QString typeLabel = smbiosOnboardTypeName(dt);
        const QString state = (dt & 0x80u) ? SystemDialogText::tr("Enabled") : SystemDialogText::tr("Disabled");
        if (!ref.isEmpty()) addPart(ref);
        addPart(typeLabel);
        addPart(state);
        if (body.size() >= 0x0b) {
            const QString bdf = formatPciBdf(u16At(body, 0x07), u8At(body, 0x09), u8At(body, 0x0a));
            if (!bdf.isEmpty()) addPart(QStringLiteral("PCI %1").arg(bdf));
        }
        break;
    }
    case 43: { // TPM Device
        if (body.size() >= 0x16) {
            QString vendor;
            for (int i = 0; i < 4; ++i) {
                const unsigned char c = u8At(body, 0x04 + i);
                if (c >= 0x20 && c <= 0x7e) vendor.append(QLatin1Char(static_cast<char>(c)));
            }
            vendor = vendor.trimmed();
            if (!vendor.isEmpty()) addPart(vendor);
            const QString desc = frame.stringAt(0x12);
            if (!desc.isEmpty()) addPart(desc);
            const quint8 maj = u8At(body, 0x08);
            const quint8 min = u8At(body, 0x09);
            if (maj > 0) addPart(SystemDialogText::tr("Spec %1.%2").arg(maj).arg(min));
        }
        break;
    }
    case 44: { // Processor Additional Information
        if (body.size() >= 0x08) {
            const quint8 arch = u8At(body, 0x07);
            const QString archName = arch == 1 ? QStringLiteral("IA-32")
                : arch == 2 ? QStringLiteral("x86-64")
                : arch == 3 ? QStringLiteral("IA-64")
                : arch == 4 ? QStringLiteral("ARM32")
                : arch == 5 ? QStringLiteral("ARM64")
                : arch == 6 ? QStringLiteral("RISC-V 32")
                : arch == 7 ? QStringLiteral("RISC-V 64")
                : arch == 8 ? QStringLiteral("RISC-V 128")
                : arch == 9 ? QStringLiteral("LoongArch 32")
                : arch == 10 ? QStringLiteral("LoongArch 64")
                : QString();
            if (!archName.isEmpty()) addPart(archName);
        }
        break;
    }
    case 45: { // Firmware Inventory
        const QString name = frame.stringAt(0x04);
        const QString ver = frame.stringAt(0x05);
        const QString date = frame.stringAt(0x09);
        const QString mfg = frame.stringAt(0x0a);
        const QString state = body.size() >= 0x17 ? smbiosFirmwareState(u8At(body, 0x16)) : QString();
        if (!name.isEmpty()) addPart(name);
        if (!ver.isEmpty()) addPart(ver);
        if (!mfg.isEmpty()) addPart(mfg);
        if (!date.isEmpty()) addPart(date);
        if (!state.isEmpty()) addPart(state);
        break;
    }
    case 39: // System Power Supply
        addSensitiveValue(frame.stringAt(0x08)); // Serial
        addSensitiveValue(frame.stringAt(0x09)); // Asset tag
        [[fallthrough]];
    case 11: // OEM Strings
    case 12: // System Configuration Options
    default: {
        // Opaque firmware strings can contain arbitrary identifiers.
        for (const QString &s : frame.strings)
            if (!s.isEmpty()) rec.summarySegments.append({{}, s, true});
        if (!rec.summarySegments.isEmpty())
            rec.multilineSummary = true;
        break;
    }
    }

    if (rec.summarySegments.isEmpty())
        addPart(SystemDialogText::tr("%1 bytes").arg(body.size()));
    rec.summary = formatSmbiosSummary(rec, false);
}
} // namespace

namespace SystemInternal {
SmbiosFrame readSmbiosFrame(const QByteArray &raw, qsizetype offset)
{
    if (offset < 0 || offset > raw.size() - 4) return {};
    const auto length = static_cast<quint8>(raw.at(offset + 1));
    if (length < 4 || length > raw.size() - offset - 2) return {};
    const qsizetype start = offset + length;
    const qsizetype end = raw.indexOf(QByteArrayLiteral("\0\0"), start);
    if (end < 0 || (end > start && raw.at(start) == '\0')) return {};

    SmbiosFrame frame;
    frame.body = raw.mid(offset, length);
    frame.nextOffset = end + 2;
    for (qsizetype pos = start; pos < end;) {
        const qsizetype nul = raw.indexOf('\0', pos);
        // Keep empty trimmed entries in place for one-based firmware indices.
        frame.strings.append(QString::fromLatin1(raw.constData() + pos, nul - pos).trimmed());
        pos = nul + 1;
    }
    return frame;
}

bool SmbiosFrame::is(quint8 type, int minimumLength) const
{
    return !body.isEmpty() && body.size() >= minimumLength && byte(0) == type;
}

quint8 SmbiosFrame::byte(int offset) const { return u8At(body, offset); }
quint16 SmbiosFrame::word(int offset) const { return u16At(body, offset); }

QString SmbiosFrame::stringAt(int offset) const
{
    const int index = u8At(body, offset);
    if (!index || index > strings.size()) return {};
    const auto &value = strings.at(index - 1);
    return isDmiPlaceholder(value) ? QString() : value;
}
} // namespace SystemInternal

bool isDmiPlaceholder(const QString &text)
{
    const QString lower = text.trimmed().toLower();
    if (lower.isEmpty()) return true;
    static const QStringList placeholders {
        QStringLiteral("default string"),
        QStringLiteral("to be filled by o.e.m."),
        QStringLiteral("not specified"),
        QStringLiteral("not available"),
        QStringLiteral("not provided"),
        QStringLiteral("not applicable"),
        QStringLiteral("none"),
        QStringLiteral("unknown"),
        QStringLiteral("n/a"),
        QStringLiteral("o.e.m."),
        QStringLiteral("system version"),
        QStringLiteral("system product name"),
        QStringLiteral("system manufacturer"),
        QStringLiteral("base board version"),
        QStringLiteral("type1productconfigid")
    };
    return placeholders.contains(lower);
}

QString decodeChassisType(int code)
{
    // DMTF SMBIOS Type 3 Chassis Types (Table 17).
    if (code < 0 || code > 0xff) return {};
    switch (code & 0x7f) { // Bit 7 indicates a chassis lock.
    case 3: return SystemDialogText::tr("Desktop");
    case 4: return SystemDialogText::tr("Low Profile Desktop");
    case 5: return SystemDialogText::tr("Pizza Box");
    case 6: return SystemDialogText::tr("Mini Tower");
    case 7: return SystemDialogText::tr("Tower");
    case 8: return SystemDialogText::tr("Portable");
    case 9: return SystemDialogText::tr("Laptop");
    case 10: return SystemDialogText::tr("Notebook");
    case 11: return SystemDialogText::tr("Handheld");
    case 12: return SystemDialogText::tr("Docking Station");
    case 13: return SystemDialogText::tr("All-in-One");
    case 14: return SystemDialogText::tr("Sub Notebook");
    case 15: return SystemDialogText::tr("Space-saving");
    case 16: return SystemDialogText::tr("Lunch Box");
    case 17: return SystemDialogText::tr("Main Server Chassis");
    case 18: return SystemDialogText::tr("Expansion Chassis");
    case 19: return SystemDialogText::tr("SubChassis");
    case 20: return SystemDialogText::tr("Bus Expansion Chassis");
    case 21: return SystemDialogText::tr("Peripheral Chassis");
    case 22: return SystemDialogText::tr("RAID Chassis");
    case 23: return SystemDialogText::tr("Rack Mount Chassis");
    case 24: return SystemDialogText::tr("Sealed-case PC");
    case 25: return SystemDialogText::tr("Multi-system Chassis");
    case 26: return SystemDialogText::tr("Compact PCI");
    case 27: return SystemDialogText::tr("Advanced TCA");
    case 28: return SystemDialogText::tr("Blade");
    case 29: return SystemDialogText::tr("Blade Enclosure");
    case 30: return SystemDialogText::tr("Tablet");
    case 31: return SystemDialogText::tr("Convertible");
    case 32: return SystemDialogText::tr("Detachable");
    case 33: return SystemDialogText::tr("IoT Gateway");
    case 34: return SystemDialogText::tr("Embedded PC");
    case 35: return SystemDialogText::tr("Mini PC");
    case 36: return SystemDialogText::tr("Stick PC");
    default: return {};
    }
}

bool parseBiosSmbiosRomBytes(const QByteArray &raw, qulonglong &romBytes)
{
    const auto bytes = biosRomBytes(SystemInternal::readSmbiosFrame(raw).body);
    if (!bytes) return false;
    romBytes = bytes;
    return true;
}

QString formatSmbiosSummary(const SmbiosRecord &record, bool redact)
{
    if (record.summarySegments.isEmpty())
        return record.summary;
    QStringList rendered;
    rendered.reserve(record.summarySegments.size());
    for (const SmbiosSummarySegment &seg : record.summarySegments) {
        if (seg.sensitive) {
            const QString value = redact ? QStringLiteral("[redacted]") : seg.value;
            rendered.append(seg.text.contains(QLatin1String("%1"))
                                ? seg.text.arg(value)
                                : value);
        } else {
            rendered.append(seg.text);
        }
    }
    return rendered.join(record.multilineSummary ? QStringLiteral("\n") : QStringLiteral(" · "));
}

QString parseSmbiosEntryPointVersion(const QByteArray &entryPoint)
{
    if (entryPoint.size() >= 10 && entryPoint.startsWith("_SM3_")) {
        const quint8 major = u8At(entryPoint, 7);
        const quint8 minor = u8At(entryPoint, 8);
        const quint8 docrev = u8At(entryPoint, 9);
        if (major > 0) {
            return docrev > 0
                ? QStringLiteral("%1.%2.%3").arg(major).arg(minor).arg(docrev)
                : QStringLiteral("%1.%2").arg(major).arg(minor);
        }
    }
    if (entryPoint.size() >= 8 && entryPoint.startsWith("_SM_")) {
        const quint8 major = u8At(entryPoint, 6);
        const quint8 minor = u8At(entryPoint, 7);
        if (major > 0)
            return QStringLiteral("%1.%2").arg(major).arg(minor);
    }
    return {};
}

QVector<SmbiosRecord> parseSmbiosTable(const QByteArray &dmiBytes)
{
    QVector<SmbiosRecord> records;
    if (dmiBytes.isEmpty() || dmiBytes.size() > kMaxDmiBytes)
        return records;

    qsizetype pos = 0;
    while (pos < dmiBytes.size() && records.size() < kMaxSmbiosRecords) {
        const auto frame = SystemInternal::readSmbiosFrame(dmiBytes, pos);
        if (frame.body.isEmpty()) break;
        pos = frame.nextOffset;
        SmbiosRecord rec;
        rec.type = frame.byte(0);
        if (rec.type == 127) break; // End-of-table sentinel
        rec.handle = frame.word(2);
        rec.formattedLength = frame.byte(1);
        rec.typeName = smbiosTypeName(rec.type);
        decodeRecord(rec, frame);
        records.append(std::move(rec));
    }

    std::stable_sort(records.begin(), records.end(), [](const SmbiosRecord &a, const SmbiosRecord &b) {
        if (a.type != b.type) return a.type < b.type;
        return a.handle < b.handle;
    });
    return records;
}

SmbiosTable collectSmbiosTable()
{
    SmbiosTable table;
    table.source = QStringLiteral("/sys/firmware/dmi/tables/DMI");

    QFile dmiFile(table.source);
    errno = 0;
    if (!dmiFile.open(QIODevice::ReadOnly)) {
        const int err = errno ? errno : EIO;
        ReadState state = ReadState::Error;
        if (err == EACCES || err == EPERM) state = ReadState::PermissionDenied;
        else if (err == ENOENT || err == ENOTDIR) state = ReadState::Unavailable;
        table.status = {state, {}, err};
        return table;
    }

    const QByteArray bytes = dmiFile.read(kMaxDmiBytes + 1);
    if (dmiFile.error() != QFileDevice::NoError) {
        table.status = {ReadState::Error, {}, EIO};
        return table;
    }
    if (bytes.size() > kMaxDmiBytes) {
        table.status = {ReadState::Error, {}, EOVERFLOW};
        return table;
    }

    QFile entryFile(QStringLiteral("/sys/firmware/dmi/tables/smbios_entry_point"));
    if (entryFile.open(QIODevice::ReadOnly))
        table.version = parseSmbiosEntryPointVersion(entryFile.read(64));

    table.rawBytes = static_cast<int>(bytes.size());
    table.records = parseSmbiosTable(bytes);
    table.status = {ReadState::Available, QString::number(table.records.size()), 0};
    return table;
}
