#include "receivers/reportexport.h"
#include "receivers/compact.h"
#include "reports/document.h"
#include "reports/devices/commonpages.h"
#include "reports/valueformat.h"
#include "collectors/system/cputopology.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <cstdio>

namespace {
QJsonObject snapshot(const QByteArray &html)
{
    const QByteArray marker = "<script id=\"snapshot\" type=\"application/json\">";
    const auto start = html.indexOf(marker);
    if (start < 0) return {};
    const auto pos = start + marker.size();
    const auto end = html.indexOf("</script>", pos);
    if (end < 0) return {};
    return QJsonDocument::fromJson(html.mid(pos, end - pos)).object();
}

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

    for (const auto &item : reportFormats) {
        const bool html = item.format == ReportFormat::Html;
        for (bool tree : {false, true}) {
            ReportExportOptions opts;
            opts.format = item.format;
            opts.includeTree = tree;
            opts.detailed = opts.filtered = true;
            opts.normalize();
            check(opts.valid() && opts.filtered == tree && opts.detailed == tree
                      && opts.includeIcons == (html && tree) && opts.redactPrivate,
                  "All trees support details and filtering, icons require HTML");
            opts.includeSystem = false;
            check(opts.valid() == tree, "A report requires at least one section");
        }
    }

    {
        const ReportInternal::ReportTableBlock table{
            {}, {"A", "B", "C"}, {{"x\nlong", "y\nmid\nend", "z\nlast"}}};
        check(ReportInternal::formatTextTable(table).endsWith(
                  "x     y    z\nlong  mid  last\n      end"),
              "Text tables preserve and align continuation lines in every column");
    }

    // Exercise the same disclosure boundary used by both formats, independent
    // of current hardware and of whether a secret happens to match a pattern.
    {
        DeviceReport::Document doc;
        auto *group = doc.group("Group");
        group->field("Local", "hidden");
        auto &field = group->field("Shown", "public", "hint", "copy source");
        field.disclosure = DeviceReport::Disclosure::Include;
        field.copyText = "clipboard override";
        field.copyNote = "copy note";
        field.action.fallback = "action payload";
        auto &identity = group->subgroup("Identity");
        identity.titleDisclosure = DeviceReport::Disclosure::Include;
        identity.field("Owner", "A1").disclosure = DeviceReport::Disclosure::Private;
        DeviceReport::Table table({"Model", "Serial"});
        table.rows.append(DeviceReport::Row{{"Disk", "B2"}, "row hint", "row override"});
        group->table(table);
        table.reportTitle = "Devices";
        table.privateColumns = {1};
        group->table(std::move(table));
        for (bool redact : {false, true}) {
            ReportInternal::ReportSection page;
            ReportInternal::appendDisclosedContent(page, doc, redact, ReportInternal::ReportRedactor{});
            check(page.groups.size() == 1 && page.groups.first().title.isEmpty(),
                  "Local group headings stay private");
            const auto section = page.groups.value(0);
            check(section.fields.size() == 2 && section.fields.first().key == "Shown"
                  && section.fields.first().value == "public" && section.fields.last().key == "Identity / Owner"
                  && section.fields.last().value == (redact ? "[redacted]" : "A1"),
                  "Only opted-in fields and their display values cross the publication boundary");
            check(section.tables.size() == 1 && section.tables.first().title == "Devices"
                  && section.tables.first().rows.size() == 1
                  && section.tables.first().rows.first() == QStringList{"Disk", redact ? "[redacted]" : "B2"},
                  "Unnamed tables stay local and private columns redact structurally");
        }
    }

    {
        const QString source = "/sys/devices/pci0000:00/0000:00:02.0/resource";
        const auto data = parsePciResources("FE000000 FE00FFFF 2200", source);
        const auto page = ReportInternal::disclosed(DeviceReport::resources(data), true);
        const auto row = page.rows.value(0);
        check(page.rows.size() == 1 && row.cells.value(1) == "00000000FE000000 – 00000000FE00FFFF"
              && row.cells.value(2).contains("BAR 0") && row.cells.value(2).contains("Prefetchable")
              && row.hint.isEmpty() && row.copyText.isEmpty() && !row.id.contains(source)
              && !page.text().contains(source), "Publish PCI allocations without sysfs provenance");
    }

