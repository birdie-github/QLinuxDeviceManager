#include "smbios.h"

#include <QCoreApplication>
#include <QFile>
#include <QLocale>
#include <QStringList>
#include <algorithm>
#include <cerrno>

namespace {
constexpr int kMaxDmiBytes = 4 * 1024 * 1024;
constexpr int kMaxSmbiosRecords = 1024;

QString trDmi(const char *text)
{
    return QCoreApplication::translate("SystemDialog", text);
}

bool isPlaceholder(const QString &value)
{
    const QString s = value.trimmed();
    if (s.isEmpty()) return true;
    return s.compare(QLatin1String("To Be Filled By O.E.M."), Qt::CaseInsensitive) == 0
        || s.compare(QLatin1String("Not Specified"), Qt::CaseInsensitive) == 0
        || s.compare(QLatin1String("Not Available"), Qt::CaseInsensitive) == 0
        || s.compare(QLatin1String("Default string"), Qt::CaseInsensitive) == 0
        || s.compare(QLatin1String("None"), Qt::CaseInsensitive) == 0;
}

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
    case 0: return trDmi("BIOS Information");
    case 1: return trDmi("System Information");
    case 2: return trDmi("Baseboard Information");
    case 3: return trDmi("System Enclosure / Chassis");
    case 4: return trDmi("Processor");
    case 5: return trDmi("Memory Controller");
    case 6: return trDmi("Memory Module");
    case 7: return trDmi("Cache");
    case 8: return trDmi("Port Connector");
    case 9: return trDmi("System Slot");
    case 10: return trDmi("On Board Devices");
    case 11: return trDmi("OEM Strings");
    case 12: return trDmi("System Configuration Options");
    case 13: return trDmi("BIOS Language");
    case 14: return trDmi("Group Associations");
    case 15: return trDmi("System Event Log");
    case 16: return trDmi("Physical Memory Array");
    case 17: return trDmi("Memory Device");
    case 18: return trDmi("32-Bit Memory Error");
    case 19: return trDmi("Memory Array Mapped Address");
    case 20: return trDmi("Memory Device Mapped Address");
    case 21: return trDmi("Built-in Pointing Device");
    case 22: return trDmi("Portable Battery");
    case 23: return trDmi("System Reset");
    case 24: return trDmi("Hardware Security");
    case 25: return trDmi("System Power Controls");
    case 26: return trDmi("Voltage Probe");
    case 27: return trDmi("Cooling Device");
    case 28: return trDmi("Temperature Probe");
    case 29: return trDmi("Electrical Current Probe");
    case 30: return trDmi("Out-of-Band Remote Access");
    case 31: return trDmi("Boot Integrity Services");
    case 32: return trDmi("System Boot");
    case 33: return trDmi("64-Bit Memory Error");
    case 34: return trDmi("Management Device");
    case 35: return trDmi("Management Device Component");
    case 36: return trDmi("Management Device Threshold");
    case 37: return trDmi("Memory Channel");
    case 38: return trDmi("IPMI Device");
    case 39: return trDmi("System Power Supply");
    case 40: return trDmi("Additional Information");
    case 41: return trDmi("Onboard Device");
    case 42: return trDmi("Management Controller Host Interface");
    case 43: return trDmi("TPM Device");
    case 44: return trDmi("Processor Additional Information");
    case 45: return trDmi("Firmware Inventory");
    case 46: return trDmi("String Property");
    default:
        return type >= 128 ? trDmi("OEM-specific") : trDmi("SMBIOS Type %1").arg(type);
    }
}

QString smbiosChassisName(quint8 code)
{
    switch (code & 0x7fu) {
    case 3: return trDmi("Desktop");
    case 4: return trDmi("Low Profile Desktop");
    case 6: return trDmi("Mini Tower");
    case 7: return trDmi("Tower");
    case 8: return trDmi("Portable");
    case 9: return trDmi("Laptop");
    case 10: return trDmi("Notebook");
    case 11: return trDmi("Handheld");
    case 12: return trDmi("Docking Station");
    case 13: return trDmi("All-in-One");
    case 14: return trDmi("Sub Notebook");
    case 17: return trDmi("Main Server Chassis");
    case 23: return trDmi("Rack Mount Chassis");
    case 28: return trDmi("Blade");
    case 30: return trDmi("Tablet");
    case 31: return trDmi("Convertible");
    case 32: return trDmi("Detachable");
    case 35: return trDmi("Mini PC");
    case 36: return trDmi("Stick PC");
    default: return {};
    }
}

