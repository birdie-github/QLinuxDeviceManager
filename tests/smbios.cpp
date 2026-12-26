#include "collectors/system/smbios.h"
#include "reports/system/pages.h"

#include <QCoreApplication>
#include <QLocale>
#include <cstdio>

using DeviceReport::System::formatSmbiosSummary;

namespace {
QByteArray makeRecord(quint8 type, quint16 handle, const QByteArray &payload, const QStringList &strings)
{
    QByteArray out;
    const quint8 len = static_cast<quint8>(4 + payload.size());
    out.append(static_cast<char>(type));
    out.append(static_cast<char>(len));
    out.append(static_cast<char>(handle & 0xff));
    out.append(static_cast<char>((handle >> 8) & 0xff));
    out.append(payload);
    if (strings.isEmpty()) {
        out.append('\0');
        out.append('\0');
    } else {
        for (const QString &s : strings) {
            out.append(s.toLatin1());
            out.append('\0');
        }
        out.append('\0');
    }
    return out;
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QLocale::setDefault(QLocale::c());
    int failures = 0;
    const auto check = [&](bool ok, const char *message) {
        if (!ok) {
            std::fprintf(stderr, "FAIL: %s\n", message);
            ++failures;
        }
    };

    // 1. SMBIOS entry point version parsing (3.x and 2.x).
    {
        QByteArray ep3(24, '\0');
        ep3.replace(0, 5, "_SM3_");
        ep3[7] = 3;
        ep3[8] = 7;
        ep3[9] = 0;
        check(parseSmbiosEntryPointVersion(ep3) == QStringLiteral("3.7"),
              "SMBIOS 3.7 entry point version parsed");

        QByteArray ep2(31, '\0');
        ep2.replace(0, 4, "_SM_");
        ep2[6] = 2;
        ep2[7] = 8;
        check(parseSmbiosEntryPointVersion(ep2) == QStringLiteral("2.8"),
              "SMBIOS 2.8 entry point version parsed");

        check(parseSmbiosEntryPointVersion(QByteArray("garbage")).isEmpty(),
              "Invalid entry point yields empty version");
    }

    // 2. Full synthetic DMI table (Types 0, 8, 17, 22, 41, 45, 221 + Type 127 sentinel).
    {
        QByteArray table;

        // Type 41 (put out-of-order to verify sorting by Type then Handle).
        QByteArray t41(7, '\0');
        t41[0] = 1;           // ref string #1
        t41[1] = static_cast<char>(0x83); // enabled + Video (0x03)
        t41[2] = 1;           // instance
        t41[3] = 0; t41[4] = 0; // seg 0000
        t41[5] = 0;           // bus 00
        t41[6] = 0x10;        // dev 02, fn 0
        table.append(makeRecord(41, 0x000f, t41, {QStringLiteral("Onboard IGD")}));

        // Type 0 (BIOS Information with extended 32 MiB ROM + UEFI bit).
        QByteArray t0(22, '\0');
        t0[0] = 1; // vendor
        t0[1] = 2; // version
        t0[4] = 3; // date
        t0[5] = static_cast<char>(0xff); // extended ROM size at offset 0x18 (payload 20)
        t0[15] = 0x08; // UEFI supported (offset 0x13 = payload 15)
        t0[20] = 32;   // 32 MiB (unit 0)
        t0[21] = 0;
        table.append(makeRecord(0, 0x0000, t0, {QStringLiteral("AMI"), QStringLiteral("F.12"), QStringLiteral("04/16/2026")}));

        // Type 8 (Port Connector: USB Type-C).
        QByteArray t8(5, '\0');
        t8[0] = 1;    // internal ref
        t8[1] = 0x00; // internal conn none
        t8[2] = 2;    // external ref
        t8[3] = 0x12; // USB
        t8[4] = 0x23; // Thunderbolt / USB-C
        table.append(makeRecord(8, 0x0006, t8, {QStringLiteral("Right USB 3.2 GEN4"), QStringLiteral("Right Type C")}));

        // Type 17 (16 GiB LPDDR5 @ 8533 MT/s).
        QByteArray t17(30, '\0');
        t17[8] = 0x00; t17[9] = 0x40;   // 16384 MiB (offset 0x0c)
        t17[12] = 1;                    // device locator (0x10)
        t17[13] = 2;                    // bank locator (0x11)
        t17[14] = 0x23;                 // LPDDR5 (0x12)
        t17[17] = 0x55; t17[18] = 0x21; // 8533 MT/s (0x15)
        t17[19] = 3;                    // manufacturer (0x17)
        t17[28] = 0x55; t17[29] = 0x21; // configured 8533 MT/s (0x20)
        table.append(makeRecord(17, 0x0014, t17, {QStringLiteral("Bottom - on board"), QStringLiteral("BANK 0"), QStringLiteral("Samsung")}));

        // Type 22 (Portable Battery: 7007 * 10 mWh = 70.07 Wh, 15.4 V, SBDS LION).
        QByteArray t22(18, '\0');
        t22[0] = 1; // location
        t22[4] = 2; // device name
        t22[5] = 0x02; // Unknown -> check SBDS chemistry
        t22[6] = static_cast<char>(7007 & 0xff);
        t22[7] = static_cast<char>((7007 >> 8) & 0xff);
        t22[8] = static_cast<char>(15400 & 0xff);
        t22[9] = static_cast<char>((15400 >> 8) & 0xff);
        t22[16] = 3;  // SBDS chemistry (offset 0x14)
        t22[17] = 10; // multiplier (offset 0x15)
        table.append(makeRecord(22, 0x000d, t22, {QStringLiteral("Primary"), QStringLiteral("HH04070XL"), QStringLiteral("LION")}));

        // Type 45 (Firmware Inventory).
        QByteArray t45(19, '\0');
        t45[0] = 1; // name
        t45[1] = 2; // version
        t45[5] = 3; // release date (0x09)
        t45[6] = 4; // manufacturer (0x0a)
        t45[18] = 4; // Enabled (0x16)
        table.append(makeRecord(45, 0x0012, t45,
                                {QStringLiteral("TPM Firmware"), QStringLiteral("2BC0015.205CA"),
                                 QStringLiteral("2021-05-15T00:00:00Z"), QStringLiteral("INTEL")}));

        // Type 221 (OEM-specific).
        table.append(makeRecord(221, 0x0019, QByteArray(8, '\0'),
                                {QStringLiteral("FSP Binary Version"), QStringLiteral("02.11.0026.0740")}));

        // End-of-table sentinel (must not be emitted as a record).
        table.append(makeRecord(127, 0x002d, {}, {}));

        const QVector<SmbiosRecord> records = parseSmbiosTable(table);
        check(records.size() == 7, "All 7 non-sentinel SMBIOS structures parsed");
        if (records.size() == 7) {
            check(records[0].type == 0 && formatSmbiosSummary(records[0]) == QStringLiteral("AMI · Version F.12 · 04/16/2026 · 32 MiB ROM · UEFI"),
                  "Type 0 BIOS Information decoded");
            check(records[1].type == 8 && formatSmbiosSummary(records[1]) == QStringLiteral("Right Type C (Right USB 3.2 GEN4) · Thunderbolt / USB-C · USB"),
                  "Type 8 Port Connector decoded");
            check(records[2].type == 17 && formatSmbiosSummary(records[2]) == QStringLiteral("Bottom - on board (BANK 0) · 16 GiB LPDDR5 · Samsung · 8533 MT/s"),
                  "Type 17 Memory Device decoded");
            check(records[3].type == 22 && formatSmbiosSummary(records[3]) == QStringLiteral("Primary · HH04070XL · LION · 70.07 Wh · 15.4 V"),
                  "Type 22 Portable Battery decoded");
            check(records[4].type == 41 && formatSmbiosSummary(records[4]) == QStringLiteral("Onboard IGD · Video · Enabled · PCI 0000:00:02.0"),
                  "Type 41 Onboard Device decoded and sorted");
            check(records[5].type == 45 && formatSmbiosSummary(records[5]) == QStringLiteral("TPM Firmware · 2BC0015.205CA · INTEL · 2021-05-15T00:00:00Z · Enabled"),
                  "Type 45 Firmware Inventory decoded");
            check(records[6].type == 221 && records[6].typeName == QStringLiteral("OEM-specific")
                      && formatSmbiosSummary(records[6]) == QStringLiteral("FSP Binary Version\n02.11.0026.0740"),
                  "Type 221 OEM-specific strings formatted on separate lines without truncation");
        }
    }

    // 3. Structured sensitive fields (Type 1/2/3/17 serials vs Type 8 "Serial Port").
    {
        QByteArray table;

        // Type 1 (System Information with serial number).
        QByteArray t1(23, '\0');
        t1[0] = 1; // manufacturer
        t1[1] = 2; // product
        t1[3] = 3; // serial
        table.append(makeRecord(1, 0x0001, t1,
                                {QStringLiteral("HP"), QStringLiteral("HP OmniBook 7"), QStringLiteral("5CD60468Z6")}));

        // Type 8 (Port Connector: Serial Port — must never be treated as a serial number).
        QByteArray t8(5, '\0');
        t8[0] = 1;    // internal ref
        t8[1] = 0x08; // DB-9 (male)
        t8[4] = 0x09; // Serial Port (16550A)
        table.append(makeRecord(8, 0x0008, t8, {QStringLiteral("COM1")}));

        // Type 17 (Memory Device with DIMM serial at offset 0x18).
        QByteArray t17(30, '\0');
        t17[8] = 0x00; t17[9] = 0x42; // 16896 MiB
        t17[12] = 1;                  // locator (0x10)
        t17[14] = 0x22;               // DDR5 (0x12)
        t17[19] = 2;                  // manufacturer (0x17)
        t17[21] = 4; // asset tag
        t17[22] = 5; // part number
        t17[20] = 3;                  // serial number (0x18)
        table.append(makeRecord(17, 0x0011, t17,
                                {QStringLiteral("DIMM_A1"), QStringLiteral("Crucial"), QStringLiteral("DIMMSER9988"),
                                 QStringLiteral("DIMM-ASSET"), QStringLiteral("DIMM-PART")}));

        const QVector<SmbiosRecord> records = parseSmbiosTable(table);
        check(records.size() == 3, "Structured redaction fixture parsed all 3 records");
        if (records.size() == 3) {
            check(formatSmbiosSummary(records[0]) == QStringLiteral("HP · HP OmniBook 7 · Serial 5CD60468Z6")
                      && formatSmbiosSummary(records[0], true) == QStringLiteral("HP · HP OmniBook 7 · Serial [redacted]")
                      && records[0].sensitiveValues == QStringList {QStringLiteral("5CD60468Z6")},
                  "Type 1 serial is preserved structurally and redacted without regex parsing");
            check(formatSmbiosSummary(records[1]) == QStringLiteral("COM1 · Serial Port · DB-9 (male)")
                      && formatSmbiosSummary(records[1], true) == formatSmbiosSummary(records[1])
                      && records[1].sensitiveValues.isEmpty(),
                  "Type 8 Serial Port is not misclassified as a serial number");
            check(records[2].sensitiveValues == QStringList {QStringLiteral("DIMMSER9988"),
                      QStringLiteral("DIMM-ASSET"), QStringLiteral("DIMM-PART")}
                      && formatSmbiosSummary(records[2]).contains(QStringLiteral("Crucial"))
                      && formatSmbiosSummary(records[2], true) == QStringLiteral("DIMM_A1 · 16.5 GiB DDR5 · [redacted]"),
                  "DIMM manufacturer is masked locally and identifiers are registered for reuse");
        }
    }

    for (int type : {11, 12, 39, 128, 221, 255}) {
        QByteArray payload(18, '\0');
        payload[0] = 2;
        payload[4] = 1;
        payload[5] = 2;
        const QStringList values {QStringLiteral("Private-A"), QStringLiteral("Private-B")};
        const auto records = parseSmbiosTable(makeRecord(type, 1, payload, values));
        check(records.size() == 1 && formatSmbiosSummary(records[0]) == values.join(QLatin1Char('\n'))
                  && formatSmbiosSummary(records[0], true) == QStringLiteral("[redacted]\n[redacted]")
                  && (type != 39 || records[0].sensitiveValues == values),
              "Opaque strings stay local and PSU identifiers are registered");
    }
    for (int type : {2, 3, 4}) {
        QByteArray payload(32, '\0');
        const int serial = type == 4 ? 28 : 3;
        payload[serial] = 1;
        payload[serial + 1] = 2;
        QStringList values {QStringLiteral("Serial-A"), QStringLiteral("Asset-B")};
        if (type == 4) {
            payload[serial + 2] = 3;
            values.append(QStringLiteral("Part-C"));
        }
        const auto records = parseSmbiosTable(makeRecord(type, 1, payload, values));
        check(records.size() == 1 && records[0].sensitiveValues == values,
              "Board, chassis and processor identifiers are registered");
    }

    // The individual sysfs entries and the complete DMI table use the same decoders.
    for (int code = 3; code <= 36; ++code) {
        QByteArray chassis(5, '\0');
        chassis[1] = static_cast<char>(code | 0x80);
        const auto rows = parseSmbiosTable(makeRecord(3, 1, chassis, {}));
        check(rows.size() == 1 && !decodeChassisType(code).isEmpty()
                  && formatSmbiosSummary(rows.first()) == decodeChassisType(code),
              "Lock bit does not change the chassis type in either projection");
    }
    check(decodeChassisType(0x8a) == QStringLiteral("Notebook")
              && decodeChassisType(0x10a).isEmpty() && decodeChassisType(-118).isEmpty(),
          "Mask only valid one-byte chassis codes");

    {
        QByteArray bios(0x1a - 4, '\0');
        bios[0x09 - 4] = static_cast<char>(0xff);
        bios[0x18 - 4] = 2;
        bios[0x19 - 4] = 0x40;
        const auto raw = makeRecord(0, 1, bios, {});
        qulonglong bytes = 0;
        const auto rows = parseSmbiosTable(raw);
        check(parseBiosSmbiosRomBytes(raw, bytes) && bytes == (2ULL << 30)
                  && rows.size() == 1 && formatSmbiosSummary(rows.first()) == QStringLiteral("2 GiB ROM"),
              "Extended GiB ROM size agrees across both readers");
        bios[0x19 - 4] = static_cast<char>(0x80);
        const auto reserved = makeRecord(0, 1, bios, {});
        check(!parseBiosSmbiosRomBytes(reserved, bytes)
                  && !formatSmbiosSummary(parseSmbiosTable(reserved).value(0)).contains(QStringLiteral("ROM")),
              "Reserved size units do not produce a ROM capacity");
        const auto truncated = raw.chopped(1);
        check(!parseBiosSmbiosRomBytes(truncated, bytes) && parseSmbiosTable(truncated).isEmpty(),
              "Both readers require the complete double-NUL terminator");
    }
    {
        QByteArray system(4, '\0');
        system[0] = 1;
        system[1] = 3;
        system[2] = 2;
        const auto raw = makeRecord(1, 1, system, {QStringLiteral(" Not Available "),
            QStringLiteral("SYSTEM VERSION"), QStringLiteral("Example")});
        const auto rows = parseSmbiosTable(raw);
        check(rows.size() == 1 && formatSmbiosSummary(rows.first()) == QStringLiteral("Example"),
              "Ignoring placeholder fields preserves subsequent string indices");
    }

    // 4. Truncated/malformed input stops cleanly without crashing.
    {
        QByteArray bad;
        bad.append(char(1));
        bad.append(char(2)); // invalid length < 4
        bad.append(char(0));
        bad.append(char(0));
        check(parseSmbiosTable(bad).isEmpty(), "Invalid length < 4 stops cleanly");
    }

    return failures ? 1 : 0;
}