    {
        DeviceReport::Document doc;
        doc.privateGroup("opaque-name — Link", "Interface 1 — Link")->reportField("MTU", "1500");
        for (bool redact : {true, false}) {
            const auto page = ReportInternal::disclosed(doc, redact);
            check(page.sections.size() == 1
                      && page.sections.front().title == (redact ? "Interface 1 — Link" : "opaque-name — Link"),
                  "Redacted headings preserve context without revealing private names");
        }
    }

    // Exercise the same projection the offline and live providers consume.
    {
        using namespace DeviceReport;
        using ReportInternal::disclosed;
        const ReportInternal::ReportRedactor secrets(QStringList{"SECRET"});
        Document doc;
        doc.notice = "SECRET notice";
        doc.noticeDisclosure = Disclosure::Include;
        doc.emptyText = "LOCAL";
        doc.copyFooter = doc.hint = doc.preferredId = "LOCAL";
        auto *section = doc.group("LOCAL");
        section->field("raw EFI", "LOCAL");
        auto &shown = section->reportField("Label SECRET", "visible", "LOCAL");
        shown.action.caption = shown.copyText = "LOCAL";
        Table table({"Header SECRET", "Identifier"});
        table.reportTitle = "Facts SECRET";
        table.privateColumns = {1};
        table.rows.append(Row{{"ok", "opaque-serial"}, "LOCAL", "LOCAL"});
        table.rows.last().info.append(CellInfo{"LOCAL", "LOCAL"});
        section->table(table);
        section->privateField("Wireless", "opaque-ssid");
        Record record{"LOCAL", "peer-alias", {}};
        record.body.reportField("State", "paired");
        record.body.field("raw", "LOCAL");
        section->records.append(record);
        record.disclosure = Disclosure::Private;
        section->records.append(record);

        for (bool redact : {true, false}) {
            const auto safe = disclosed(doc, redact, secrets);
            check(safe.mode == Document::Mode::Report && safe.sections.size() == 1
                      && safe.emptyText.isEmpty() && safe.preferredId.isEmpty() && safe.hint.isEmpty()
                      && safe.copyFooter.isEmpty() && safe.notice.contains("SECRET") == !redact,
                  "Only approved report metadata survives");
            if (safe.sections.empty()) continue;
            const auto &group = safe.sections.front();
            check(group.title.isEmpty() && group.items.size() == 3 && group.records.size() == 1,
                  "Local headings, fields and records stay local");
            if (group.items.size() != 3 || group.records.size() != 1) continue;
            const auto *first = std::get_if<Field>(&group.items.at(0));
            const auto *middle = std::get_if<Table>(&group.items.at(1));
            const auto *last = std::get_if<Field>(&group.items.at(2));
            check(first && first->value == "visible" && first->caption.contains("SECRET") == !redact
                      && first->action.caption.isEmpty() && first->source.isEmpty() && first->copyText.isEmpty()
                      && last && last->value == (redact ? "[redacted]" : "opaque-ssid"),
                  "Ordered fields exclude action and clipboard data");
            check(middle && middle->title.contains("SECRET") == !redact
                      && middle->headers.first().contains("SECRET") == !redact
                      && middle->rows.first().info.isEmpty() && middle->rows.first().hint.isEmpty()
                      && middle->rows.first().cells.last() == (redact ? "[redacted]" : "opaque-serial"),
                  "Table captions, headers, private columns and cell metadata");
            const auto &peer = group.records.first();
            check(peer.id != "LOCAL" && peer.title == (redact ? "[redacted]" : "peer-alias")
                      && peer.body.items.size() == 1, "Nested records use fresh IDs and filtered content");

            for (auto mode : {Document::Mode::Selector, Document::Mode::Summary}) {
                Document entries;
                entries.mode = mode;
                entries.summaryHeaders = {"Layer", "Mount"};
                entries.headersDisclosure = Disclosure::Include;
                entries.privateColumns = {1};
                Entry item;
                item.id = item.hint = item.copyText = "LOCAL";
                item.title = "volume-label";
                item.cells = {"partition", "/media/owner"};
                item.group("LOCAL")->reportField("Capacity", "128 GiB");
                entries.entries.append(item);
                item.disclosure = Disclosure::Private;
                entries.entries.append(item);
                const auto projected = disclosed(entries, redact, secrets);
                check(projected.mode == mode && projected.entries.size() == 1
                          && projected.entries.first().title == (redact ? "[redacted]" : "volume-label")
                          && projected.entries.first().cells.last() == (redact ? "[redacted]" : "/media/owner")
                          && projected.entries.first().copyText.isEmpty() && projected.entries.first().id != "LOCAL"
                          && projected.entries.first().sections.size() == 1, "Selector and summary bodies");
            }
            Document rows;
            rows.mode = Document::Mode::Rows;
            rows.summaryHeaders = {"Resource", "Address"};
            rows.headersDisclosure = Disclosure::Include;
            rows.privateColumns = {1};
            rows.rows.append(Row{{"IRQ", "address"}, "LOCAL", "LOCAL"});
            rows.rows.append(rows.rows.first());
            rows.rows.last().disclosure = Disclosure::Include;
            const auto resources = disclosed(rows, redact, secrets);
            check(resources.rows.size() == 1 && resources.rows.first().hint.isEmpty()
                      && resources.rows.first().cells.last() == (redact ? "[redacted]" : "address"),
                  "Resource rows opt in separately");
            Document values;
            values.mode = Document::Mode::Values;
            values.values.append(Value{"efi/hex", "EFI", "LOCAL", "LOCAL", {}, true, true});
            values.values.append(Value{"LOCAL", "Firmware", "opaque-version", "LOCAL", {}, true, false,
                                       Disclosure::Private});
            const auto details = disclosed(values, redact, secrets);
            check(details.values.size() == 1 && details.values.first().advanced
                      && details.values.first().id != "LOCAL" && details.values.first().source.isEmpty()
                      && details.values.first().text == (redact ? "[redacted]" : "opaque-version"),
                  "Advanced values preserve flags without leaking raw EFI, IDs or sources");
            const auto label = ReportInternal::disclosedLabel("Adapter SECRET", false, redact, secrets);
            check(label == (redact ? "Adapter [redacted]" : "Adapter SECRET"), "Tree labels retain models and scrub secrets");
        }
        check(doc.sections.front().title == "LOCAL" && doc.sections.front().items.size() == 4,
              "Projection leaves the local report intact");
        check(secrets.redact("1.4.303.2 256.0.0.1 255.255.255.255 001.002.003.004 1.4.1.2")
                  == "1.4.303.2 256.0.0.1 [redacted] [redacted] [redacted]",
              "Only possible IPv4 addresses are masked in unstructured text");
        check(secrets.redact("10.0.0.1 version 1.4.1.2 192.0.2.3 SECRET", u"1.4.1.2")
                  == "[redacted] version 1.4.1.2 [redacted] [redacted]",
              "A version exemption applies only to that token and retains other redactions");
        const ReportInternal::ReportRedactor knownVersion(QStringList{"1.4.1.2"});
        check(knownVersion.redact("1.4.1.2", u"1.4.1.2") == "[redacted]",
              "Known secrets take precedence over version metadata");
        const auto text = secrets.redact("10.20.30.40 fe80::1234 /home/alice/file /mnt/data");
        check(!text.contains("10.20") && !text.contains("1234") && !text.contains("alice")
                  && !text.contains("mnt"), "Address and path patterns");
    }