QString smbiosPortConnectorName(quint8 code)
{
    switch (code) {
    case 0x00: return {};
    case 0x01: return QStringLiteral("Centronics");
    case 0x02: return QStringLiteral("Mini Centronics");
    case 0x03: return trDmi("Proprietary");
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
    case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: return trDmi("Parallel Port");
    case 0x06: case 0x07: case 0x08: case 0x09: return trDmi("Serial Port");
    case 0x0a: return QStringLiteral("MIDI");
    case 0x0b: return trDmi("Joystick");
    case 0x0c: return QStringLiteral("SCSI");
    case 0x0d: return trDmi("Keyboard");
    case 0x0e: return trDmi("Mouse");
    case 0x0f: return QStringLiteral("SSA");
    case 0x10: return QStringLiteral("USB");
    case 0x11: return QStringLiteral("FireWire");
    case 0x17: return QStringLiteral("Modem");
    case 0x18: return trDmi("Network");
    case 0x19: return QStringLiteral("SATA");
    case 0x1a: return QStringLiteral("SCSI");
    case 0x1b: return QStringLiteral("SAS");
    case 0x1c: return trDmi("Video Port");
    case 0x1d: return trDmi("Audio Port");
    case 0x1e: return trDmi("Modem");
    case 0x1f: return trDmi("Network");
    case 0x20: return QStringLiteral("SATA");
    case 0x21: return QStringLiteral("SAS");
    case 0x22: return trDmi("MFDP (Multi-Function DisplayPort)");
    case 0x23: return QStringLiteral("Thunderbolt / USB-C");
    default: return {};
    }
}

QString smbiosOnboardTypeName(quint8 code)
{
    switch (code & 0x7fu) {
    case 0x01: return trDmi("Other");
    case 0x02: return trDmi("Unknown");
    case 0x03: return trDmi("Video");
    case 0x04: return QStringLiteral("SCSI Controller");
    case 0x05: return QStringLiteral("Ethernet");
    case 0x06: return QStringLiteral("Token Ring");
    case 0x07: return trDmi("Sound");
    case 0x08: return QStringLiteral("PATA Controller");
    case 0x09: return QStringLiteral("SATA Controller");
    case 0x0a: return QStringLiteral("SAS Controller");
    case 0x0b: return trDmi("Wireless LAN");
    case 0x0c: return QStringLiteral("Bluetooth");
    case 0x0d: return QStringLiteral("WWAN");
    case 0x0e: return QStringLiteral("eMMC");
    case 0x0f: return QStringLiteral("NVMe Controller");
    case 0x10: return QStringLiteral("UFS Controller");
    default: return trDmi("Type 0x%1").arg(code & 0x7fu, 2, 16, QLatin1Char('0'));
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
    case 0x03: return trDmi("None");
    case 0x04: return trDmi("Parity");
    case 0x05: return trDmi("Single-bit ECC");
    case 0x06: return trDmi("Multi-bit ECC");
    case 0x07: return QStringLiteral("CRC");
    default: return {};
    }
}

QString smbiosSlotUsageName(quint8 code)
{
    switch (code) {
    case 0x03: return trDmi("Available");
    case 0x04: return trDmi("In Use");
    case 0x05: return trDmi("Unavailable");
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
    case 0: return trDmi("No errors detected");
    case 1: return trDmi("No bootable media");
    case 2: return trDmi("Operating system failed to load");
    case 3: return trDmi("Firmware-detected hardware failure");
    case 4: return trDmi("OS-detected hardware failure");
    case 5: return trDmi("User-requested boot");
    case 6: return trDmi("System security violation");
    case 7: return trDmi("Previously-requested image");
    case 8: return trDmi("System watchdog timer expired");
    default: return trDmi("Status 0x%1").arg(code, 2, 16, QLatin1Char('0'));
    }
}

