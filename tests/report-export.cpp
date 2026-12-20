#include "reportexport.h"

#include <QCoreApplication>
#include <cstdio>

namespace {
Attribute ok(const QString &v)
{
    return {ReadState::Available, v, 0};
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    int failures = 0;
    const auto check = [&](bool okCond, const char *message) {
        if (!okCond) {
            std::fprintf(stderr, "FAIL: %s\n", message);
            ++failures;
        }
    };

    // 1. Public vs private MOK certificate classification.
    {
        MokCertificate pub;
        pub.subjectDisplay = QStringLiteral("Fedora Secure Boot CA");
        pub.issuerDisplay = QStringLiteral("Fedora Secure Boot CA");
        check(isPublicMokCertificate(pub), "Public Fedora MOK certificate recognized");

        MokCertificate priv;
        priv.subjectDisplay = QStringLiteral("Jane Doe DKMS Signing Key");
        priv.issuerDisplay = QStringLiteral("Jane Doe <jane@example.org>");
        check(!isPublicMokCertificate(priv), "Personal user MOK certificate treated as private");
    }

    // 2. Private pattern redaction (MAC, enx, UUID, known secrets, preserving PCI BDF & timestamps).
    {
        const QString sample = QStringLiteral(
            "Host my-laptop MAC aa:bb:cc:dd:ee:ff USB enx001122334455 "
            "UUID 12345678-9abc-def0-1234-56789abcdef0 PCI 0000:00:14.3 Time 04:25:00 Serial 5CD60468Z6");
        const QString redacted = redactPrivateText(sample, {QStringLiteral("my-laptop"), QStringLiteral("5CD60468Z6")});
        check(!redacted.contains(QStringLiteral("my-laptop")), "Hostname secret redacted");
        check(!redacted.contains(QStringLiteral("5CD60468Z6")), "Serial secret redacted");
        check(redacted.contains(QStringLiteral("XX:XX:XX:XX:XX:XX")), "MAC address replaced with XX:XX:XX:XX:XX:XX");
        check(redacted.contains(QStringLiteral("enxXXXXXXXXXXXX")), "enx MAC interface name masked");
        check(!redacted.contains(QStringLiteral("12345678-9abc")), "UUID redacted");
        check(redacted.contains(QStringLiteral("PCI 0000:00:14.3")), "PCI BDF preserved");
        check(redacted.contains(QStringLiteral("Time 04:25:00")), "Clock timestamp preserved");
    }

    // 3. Full report (System Information + Device Tree + DMI) with redaction ON vs OFF.
    {
        ReportExportData data;
        data.capturedAt = QStringLiteral("2026-12-20T04:25:00Z");
        data.appVersion = QStringLiteral("2.0.0");
        data.system.values.insert(QStringLiteral("hostname"), ok(QStringLiteral("alice-workstation")));
        data.system.values.insert(QStringLiteral("os"), ok(QStringLiteral("Fedora Linux 43")));
        data.system.values.insert(QStringLiteral("kernel"), ok(QStringLiteral("6.18.0")));
        data.system.values.insert(QStringLiteral("architecture"), ok(QStringLiteral("x86_64")));
        data.system.values.insert(QStringLiteral("manufacturer"), ok(QStringLiteral("HP")));
        data.system.values.insert(QStringLiteral("model"), ok(QStringLiteral("HP OmniBook 7")));
        data.system.values.insert(QStringLiteral("product_serial"), ok(QStringLiteral("5CD60468Z6")));
        data.system.values.insert(QStringLiteral("board_vendor"), ok(QStringLiteral("HP")));
        data.system.values.insert(QStringLiteral("board_model"), ok(QStringLiteral("8E60")));
        data.system.values.insert(QStringLiteral("cpu"), ok(QStringLiteral("Intel Core Ultra X7")));
        data.system.values.insert(QStringLiteral("physical_memory"), ok(QStringLiteral("34359738368")));
        data.system.values.insert(QStringLiteral("memory"), ok(QStringLiteral("32212254720")));

        MokCertificate fedoraCert;
        fedoraCert.subjectDisplay = QStringLiteral("Fedora Secure Boot CA");
        fedoraCert.issuerDisplay = QStringLiteral("Fedora Secure Boot CA");
        fedoraCert.expires = QStringLiteral("2035-01-01");
        MokCertificate personalCert;
        personalCert.subjectDisplay = QStringLiteral("Alice Personal Key");
        personalCert.issuerDisplay = QStringLiteral("Alice <alice@example.org>");
        personalCert.expires = QStringLiteral("2030-01-01");
        data.system.mok.status = ok(QStringLiteral("2"));
        data.system.mok.certificates = {fedoraCert, personalCert};

        data.system.dmi.status = ok(QStringLiteral("2"));
        data.system.dmi.version = QStringLiteral("3.7");
        data.system.dmi.records = {
            {1, 0x0001, 27, QStringLiteral("System Information"),
             QStringLiteral("HP · HP OmniBook 7 · Serial 5CD60468Z6"), {}},
            {41, 0x000f, 11, QStringLiteral("Onboard Device"),
             QStringLiteral("Onboard IGD · Video · Enabled · PCI 0000:00:02.0"), {}},
        };

        data.tree.view = QStringLiteral("Devices by type");
        data.tree.capturedAt = data.capturedAt;
        data.tree.rows = {
            {QStringLiteral("alice-workstation"), 0, true, true, -1, true},
            {QStringLiteral("USB Ethernet [enx001122334455]"), 1, false, false, -1, false},
            {QStringLiteral("Intel Wi-Fi 7 <script>"), 1, false, false, -1, false},
        };

        // 3a. Redacted HTML report.
        ReportExportOptions htmlRedacted {true, true, true, true};
        const QByteArray htmlOut = buildReportHtml(data, htmlRedacted);
        check(htmlOut.contains("<nav class=\"toc\""), "HTML includes Table of Contents");
        check(htmlOut.contains("QLinuxDeviceManager 2.0.0"), "HTML includes application version");
        check(htmlOut.contains("href=\"#sec-os\"") && htmlOut.contains("href=\"#sec-dmi\"")
                  && htmlOut.contains("href=\"#sec-device-tree\""),
              "TOC links to included System Information, DMI, and Device Tree sections");
        check(htmlOut.contains("class=\"back-to-top\"") && htmlOut.contains("href=\"#top\""),
              "HTML includes floating Back to Top anchor");
        check(!htmlOut.contains("alice-workstation"), "Redacted HTML hides hostname in OS and Device Tree");
        check(htmlOut.contains("<summary>This computer</summary>"),
              "Redacted HTML replaces computer root node with This computer");
        check(!htmlOut.contains("5CD60468Z6"), "Redacted HTML strips DMI laptop serial number");
        check(htmlOut.contains("Serial [redacted]"), "Redacted HTML marks stripped DMI serial cleanly");
        check(htmlOut.contains("Fedora Secure Boot CA"), "Redacted HTML preserves public Fedora MOK cert");
        check(!htmlOut.contains("Alice Personal Key") && !htmlOut.contains("alice@example.org"),
              "Redacted HTML omits private MOK owner and issuer");
        check(htmlOut.contains("enxXXXXXXXXXXXX"), "Redacted HTML masks USB NIC MAC name");
        check(htmlOut.contains("PCI 0000:00:02.0"), "Redacted HTML preserves PCI BDF");
        check(!htmlOut.contains("<script>"), "HTML escapes device labels safely");
        check(!htmlOut.contains("<link ") && !htmlOut.contains("<script src="), "HTML is self-contained offline");

        // 3b. Unredacted plain text report.
        ReportExportOptions txtFull {true, true, false, false};
        const QByteArray txtOut = buildReportText(data, txtFull);
        check(txtOut.contains("QLinuxDeviceManager 2.0.0"), "Plain text includes application version");
        check(txtOut.contains("alice-workstation") && txtOut.contains("5CD60468Z6")
                  && txtOut.contains("Alice Personal Key") && txtOut.contains("enx001122334455"),
              "Unredacted text preserves hostname, serial, private MOK, and interface name");

        // 3c. Non-root DMI (PermissionDenied) is omitted cleanly from export.
        data.system.dmi.status = {ReadState::PermissionDenied, {}, 13};
        data.system.dmi.records.clear();
        const QByteArray nonRootHtml = buildReportHtml(data, htmlRedacted);
        const QByteArray nonRootTxt = buildReportText(data, {true, true, true, false});
        check(!nonRootHtml.contains("sec-dmi") && !nonRootTxt.contains("=== DMI"),
              "Unreadable DMI section is omitted cleanly from non-root exports");
    }

    // 4. Tree-only redacted exports (including short hostnames < 3 chars) never leak hostname.
    {
        ReportExportData treeOnly;
        treeOnly.capturedAt = QStringLiteral("2026-12-20T04:25:00Z");
        treeOnly.appVersion = QStringLiteral("2.0.0");
        treeOnly.tree.view = QStringLiteral("Devices by type");
        treeOnly.tree.capturedAt = treeOnly.capturedAt;
        treeOnly.tree.rows = {
            {QStringLiteral("alice-workstation"), 0, true, true, -1, true},
            {QStringLiteral("Bluetooth Adapter (alice-workstation)"), 1, false, false, -1, false},
        };

        const QByteArray txtRedacted = buildReportText(treeOnly, {false, true, true, false});
        const QByteArray htmlRedacted = buildReportHtml(treeOnly, {false, true, true, true});
        check(!txtRedacted.contains("alice-workstation") && txtRedacted.contains("\nThis computer\n"),
              "Tree-only redacted text replaces computer node with This computer and scrubs hostname");
        check(!htmlRedacted.contains("alice-workstation")
                  && htmlRedacted.contains("<summary>This computer</summary>"),
              "Tree-only redacted HTML replaces computer node with This computer and scrubs hostname");

        const QByteArray txtUnredacted = buildReportText(treeOnly, {false, true, false, false});
        check(txtUnredacted.contains("alice-workstation"),
              "Tree-only unredacted text preserves hostname");

        ReportExportData shortHost = treeOnly;
        shortHost.tree.rows = {
            {QStringLiteral("pc"), 0, true, true, -1, true},
            {QStringLiteral("Intel Wi-Fi 7"), 1, false, false, -1, false},
        };
        const QByteArray shortTxt = buildReportText(shortHost, {false, true, true, false});
        const QByteArray shortHtml = buildReportHtml(shortHost, {false, true, true, true});
        check(shortTxt.contains("\nThis computer\n") && !shortTxt.contains("\npc\n"),
              "Short (<3 char) hostname on computer node is replaced in redacted text");
        check(shortHtml.contains("<summary>This computer</summary>")
                  && !shortHtml.contains("<summary>pc</summary>"),
              "Short (<3 char) hostname on computer node is replaced in redacted HTML");
    }

    // 5. Filtered device tree query is omitted when redaction is enabled.
    {
        ReportExportData filtered;
        filtered.capturedAt = QStringLiteral("2026-12-20T04:25:00Z");
        filtered.appVersion = QStringLiteral("2.0.0");
        filtered.tree.view = QStringLiteral("Devices by type");
        filtered.tree.query = QStringLiteral("5CD604");
        filtered.tree.capturedAt = filtered.capturedAt;
        filtered.tree.rows = {
            {QStringLiteral("alice-workstation"), 0, true, true, -1, true},
            {QStringLiteral("NVMe SSD"), 1, false, false, -1, false},
        };

        const QByteArray txtRedacted = buildReportText(filtered, {false, true, true, false});
        const QByteArray htmlRedacted = buildReportHtml(filtered, {false, true, true, true});
        check(!txtRedacted.contains("5CD604") && txtRedacted.contains("Filter:   Filtered device tree"),
              "Redacted plain text omits search query and notes filtered device tree");
        check(!htmlRedacted.contains("5CD604") && htmlRedacted.contains("<span>Filtered device tree</span>"),
              "Redacted HTML omits search query and notes filtered device tree");

        const QByteArray txtFull = buildReportText(filtered, {false, true, false, false});
        const QByteArray htmlFull = buildReportHtml(filtered, {false, true, false, true});
        check(txtFull.contains("Filter:   5CD604"),
              "Unredacted plain text preserves search query");
        check(htmlFull.contains("Search filter: 5CD604"),
              "Unredacted HTML preserves search query");
    }

    return failures ? 1 : 0;
}