    check(redactPrivateText("/sys/devices/pci0000:00 /dev/video0 /usr/lib/modules/kernel.ko /dev/disk/by-id/serial /dev/mapper/personal")
              == "/sys/devices/pci0000:00 /dev/video0 /usr/lib/modules/kernel.ko [redacted] [redacted]",
          "Keep kernel locations and device nodes while masking persistent aliases");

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

    {
        const ReportInternal::ReportRedactor hosts(SystemProperties{},
            {"atlas.example.org", "This computer", "192.0.2.1", "pc.example.org"});
        check(hosts.redact("ATLAS.example.org atlas atlas2 This computer 192 pc")
                  == "[redacted] [redacted] atlas2 This computer 192 pc",
              "Mask full and short hostnames without matching prefixes, placeholders or short tokens");
        check(hosts.redact("wwx012345abcdef ibx012345ABCDEF ibx12 wwx012345abcdef0")
                  == "wwxXXXXXXXXXXXX ibxXXXXXXXXXXXX ibx12 wwx012345abcdef0",
              "Mask only complete MAC-shaped interface names");
        check(hosts.redact("/tmp/name /opt/name /srv/name /snap/name /optional/name")
                  == "[redacted] [redacted] [redacted] [redacted] /optional/name",
              "Mask additional absolute path roots without matching longer directory names");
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
        data.system.values.insert(QStringLiteral("board_vendor"), ok(QStringLiteral("HP")));
        data.system.values.insert(QStringLiteral("board_model"), ok(QStringLiteral("8E60")));
        data.system.values.insert(QStringLiteral("cpu"), ok(QStringLiteral("Intel Core Ultra X7")));
        data.system.values.insert(QStringLiteral("physical_memory"), ok(QStringLiteral("34359738368")));
        data.system.values.insert(QStringLiteral("memory"), ok(QStringLiteral("32212254720")));

        data.system.values.insert(QStringLiteral("build"), ok(QStringLiteral("LOCAL_KERNEL_BUILD")));
        data.system.sources.insert(QStringLiteral("os"), QStringLiteral("LOCAL_SOURCE_PATH"));
        data.system.values.insert(QStringLiteral("instruction_sets"), ok(QStringLiteral("0-3\tflags_fixture")));
        data.system.values.insert(QStringLiteral("cache_topology"), ok(QStringLiteral("present")));
        CpuCoreGroup group;
        for (int cpu = 0; cpu < 4; ++cpu)
            group.members.append({cpu, "0", QString::number(cpu % 2), 0, ok("4000000")});
        data.system.cpuGroups.append(group);
        data.system.cpuCaches = {{1, "Data", 32768, {0, 2}}, {1, "Data", 32768, {1, 3}}};
        data.system.cpuPower.scalingDriver = QStringLiteral("test_scaling_driver");

        ExpansionSlot slot;
        slot.designation = QStringLiteral("Slot alice-workstation");
        slot.type = 0xbd; // PCIe Gen 4 x16
        slot.usage = 4;
        slot.address = QStringLiteral("0000:03:00.0");
        slot.currentLinkWidth = ok(QStringLiteral("8"));
        data.system.expansionSlots.records.append(slot);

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

        data.system.dmi.status = ok(QStringLiteral("4"));
        data.system.dmi.version = QStringLiteral("3.7");
        SmbiosRecord sysRec;
        sysRec.type = 1;
        sysRec.handle = 0x0001;
        sysRec.formattedLength = 27;
        sysRec.typeName = QStringLiteral("System Information");
        sysRec.summarySegments = {
            {QStringLiteral("HP"), {}, false},
            {QStringLiteral("HP OmniBook 7"), {}, false},
            {QStringLiteral("Serial %1"), QStringLiteral("5CD60468Z6"), true},
        };
        sysRec.sensitiveValues = {QStringLiteral("5CD60468Z6")};

        SmbiosRecord portRec;
        portRec.type = 8;
        portRec.handle = 0x0008;
        portRec.formattedLength = 9;
        portRec.typeName = QStringLiteral("Port Connector");
        portRec.summarySegments = {
            {QStringLiteral("COM1"), {}, false},
            {QStringLiteral("Serial Port"), {}, false},
            {QStringLiteral("DB-9 (male)"), {}, false},
        };

        const auto oem = parseSmbiosTable(QByteArrayLiteral("\x0b\x05\x0b\x00\x01" "PrivateOEM9988\0\0"));
        const SmbiosRecord oemRec = oem.value(0);

        SmbiosRecord onboardRec;
        onboardRec.type = 41;
        onboardRec.handle = 0x000f;
        onboardRec.formattedLength = 11;
        onboardRec.typeName = QStringLiteral("Onboard Device");
        onboardRec.summarySegments = {
            {QStringLiteral("Onboard IGD"), {}, false},
            {QStringLiteral("Video"), {}, false},
            {QStringLiteral("Enabled"), {}, false},
            {QStringLiteral("PCI 0000:00:02.0"), {}, false},
        };

        data.system.dmi.records = {sysRec, portRec, oemRec, onboardRec};

        data.tree.view = QStringLiteral("Devices by type");
        data.tree.capturedAt = data.capturedAt;
        data.tree.rows = {
            {QStringLiteral("alice-workstation"), 0, true, true, -1, true},
            {QStringLiteral("USB Ethernet [enx001122334455]"), 1, false, false, -1, false},
            {QStringLiteral("Intel Wi-Fi 7 <script>"), 1, false, false, -1, false},
        };

        // 3a. Redacted HTML report.
        ReportExportOptions htmlRedacted {true, true, true, ReportFormat::Html};
        const QByteArray htmlOut = buildReportHtml(data, htmlRedacted);
        const auto bundle = snapshot(htmlOut);
        const auto inventory = bundle.value("inventory").toObject();
        check(inventory.value("overview").toBool() && !bundle.contains("devices")
                  && inventory.value("includeTree").toBool()
                  && inventory.value("metadata").toString().contains("QLinuxDeviceManager 2.0.0")
                  && !bundle.value("system").toObject().value("pages").toArray().isEmpty(),
              "Overview packages the system pages and tree without device responses");
        check(!htmlOut.contains("alice-workstation"), "Redacted HTML hides hostname including slot designation");
        check(htmlOut.contains("8E60") && htmlOut.contains("PCIe Gen 4 x16")
                  && htmlOut.contains("x8 current at address") && htmlOut.contains("0000:03:00.0"),
              "HTML retains board identity, slot type, observed width and PCI address");
        check(htmlOut.contains("\"name\":\"This computer\""),
              "Redacted HTML replaces computer root node with This computer");
        check(!htmlOut.contains("5CD60468Z6"), "Redacted HTML strips DMI laptop serial number everywhere");
        check(htmlOut.contains("Serial [redacted]"), "Redacted HTML marks stripped DMI serial cleanly");
        check(htmlOut.contains("Serial Port") && htmlOut.contains("Port Connector"),
              "Redacted HTML preserves Type 8 Serial Port and does not treat Port as a secret");
        check(!htmlOut.contains("Fedora Secure Boot CA") && htmlOut.contains("2035-01-01"),
              "MOK owner and issuer are private even with vendor names, expiration remains visible");
        check(!htmlOut.contains("Alice Personal Key") && !htmlOut.contains("alice@example.org"),
              "Redacted HTML omits private MOK owner and issuer");
        check(htmlOut.contains("enxXXXXXXXXXXXX"), "Redacted HTML masks USB NIC MAC name");
        check(htmlOut.contains("PCI 0000:00:02.0"), "Redacted HTML preserves PCI BDF");
        check(htmlOut.contains("Usable"), "HTML includes usable RAM");
        check(isPureHexValue(QStringLiteral("0x8086"))
                  && isPureHexValue(QStringLiteral("0X0001"))
                  && isPureHexValue(QStringLiteral("0x100\u20130xffc"))
                  && isPureHexValue(QStringLiteral("00000000FE000000 \u2013 00000000FE00FFFF"))
                  && isPureHexValue(QStringLiteral("3000 \u2013 30FF"))
                  && !isPureHexValue(QStringLiteral("Flags: 0x00040200"))
                  && !isPureHexValue(QStringLiteral("Type 0x06"))
                  && !isPureHexValue(QStringLiteral("2026"))
                  && !isPureHexValue(QStringLiteral("3000\u201330FF"))
                  && !isPureHexValue(QStringLiteral("12345678-9abc-def0-1234-56789abcdef0")),
              "Pure hexadecimal value predicate matches standalone hex and address ranges only");
        check(htmlOut.contains("Intel Wi-Fi 7 \\u003cscript>") && !htmlOut.contains("Intel Wi-Fi 7 <script>"),
              "HTML escapes device labels safely");
        check(htmlOut.contains("<style>") && htmlOut.contains("function startBrowser("),
              "Overview embeds the shared browser assets");
        check(!htmlOut.contains("<link ") && !htmlOut.contains("<script src="), "HTML is self-contained offline");

        // 3b. Unredacted plain text report.
        ReportExportOptions txtFull {true, true, false, ReportFormat::Text};
        const QByteArray txtOut = buildReportText(data, txtFull);
        check(txtOut.contains("\n[Kernel and boot]\n"), "Text preserves system group headings");
        check(txtOut.contains("Slot alice-workstation") && txtOut.contains("PCIe Gen 4 x16")
                  && txtOut.contains("0000:03:00.0"), "Unredacted text preserves expansion slot data");
        check(txtOut.contains("QLinuxDeviceManager 2.0.0"), "Plain text includes application version");
        check(txtOut.contains("alice-workstation") && txtOut.contains("5CD60468Z6")
                  && txtOut.contains("Fedora Secure Boot CA") && txtOut.contains("Alice Personal Key") && txtOut.contains("enx001122334455"),
              "Unredacted text preserves hostname, serial, private MOK, and interface name");

        const auto txtHidden = buildReportText(data, {true, true, true, ReportFormat::Text});
        const auto htmlFull = buildReportHtml(data, {true, true, false, ReportFormat::Html});
        check(!txtHidden.contains("alice-workstation") && !txtHidden.contains("5CD60468Z6")
                  && !txtHidden.contains("Fedora Secure Boot CA") && !txtHidden.contains("Alice Personal Key") && !txtHidden.contains("enx001122334455"),
              "Redacted text removes the same synthetic secrets as HTML");
        check(htmlFull.contains("alice-workstation") && htmlFull.contains("5CD60468Z6")
                  && htmlFull.contains("Alice Personal Key") && htmlFull.contains("enx001122334455"),
              "Unredacted HTML preserves explicitly disclosed private values");
        check(!htmlOut.contains("PrivateOEM9988") && !txtHidden.contains("PrivateOEM9988")
                  && htmlFull.contains("PrivateOEM9988") && txtOut.contains("PrivateOEM9988"),
              "OEM strings without a matching system serial appear only in full reports");
        for (const auto &output : {htmlOut, txtOut, txtHidden, htmlFull}) {
            check(output.contains("Private per core") && !output.contains("0,2; 1,3"),
                  "Standalone cache rows omit the local sharing tooltip and copy override");
            check(output.contains("Fedora Linux 43") && output.contains("flags_fixture")
                      && output.contains("test_scaling_driver"),
                  "Standalone reports consume shared OS, CPU and power fields");
            check(!output.contains("LOCAL_KERNEL_BUILD") && !output.contains("LOCAL_SOURCE_PATH"),
                  "Interactive-only fields and provenance stay out of both exports");
        }

        // 3c. Non-root DMI (PermissionDenied) is omitted cleanly from export.
        data.system.dmi.status = {ReadState::PermissionDenied, {}, 13};
        data.system.dmi.records.clear();
        const QByteArray nonRootHtml = buildReportHtml(data, htmlRedacted);
        const QByteArray nonRootTxt = buildReportText(data, {true, true, true, ReportFormat::Text});
        check(!nonRootHtml.contains("\"title\":\"DMI\"") && !nonRootTxt.contains("=== DMI"),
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

        const QByteArray txtRedacted = buildReportText(treeOnly, {false, true, true, ReportFormat::Text});
        const QByteArray htmlRedacted = buildReportHtml(treeOnly, {false, true, true, ReportFormat::Html});
        check(!txtRedacted.contains("alice-workstation") && txtRedacted.contains("\nThis computer\n"),
              "Tree-only redacted text replaces computer node with This computer and scrubs hostname");
        check(!htmlRedacted.contains("alice-workstation")
                  && htmlRedacted.contains("\"name\":\"This computer\""),
              "Tree-only redacted HTML replaces computer node with This computer and scrubs hostname");

        const QByteArray txtUnredacted = buildReportText(treeOnly, {false, true, false, ReportFormat::Text});
        check(txtUnredacted.contains("alice-workstation"),
              "Tree-only unredacted text preserves hostname");

        ReportExportData cached = treeOnly;
        cached.system.values["hostname"] = ok("atlas.example.org");
        cached.tree.rows[0].label = "This computer";
        cached.tree.rows[1].label = "This computer uses Atlas";
        for (const auto &output : {buildReportText(cached, {false, true, true, ReportFormat::Text}),
                                   buildReportHtml(cached, {false, true, true, ReportFormat::Html})})
            check(output.contains("This computer uses [redacted]") && !output.contains("Atlas"),
                  "Tree-only reports use cached short hostnames and ignore the computer fallback");

        ReportExportData shortHost = treeOnly;
        shortHost.tree.rows = {
            {QStringLiteral("pc"), 0, true, true, -1, true},
            {QStringLiteral("Intel Wi-Fi 7"), 1, false, false, -1, false},
        };
        const QByteArray shortTxt = buildReportText(shortHost, {false, true, true, ReportFormat::Text});
        const QByteArray shortHtml = buildReportHtml(shortHost, {false, true, true, ReportFormat::Html});
        check(shortTxt.contains("\nThis computer\n") && !shortTxt.contains("\npc\n"),
              "Short (<3 char) hostname on computer node is replaced in redacted text");
        check(shortHtml.contains("\"name\":\"This computer\"")
                  && !shortHtml.contains("\"name\":\"pc\""),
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

        const QByteArray txtRedacted = buildReportText(filtered, {false, true, true, ReportFormat::Text});
        const QByteArray htmlRedacted = buildReportHtml(filtered, {false, true, true, ReportFormat::Html});
        check(!txtRedacted.contains("5CD604") && txtRedacted.contains("Filter:   Filtered device tree"),
              "Redacted plain text omits search query and notes filtered device tree");
        check(!htmlRedacted.contains("5CD604") && htmlRedacted.contains("Filtered inventory"),
              "Redacted HTML omits search query and notes filtered device tree");

        const QByteArray txtFull = buildReportText(filtered, {false, true, false, ReportFormat::Text});
        const QByteArray htmlFull = buildReportHtml(filtered, {false, true, false, ReportFormat::Html});
        check(txtFull.contains("Filter:   5CD604"),
              "Unredacted plain text preserves search query");
        check(htmlFull.contains("Search filter: 5CD604"),
              "Unredacted HTML preserves search query");
    }

    // 6. Localized SMBIOS serial segment (non-English format string) still redacts structurally.
    {
        ReportExportData localized;
        localized.capturedAt = QStringLiteral("2026-12-20T04:25:00Z");
        localized.appVersion = QStringLiteral("2.0.0");
        localized.system.dmi.status = ok(QStringLiteral("1"));
        SmbiosRecord board;
        board.type = 2;
        board.handle = 0x0002;
        board.formattedLength = 15;
        board.typeName = QStringLiteral("Baseboard Information");
        board.summarySegments = {
            {QStringLiteral("ASUS"), {}, false},
            {QStringLiteral("Seriennummer %1"), QStringLiteral("A1"), true},
        };
        board.sensitiveValues = {QStringLiteral("A1")};
        localized.system.dmi.records = {board};

        const QByteArray txt = buildReportText(localized, {true, false, true, ReportFormat::Text});
        const QByteArray html = buildReportHtml(localized, {true, false, true, ReportFormat::Html});
        check(txt.contains("Seriennummer [redacted]") && !txt.contains("Seriennummer A1"),
              "Localized short SMBIOS serial redacts structurally in plain text");
        check(html.contains("Seriennummer [redacted]") && !html.contains("Seriennummer A1"),
              "Localized short SMBIOS serial redacts structurally in HTML");
    }

    // 7. Tree serialization, escaping, deduplicated icons, and Icons8 attribution (transferred from tree-export-test).
    {
        ReportExportData treeData;
        treeData.capturedAt = QStringLiteral("2026-10-25T12:00:00Z");
        treeData.tree = {QStringLiteral("Devices <by> connection"), QStringLiteral("<script>search</script>"),
                         treeData.capturedAt, {
            {QStringLiteral("Host & computer"), 0, true, true, -1, true},
            {QStringLiteral("Controller"), 1, true, false, -1, false},
            {QStringLiteral("Disk\nwith\ttabs"), 2, false, false, -1, false},
            {QStringLiteral("<script>alert('x')</script>"), 1, false, false, -1, false},
            {QString::fromUtf8("Камера ♡"), 1, false, false, -1, false},
        }};

        const ReportExportOptions txtOpts {false, true, false, ReportFormat::Text};
        const ReportExportOptions htmlOpts {false, true, false, ReportFormat::Html};

        const QByteArray plain = buildReportText(treeData, txtOpts);
        check(plain.contains("Host & computer\n  Controller\n    Disk with tabs\n"),
              "Plain text uses two spaces per level, normalizes whitespace, and includes collapsed descendants");
        check(plain.contains(QString::fromUtf8("Камера ♡").toUtf8()),
              "Plain text preserves UTF-8 labels");

        auto markup = treeData;
        markup.tree.rows.last().label = "[/CoDe][url]test[/url]";
        const auto md = buildReportText(markup, {false, true, false, ReportFormat::Markdown});
        const auto bb = buildReportText(markup, {false, true, false, ReportFormat::BBCode});
        check(md.startsWith("# ") && md.contains("\n    Host & computer\n      Controller")
              && md.contains("\n      <script>"), "Markdown overview keeps hardware strings in indented code");
        check(bb.startsWith("[b]") && bb.contains("[code]") && !bb.contains("[/CoDe]")
              && bb.contains("[/code]"), "BBCode overview protects code block boundaries");
        const QByteArray html = buildReportHtml(treeData, htmlOpts);
        const auto bundle = snapshot(html);
        const auto inventory = bundle.value("inventory").toObject();
        const auto rows = inventory.value("rows").toArray();
        check(!bundle.contains("system") && !bundle.contains("devices") && rows.size() == 5
                  && rows.at(0).toObject().value("kind").toString() == "computer"
                  && !rows.at(1).toObject().value("open").toBool()
                  && !rows.at(2).toObject().contains("id"),
              "Tree-only overview preserves branches without dead property links");
        check(!html.contains("<script>alert") && !html.contains("<script>search")
                  && html.contains("\\u003cscript>") && html.contains("Devices \\u003cby> connection"),
              "HTML safely embeds labels, view names, and search text");
        check(html.contains("id=\"expand\"") && html.contains("id=\"collapse\"")
                  && !html.contains("<script src=") && !html.contains("<link "),
              "HTML supplies offline expansion controls without external assets");

        check(!buildReportText({}, txtOpts).isEmpty() && buildReportHtml({}, htmlOpts).contains("</html>"),
              "Empty trees serialize safely");

        // A tiny PNG fixture needs no graphical application or live icon theme.
        const QByteArray png = QByteArray::fromBase64(
            "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+a9WQAAAAASUVORK5CYII=");
        treeData.tree.icons = {png};
        treeData.tree.rows[0].icon = 0;
        treeData.tree.rows[1].icon = 0;
        treeData.tree.rows[2].icon = 0;
        treeData.tree.rows[3].icon = 999; // Invalid/missing icons must not remove or break labels.
        treeData.tree.rows[4].icon = -2;

        const QByteArray decorated = buildReportHtml(treeData, htmlOpts);
        const auto icons = snapshot(decorated).value("inventory").toObject();
        check(icons.value("icons").toArray().size() == 1 && decorated.count(png.toBase64()) == 1
                  && decorated.count("\"icon\":0") == 3,
              "Repeated row icons reuse one embedded PNG definition without external files");
        check(!decorated.contains("\"icon\":999") && !decorated.contains("\"icon\":-2")
                  && decorated.contains("\\u003cscript>alert")
                  && decorated.contains(QString::fromUtf8("Камера ♡").toUtf8()),
              "Missing icons preserve escaped labels and Unicode text");
        check(buildReportText(treeData, txtOpts) == plain,
              "Embedded icons do not change plain-text export");
        check(!icons.contains("credit"),
              "Other themes do not receive Icons8 attribution");

        treeData.tree.icons8 = true;
        const QByteArray credited = buildReportHtml(treeData, htmlOpts);
        const auto credit = snapshot(credited).value("inventory").toObject().value("credit").toString();
        check(credit.contains("Copyright Icons8.") && credit.contains("excluded from GPLv3")
                  && credit.contains("independent extraction, redistribution or reuse requires a license from Icons8."),
              "Icons8 exports carry the full application notice in the shared footer");
        check(buildReportText(treeData, txtOpts) == plain,
              "Copyright attribution is confined to HTML export");
    }

    return failures ? 1 : 0;
}