QString smbiosFirmwareState(quint8 code)
{
    switch (code) {
    case 3: return trDmi("Disabled");
    case 4: return trDmi("Enabled");
    case 5: return trDmi("Absent");
    case 6: return trDmi("Standby Offline");
    case 7: return trDmi("Standby Spare");
    case 8: return trDmi("Unavailable Offline");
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

QString decodeRecordSummary(quint8 type, const QByteArray &body, const QStringList &strings, QString &details)
{
    const auto str = [&](int off) -> QString {
        const quint8 idx = u8At(body, off);
        if (idx == 0 || idx > strings.size()) return {};
        return strings.at(idx - 1).trimmed();
    };
    const auto cleanStr = [&](int off) -> QString {
        const QString s = str(off);
        return isPlaceholder(s) ? QString() : s;
    };
    const auto nonEmptyStrings = [&]() -> QStringList {
        QStringList out;
        for (const QString &s : strings) {
            const QString t = s.trimmed();
            if (!t.isEmpty()) out.append(t);
        }
        return out;
    };
    const QLocale locale;
    QStringList parts;

    switch (type) {
    case 0: { // BIOS Information
        const QString vendor = cleanStr(0x04);
        const QString ver = cleanStr(0x05);
        const QString date = cleanStr(0x08);
        if (!vendor.isEmpty()) parts.append(vendor);
        if (!ver.isEmpty()) parts.append(trDmi("Version %1").arg(ver));
        if (!date.isEmpty()) parts.append(date);
        quint64 romBytes = 0;
        if (body.size() >= 0x12) {
            const quint8 rom = u8At(body, 0x09);
            if (rom != 0xff) {
                romBytes = static_cast<quint64>(rom + 1u) * 65536ULL;
            } else if (body.size() >= 0x1a) {
                const quint16 ext = u16At(body, 0x18);
                const unsigned unit = (ext >> 14) & 0x3u;
                const quint64 val = ext & 0x3fffu;
                if (unit == 0) romBytes = val * 1024ULL * 1024ULL;
                else if (unit == 1) romBytes = val * 1024ULL * 1024ULL * 1024ULL;
            }
        }
        if (romBytes > 0) parts.append(trDmi("%1 ROM").arg(formatIecBytes(romBytes)));
        if (body.size() >= 0x14 && (u8At(body, 0x13) & 0x08u))
            parts.append(QStringLiteral("UEFI"));
        break;
    }
    case 1: { // System Information
        const QString mfg = cleanStr(0x04);
        const QString prod = cleanStr(0x05);
        const QString ver = cleanStr(0x06);
        const QString ser = cleanStr(0x07);
        const QString sku = body.size() >= 0x1a ? cleanStr(0x19) : QString();
        const QString fam = body.size() >= 0x1b ? cleanStr(0x1a) : QString();
        if (!mfg.isEmpty()) parts.append(mfg);
        if (!prod.isEmpty()) parts.append(prod);
        if (!ver.isEmpty()) parts.append(ver);
        if (!sku.isEmpty()) parts.append(trDmi("SKU %1").arg(sku));
        if (!ser.isEmpty()) parts.append(trDmi("Serial %1").arg(ser));
        if (!fam.isEmpty()) details = trDmi("Family: %1").arg(fam);
        break;
    }
    case 2: { // Baseboard Information
        const QString mfg = cleanStr(0x04);
        const QString prod = cleanStr(0x05);
        const QString ver = cleanStr(0x06);
        const QString ser = cleanStr(0x07);
        if (!mfg.isEmpty()) parts.append(mfg);
        if (!prod.isEmpty()) parts.append(prod);
        if (!ver.isEmpty()) parts.append(trDmi("Rev %1").arg(ver));
        if (!ser.isEmpty()) parts.append(trDmi("Serial %1").arg(ser));
        break;
    }
    case 3: { // Chassis
        const QString mfg = cleanStr(0x04);
        const QString ch = smbiosChassisName(u8At(body, 0x05));
        const QString ser = cleanStr(0x07);
        if (!mfg.isEmpty()) parts.append(mfg);
        if (!ch.isEmpty()) parts.append(ch);
        if (!ser.isEmpty()) parts.append(trDmi("Serial %1").arg(ser));
        break;
    }
    case 4: { // Processor
        const QString ver = cleanStr(0x10);
        const QString sock = cleanStr(0x04);
        const QString sockType = body.size() >= 0x33 ? cleanStr(0x32) : QString();
        if (!ver.isEmpty()) parts.append(ver);
        if (!sockType.isEmpty() && !sock.isEmpty() && sockType != sock)
            parts.append(trDmi("Socket %1 (%2)").arg(sockType, sock));
        else if (!sockType.isEmpty())
            parts.append(trDmi("Socket %1").arg(sockType));
        else if (!sock.isEmpty())
            parts.append(trDmi("Socket %1").arg(sock));
        if (body.size() >= 0x26) {
            const quint16 cores = (u8At(body, 0x23) == 0xff && body.size() >= 0x2c)
                ? u16At(body, 0x2a) : u8At(body, 0x23);
            const quint16 threads = (u8At(body, 0x25) == 0xff && body.size() >= 0x30)
                ? u16At(body, 0x2e) : u8At(body, 0x25);
            if (cores > 0 && threads > 0)
                parts.append(trDmi("%1 cores / %2 threads").arg(cores).arg(threads));
            else if (cores > 0)
                parts.append(trDmi("%1 cores").arg(cores));
        }
        const quint16 maxMhz = u16At(body, 0x14);
        const quint16 curMhz = u16At(body, 0x16);
        if (maxMhz > 0) parts.append(trDmi("Max %1 MHz").arg(locale.toString(maxMhz)));
        if (curMhz > 0) details = trDmi("Current speed: %1 MHz").arg(locale.toString(curMhz));
        break;
    }
    case 7: { // Cache
        const QString desig = cleanStr(0x04);
        if (!desig.isEmpty()) parts.append(desig);
        if (body.size() >= 0x0b) {
            const quint16 cfg = u16At(body, 0x05);
            const int level = (cfg & 0x07u) + 1;
            if (desig.isEmpty()) parts.append(QStringLiteral("L%1").arg(level));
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
            if (instBytes > 0) parts.append(formatIecBytes(instBytes));
        }
        break;
    }
    case 8: { // Port Connector
        const QString intRef = cleanStr(0x04);
        const QString extRef = cleanStr(0x06);
        const QString intConn = smbiosPortConnectorName(u8At(body, 0x05));
        const QString extConn = smbiosPortConnectorName(u8At(body, 0x07));
        const QString portType = smbiosPortTypeName(u8At(body, 0x08));
        if (!extRef.isEmpty() && !intRef.isEmpty() && extRef.compare(intRef, Qt::CaseInsensitive) != 0)
            parts.append(QStringLiteral("%1 (%2)").arg(extRef, intRef));
        else if (!extRef.isEmpty())
            parts.append(extRef);
        else if (!intRef.isEmpty())
            parts.append(intRef);
        if (!portType.isEmpty()) parts.append(portType);
        const QString conn = !extConn.isEmpty() ? extConn : intConn;
        if (!conn.isEmpty() && conn.compare(portType, Qt::CaseInsensitive) != 0)
            parts.append(conn);
        break;
    }
    case 9: { // System Slot
        const QString desig = cleanStr(0x04);
        const QString usage = smbiosSlotUsageName(u8At(body, 0x07));
        if (!desig.isEmpty()) parts.append(desig);
        if (!usage.isEmpty()) parts.append(usage);
        if (body.size() >= 0x11) {
            const QString bdf = formatPciBdf(u16At(body, 0x0d), u8At(body, 0x0f), u8At(body, 0x10));
            if (!bdf.isEmpty()) parts.append(QStringLiteral("PCI %1").arg(bdf));
        }
        break;
    }
    case 10: { // On Board Devices (legacy)
        const int count = (body.size() - 4) / 2;
        QStringList lines;
        for (int idx = 0; idx < count; ++idx) {
            const quint8 dt = u8At(body, 4 + idx * 2);
            const QString desc = cleanStr(5 + idx * 2);
            const QString typeLabel = smbiosOnboardTypeName(dt);
            const QString state = (dt & 0x80u) ? trDmi("Enabled") : trDmi("Disabled");
            lines.append(desc.isEmpty()
                             ? QStringLiteral("%1 (%2)").arg(typeLabel, state)
                             : QStringLiteral("%1 · %2 (%3)").arg(desc, typeLabel, state));
        }
        if (!lines.isEmpty())
            return lines.join(QLatin1Char('\n'));
        break;
    }
    case 11:
    case 12: { // OEM Strings / System Configuration Options
        const QStringList all = nonEmptyStrings();
        if (!all.isEmpty())
            return all.join(QLatin1Char('\n'));
        break;
    }
    case 13: { // BIOS Language
        const quint8 count = u8At(body, 0x04);
        const QString current = body.size() >= 0x16 ? cleanStr(0x15) : QString();
        if (!current.isEmpty()) parts.append(trDmi("Active: %1").arg(current));
        if (count > 0) parts.append(trDmi("%1 installed").arg(count));
        const QStringList all = nonEmptyStrings();
        if (!all.isEmpty()) details = all.join(QStringLiteral(", "));
        break;
    }
    case 14: { // Group Associations
        const QString groupName = cleanStr(0x04);
        const int items = (body.size() >= 5) ? (body.size() - 5) / 3 : 0;
        if (!groupName.isEmpty()) parts.append(groupName);
        if (items > 0) parts.append(items == 1 ? trDmi("1 item") : trDmi("%1 items").arg(items));
        break;
    }
    case 16: { // Physical Memory Array
        const quint32 maxKb = u32At(body, 0x07);
        quint64 maxBytes = 0;
        if (maxKb == 0x80000000u && body.size() >= 0x17)
            maxBytes = u64At(body, 0x0f);
        else if (maxKb > 0)
            maxBytes = static_cast<quint64>(maxKb) * 1024ULL;
        if (maxBytes > 0) parts.append(trDmi("Max %1").arg(formatIecBytes(maxBytes)));
        const quint16 ndev = u16At(body, 0x0d);
        if (ndev > 0) parts.append(ndev == 1 ? trDmi("1 slot") : trDmi("%1 slots").arg(ndev));
        const QString ecc = smbiosEccName(u8At(body, 0x06));
        if (!ecc.isEmpty()) parts.append(trDmi("ECC: %1").arg(ecc));
        break;
    }
    case 17: { // Memory Device
        const QString loc = cleanStr(0x10);
        const QString bank = cleanStr(0x11);
        if (!loc.isEmpty() && !bank.isEmpty())
            parts.append(QStringLiteral("%1 (%2)").arg(loc, bank));
        else if (!loc.isEmpty())
            parts.append(loc);
        else if (!bank.isEmpty())
            parts.append(bank);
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
            parts.append(memType.isEmpty()
                             ? formatIecBytes(bytes)
                             : QStringLiteral("%1 %2").arg(formatIecBytes(bytes), memType));
        } else if (sizeWord == 0) {
            parts.append(trDmi("Empty slot"));
        }
        const QString mfg = body.size() > 0x17 ? cleanStr(0x17) : QString();
        if (!mfg.isEmpty()) parts.append(mfg);
        const quint16 cfgSpd = body.size() >= 0x22 ? u16At(body, 0x20) : 0;
        const quint16 spd = u16At(body, 0x15);
        const quint16 shownSpd = cfgSpd > 0 && cfgSpd != 0xffff ? cfgSpd : (spd > 0 && spd != 0xffff ? spd : 0);
        if (shownSpd > 0) parts.append(QStringLiteral("%1 MT/s").arg(locale.toString(shownSpd)));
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
            parts.append(QStringLiteral("0x%1–0x%2")
                             .arg(startB, 8, 16, QLatin1Char('0'))
                             .arg(endB, 8, 16, QLatin1Char('0')));
            parts.append(formatIecBytes(endB - startB + 1ULL));
        }
        break;
    }
    case 22: { // Portable Battery
        const QString loc = cleanStr(0x04);
        const QString name = cleanStr(0x08);
        const QString mfg = cleanStr(0x05);
        if (!loc.isEmpty()) parts.append(loc);
        if (!name.isEmpty()) parts.append(name);
        if (!mfg.isEmpty()) parts.append(mfg);
        QString chem = smbiosBatteryChemistry(u8At(body, 0x09));
        if (chem.isEmpty() && body.size() >= 0x15)
            chem = cleanStr(0x14);
        if (!chem.isEmpty()) parts.append(chem);
        const quint16 cap = u16At(body, 0x0a);
        const quint8 mult = (body.size() >= 0x16 && u8At(body, 0x15) > 0) ? u8At(body, 0x15) : 1;
        if (cap > 0) {
            const double wh = static_cast<double>(static_cast<quint64>(cap) * mult) / 1000.0;
            parts.append(QStringLiteral("%1 Wh").arg(locale.toString(wh, 'f', 2)));
        }
        const quint16 mv = u16At(body, 0x0c);
        if (mv > 0)
            parts.append(QStringLiteral("%1 V").arg(locale.toString(static_cast<double>(mv) / 1000.0, 'f', 1)));
        break;
    }
    case 32: { // System Boot
        if (body.size() >= 0x0b)
            parts.append(smbiosBootStatus(u8At(body, 0x0a)));
        break;
    }
    case 41: { // Onboard Device Extended
        const QString ref = cleanStr(0x04);
        const quint8 dt = u8At(body, 0x05);
        const QString typeLabel = smbiosOnboardTypeName(dt);
        const QString state = (dt & 0x80u) ? trDmi("Enabled") : trDmi("Disabled");
        if (!ref.isEmpty()) parts.append(ref);
        parts.append(typeLabel);
        parts.append(state);
        if (body.size() >= 0x0b) {
            const QString bdf = formatPciBdf(u16At(body, 0x07), u8At(body, 0x09), u8At(body, 0x0a));
            if (!bdf.isEmpty()) parts.append(QStringLiteral("PCI %1").arg(bdf));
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
            if (!vendor.isEmpty()) parts.append(vendor);
            const QString desc = cleanStr(0x12);
            if (!desc.isEmpty()) parts.append(desc);
            const quint8 maj = u8At(body, 0x08);
            const quint8 min = u8At(body, 0x09);
            if (maj > 0) parts.append(trDmi("Spec %1.%2").arg(maj).arg(min));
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
            if (!archName.isEmpty()) parts.append(archName);
        }
        break;
    }
    case 45: { // Firmware Inventory
        const QString name = cleanStr(0x04);
        const QString ver = cleanStr(0x05);
        const QString date = cleanStr(0x09);
        const QString mfg = cleanStr(0x0a);
        const QString state = body.size() >= 0x17 ? smbiosFirmwareState(u8At(body, 0x16)) : QString();
        if (!name.isEmpty()) parts.append(name);
        if (!ver.isEmpty()) parts.append(ver);
        if (!mfg.isEmpty()) parts.append(mfg);
        if (!date.isEmpty()) parts.append(date);
        if (!state.isEmpty()) parts.append(state);
        break;
    }
    default: {
        const QStringList all = nonEmptyStrings();
        if (!all.isEmpty())
            return all.join(QLatin1Char('\n'));
        break;
    }
    }

    if (parts.isEmpty())
        parts.append(trDmi("%1 bytes").arg(body.size()));
    return parts.join(QStringLiteral(" · "));
}
} // namespace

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
    while (pos + 4 <= dmiBytes.size() && records.size() < kMaxSmbiosRecords) {
        const quint8 type = static_cast<quint8>(static_cast<unsigned char>(dmiBytes.at(pos)));
        const quint8 length = static_cast<quint8>(static_cast<unsigned char>(dmiBytes.at(pos + 1)));
        const quint16 handle = static_cast<quint16>(
            static_cast<unsigned char>(dmiBytes.at(pos + 2))
            | (static_cast<quint16>(static_cast<unsigned char>(dmiBytes.at(pos + 3))) << 8));
        if (length < 4 || pos + length > dmiBytes.size())
            break;

        const QByteArray body = dmiBytes.mid(pos, length);
        qsizetype cursor = pos + length;
        QStringList strings;
        if (cursor + 2 <= dmiBytes.size() && dmiBytes.at(cursor) == '\0' && dmiBytes.at(cursor + 1) == '\0') {
            cursor += 2;
        } else {
            bool terminated = false;
            while (cursor < dmiBytes.size()) {
                if (dmiBytes.at(cursor) == '\0') {
                    ++cursor;
                    terminated = true;
                    break;
                }
                const qsizetype nul = dmiBytes.indexOf('\0', cursor);
                if (nul < 0)
                    break;
                strings.append(QString::fromLatin1(dmiBytes.constData() + cursor, static_cast<int>(nul - cursor)));
                cursor = nul + 1;
            }
            if (!terminated)
                break;
        }
        pos = cursor;
        if (type == 127) // End-of-Table sentinel
            break;

        SmbiosRecord rec;
        rec.type = type;
        rec.handle = handle;
        rec.formattedLength = length;
        rec.typeName = smbiosTypeName(type);
        rec.summary = decodeRecordSummary(type, body, strings, rec.details);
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
    QString dmiPath = QStringLiteral("/sys/firmware/dmi/tables/DMI");
    QString entryPath = QStringLiteral("/sys/firmware/dmi/tables/smbios_entry_point");
    // Optional local override: if a DMI file sits next to the binary, load it for offline inspection.
    if (QCoreApplication::instance()) {
        const QString localDmi = QCoreApplication::applicationDirPath() + QStringLiteral("/DMI");
        if (QFile::exists(localDmi)) {
            dmiPath = localDmi;
            entryPath = QCoreApplication::applicationDirPath() + QStringLiteral("/smbios_entry_point");
        }
    }
    table.source = dmiPath;

    QFile dmiFile(dmiPath);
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

    QFile entryFile(entryPath);
    if (entryFile.open(QIODevice::ReadOnly))
        table.version = parseSmbiosEntryPointVersion(entryFile.read(64));

    table.rawBytes = static_cast<int>(bytes.size());
    table.records = parseSmbiosTable(bytes);
    table.status = {ReadState::Available, QString::number(table.records.size()), 0};
    return table;
}
