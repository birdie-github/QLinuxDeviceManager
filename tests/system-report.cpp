#include "reports/disclosure.h"
#include "reports/valueformat.h"
#include "reports/system/memoryformat.h"
#include "reports/system/pages.h"
#include "reports/system/platformformat.h"
#include "reports/system/processorformat.h"
#include <QCoreApplication>
#include <QLocale>
#include <cstdio>
#include <cerrno>

int main(int argc, char **argv)
{
    using namespace DeviceReport::System;
    QCoreApplication app(argc, argv);
    QLocale::setDefault(QLocale::c());
    int failures = 0;
    const auto check = [&](bool ok, const char *message) {
        if (!ok) { std::fprintf(stderr, "%s\n", message); ++failures; }
    };
    check(formatMemorySize(0) == "0 B" && formatMemorySize(1536) == "1.5 KiB"
          && formatMemorySize(16ULL << 30) == "16 GiB" && formatMemorySize(1ULL << 40) == "1 TiB"
          && formatMemorySize((1ULL << 20) - 1) == "1 MiB",
          "IEC sizes trim insignificant zeros and promote rounded unit boundaries");
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    check(formatMemorySize(1536) == "1,5 KiB", "IEC sizes use the locale decimal separator");
    QLocale::setDefault(QLocale::c());
    {
        using Document = DeviceReport::Document;
        Document doc;
        doc.notice = "Notice";
        doc.copyFooter = "End";
        doc.group("Section")->field("Label", "Value");
        check(doc.text() == "Notice\n\nSection\nLabel: Value\nEnd", "Report retains section spacing");
        doc.copyPreamble = {"Intro"};
        doc.emptyText = "Unavailable";
        for (auto mode : {Document::Mode::Selector, Document::Mode::Summary}) {
            doc.mode = mode;
            check(doc.text() == "Intro\n\nUnavailable\n\nEnd", "Empty picker retains clipboard context");
            doc.entries.resize(1);
            doc.entries.first().copyText = "Entry";
            check(doc.text() == "Intro\n\nEntry\n\nEnd", "Picker copies entries between preamble and footer");
            doc.entries.clear();
        }
        doc.mode = Document::Mode::Rows;
        doc.rows.resize(2);
        doc.rows.first().cells = {"A", "B"};
        doc.rows.last().copyText = "Custom";
        check(doc.text() == "Intro\n\nA\tB\n\nCustom\n\nEnd", "Rows fall back to tab-separated cells");
        doc.mode = Document::Mode::Values;
        doc.values.resize(1);
        doc.values.first().advanced = true;
        doc.values.first().text = "Advanced";
        check(doc.text() == "Intro\n\nEnd" && doc.text(true) == "Intro\n\nAdvanced\n\nEnd",
              "Values respect advanced visibility without losing clipboard context");
    }
    const auto available = [](const QString &text) { return Attribute{ReadState::Available, text, 0}; };
    {
        SystemProperties cpu;
        cpu.values["cpu"] = available("Synthetic CPU");
        cpu.sources["cpu"] = "/proc/cpuinfo";
        cpu.values["instruction_sets"] = available("local_feature_flag");
        const auto page = processor(cpu);
        for (bool redact : {false, true}) {
            const auto text = ReportInternal::disclosed(page, redact).text();
            check(text.contains("Synthetic CPU") && !text.contains("/proc/cpuinfo")
                  && !text.contains("local_feature_flag"),
                  "Publish CPU model without its source or raw feature flags");
        }
    }
    SystemProperties snapshot;
    check(systemMemoryValue("PRESENT", {}) == "Unknown (no explicit presence flag)",
          "Missing firmware presence does not imply an empty slot");
    check(systemMemoryValue("SIZE", {ReadState::PermissionDenied, {}, EACCES}) == "Permission denied",
          "Permission failure is not reported as zero capacity");
    snapshot.values["physical_memory"] = available("8589934592");
    snapshot.values["memory"] = available("17179869184");
    check(!systemRamSummaryValue(snapshot, "memory").contains("reserved"),
          "Inconsistent firmware capacity must not yield negative reserved memory");
    snapshot.values["online"] = available("4");
    check(systemProcessorValue(snapshot, "logical", available("8")) == "8 present; 4 online",
          "Offline CPUs remain distinguished from online CPUs");
    check(systemOsValue(snapshot, "gpu_rebar", {}).contains("Unavailable"),
          "Unavailable ReBAR metadata must not become a disabled verdict");
    check(systemOsValue(snapshot, "virtualization", {}).startsWith("Unknown"),
          "Missing hypervisor identity must not prove bare metal");
    snapshot.mok.status = available("present");
    MokCertificate certificate;
    certificate.subject = "CN=Fixture";
    certificate.issuer = certificate.subject;
    certificate.subjectDisplay = "Fixture";
    certificate.expires = "2030-01-02T03:04:05Z";
    const auto cert = systemCertificateReport(certificate, 1, 1);
    check(cert.title == "MOK Certificate" && cert.fields[1].second == "Same as owner"
          && cert.fields[2].second.endsWith(" UTC"), "Certificate presentation preserves identity and UTC scope");
    // SMT fixture: two cores, each with two logical CPUs and a private cache.
    QVector<CpuTopologyRecord> members;
    for (int cpu = 0; cpu < 4; ++cpu)
        members.append({cpu, "0", QString::number(cpu % 2), 0, available("5125000")});
    snapshot.cpuGroups.append({members});
    snapshot.cpuCaches = {{1, "Data", 32768, {0, 2}}, {1, "Data", 32768, {1, 3}}};
    snapshot.values["cache_topology"] = available("present");
    const auto cache = systemProcessorTable(snapshot, "cache_topology").table.rows.value(0);
    const QString sharing = cache.info.value(2).hint;
    check(cache.cells.value(2) == "Private per core" && sharing.contains("0,2") && sharing.contains("1,3"),
          "Compact SMT topology retains explicit domains in the tooltip");
    auto full = cache.cells;
    if (full.size() > 2) full[2] = sharing;
    check(!cache.copyText.isEmpty() && cache.copyText == full.join('\t')
          && processor(snapshot).text().contains(cache.copyText),
          "The processor document copies the detailed cache row");
    snapshot.cpuCaches[0].cpus = {0, 4};
    const auto unknown = systemProcessorTable(snapshot, "cache_topology").table.rows.value(0);
    check(unknown.cells.value(2).contains("0,4") && unknown.cells.value(2) == unknown.info.value(2).hint,
          "Unknown sharing IDs keep explicit domains in the displayed row");
    snapshot.cpuCaches[0].cpus = {0, 2};

    CpuFrequencyGroup freqGroup;
    freqGroup.kind = 1;
    freqGroup.cpus = {0, 1, 2, 3};
    freqGroup.minKhz = 400000;
    freqGroup.baseMinKhz = 1900000;
    freqGroup.baseMaxKhz = 1900000;
    freqGroup.maxMinKhz = 4700000;
    snapshot.values["core_groups"] = available("present");
    freqGroup.maxMaxKhz = 5125000;
    const auto core = systemProcessorTable(snapshot, "core_groups").table.rows.value(0);
    check(core.cells.value(2) == "5.125 GHz" && systemFrequencyGroupRange(freqGroup).contains("5.125 GHz"),
          "Core groups and clock ranges agree on fractional GHz");
    freqGroup.maxMaxKhz = 4800000;
    freqGroup.maxTiers = {{4800000, {2}}, {4700000, {0, 1, 3}}};
    const QString range = systemFrequencyGroupRange(freqGroup);
    const QString details = systemFrequencyGroupRangeDetails(freqGroup);
    check(range.contains("0.4") && range.contains("4.8 GHz") && range.contains("per-CPU max: 4.7")
          && range.contains("Base 1.9 GHz"),
          "Heterogeneous per-CPU max clocks stay summarized inside one core group");
    check(details.contains("4.8 GHz — CPU 2 (fastest)") && details.contains("4.7 GHz — CPUs 0-1,3"),
          "Frequency tooltip ranks fastest CPU tier first with aligned frequency prefix");

    freqGroup.maxMinKhz = 3300000;
    freqGroup.maxMaxKhz = 3300000;
    freqGroup.maxTiers = {{3300000, {12, 13, 14, 15}}};
    freqGroup.cpus = {12, 13, 14, 15};
    freqGroup.policyDiffers = true;
    freqGroup.policyMinKhz = 400000;
    freqGroup.policyMaxKhz = 3300000;
    freqGroup.policyOverrides = {{400000, 400000, {14}}};
    check(systemFrequencyGroupRange(freqGroup).contains("Policy limited on CPU 14")
          && systemFrequencyGroupRangeDetails(freqGroup).contains("0.4–0.4 GHz — CPU 14"),
          "Per-CPU scaling policy overrides stay inside their core group with tooltip details");

    snapshot.values["manufacturer"] = available("LENOVO");
    snapshot.values["model"] = available("21KC0001US");
    snapshot.values["product_version"] = available("ThinkPad X1 Carbon Gen 12");
    snapshot.values["chassis_type"] = available("10");
    snapshot.values["board_vendor"] = available("LENOVO");
    snapshot.values["board_model"] = available("21KC0001US");
    snapshot.values["board_version"] = available("Default string");
    snapshot.values["firmware_vendor"] = available("LENOVO");
    snapshot.values["firmware"] = available("N3YET74W");
    snapshot.values["firmware_release"] = available("1.39");
    snapshot.values["firmware_date"] = available("11/18/2025");
    snapshot.values["boot"] = available("uefi");
    snapshot.values["efi_bits"] = available("64");
    snapshot.values["ec_firmware_release"] = available("1.15");
    snapshot.values["firmware_rom_bytes"] = available(QString::number(32ULL * 1024 * 1024));
    snapshot.values["secure_boot"] = available("enabled");
    snapshot.values["kernel"] = available("Linux 6.14.2");
    snapshot.values["architecture"] = available("x86_64");
    snapshot.platform.iommuProbed = true;
    snapshot.platform.iommuUnits = {"dmar0", "dmar1"};
    snapshot.platform.iommuGroupCount = 24;
    snapshot.platform.powerStates = {"freeze", "mem", "disk"};
    snapshot.platform.activeMemSleep = "s2idle";
    snapshot.platform.availableMemSleep = {"s2idle", "deep"};
    snapshot.platform.activeDiskMode = "platform";
    snapshot.platform.lockdown = "integrity";

    check(systemSystemSummary(snapshot) == "LENOVO · 21KC0001US · ThinkPad X1 Carbon Gen 12",
          "System summary combines vendor, model and non-placeholder version");
    check(systemChassisSummary(snapshot) == "Notebook", "Chassis summary decodes SMBIOS type");
    {
        auto sample = snapshot;
        sample.values["chassis_type"] = available("138");
        sample.values["product_version"] = available(" Not Available ");
        sample.values["board_vendor"] = available("System Manufacturer");
        check(systemChassisSummary(sample) == "Notebook"
                  && systemSystemSummary(sample) == "LENOVO · 21KC0001US"
                  && systemBoardSummary(sample) == "21KC0001US",
              "Summary ignores the lock bit and suppresses firmware placeholders");
    }
    check(systemBoardSummary(snapshot) == "LENOVO · 21KC0001US",
          "Board summary omits OEM placeholder revision strings");
    check(systemFirmwareSummary(snapshot) == "LENOVO · N3YET74W (1.39) · 11/18/2025",
          "Firmware summary combines vendor, version, release and date");
    check(systemFirmwarePlatformSummary(snapshot) == "64-bit UEFI · EC firmware 1.15 · 32 MiB flash ROM",
          "Firmware platform combines UEFI bitness, EC firmware and ROM size");
    check(systemIommuSummary(snapshot) == "Active · 2 units · 24 groups",
          "IOMMU summary reports active units and group count");
    check(systemSleepStatesSummary(snapshot) == "Suspend: s2idle (Modern Standby) · Hibernate: disk",
          "Sleep states summary reports active suspend mode and hibernation");
    check(systemKernelSummary(snapshot) == "Linux 6.14.2 · x86_64",
          "Kernel summary combines version and architecture");
    check(systemBootTrustSummary(snapshot) == "UEFI (64-bit) · Secure Boot: Enabled · Lockdown: integrity",
          "Boot and trust summary combines UEFI bitness, Secure Boot and lockdown");

    // RAM summary and single-table device layout (LPDDR5 laptop style without PRESENT or PART_NUMBER).
    QHash<QString, QString> ramProps {
        {"MEMORY_ARRAY_NUM_DEVICES", "2"},
        {"MEMORY_ARRAY_MAX_CAPACITY", "34359738368"},
        {"MEMORY_ARRAY_ERROR_CORRECTION", "None"},
        {"MEMORY_ARRAY_LOCATION", "System Board Or Motherboard"},
        {"MEMORY_DEVICE_0_SIZE", "17179869184"},
        {"MEMORY_DEVICE_0_LOCATOR", "Bottom - on board"},
        {"MEMORY_DEVICE_0_BANK_LOCATOR", "BANK 0"},
        {"MEMORY_DEVICE_0_TYPE", "LPDDR5"},
        {"MEMORY_DEVICE_0_FORM_FACTOR", "Row Of Chips"},
        {"MEMORY_DEVICE_0_TYPE_DETAIL", "Synchronous"},
        {"MEMORY_DEVICE_0_SPEED_MTS", "8533"},
        {"MEMORY_DEVICE_0_CONFIGURED_SPEED_MTS", "8533"},
        {"MEMORY_DEVICE_0_DATA_WIDTH", "32"},
        {"MEMORY_DEVICE_0_TOTAL_WIDTH", "32"},
        {"MEMORY_DEVICE_0_RANK", "2"},
        {"MEMORY_DEVICE_0_CONFIGURED_VOLTAGE", "500"},
        {"MEMORY_DEVICE_0_MANUFACTURER", "Samsung"},
        {"MEMORY_DEVICE_1_SIZE", "17179869184"},
        {"MEMORY_DEVICE_1_LOCATOR", "Bottom - on board"},
        {"MEMORY_DEVICE_1_BANK_LOCATOR", "BANK 1"},
        {"MEMORY_DEVICE_1_TYPE", "LPDDR5"},
        {"MEMORY_DEVICE_1_FORM_FACTOR", "Row Of Chips"},
        {"MEMORY_DEVICE_1_TYPE_DETAIL", "Synchronous"},
        {"MEMORY_DEVICE_1_SPEED_MTS", "8533"},
        {"MEMORY_DEVICE_1_CONFIGURED_SPEED_MTS", "8533"},
        {"MEMORY_DEVICE_1_DATA_WIDTH", "32"},
        {"MEMORY_DEVICE_1_TOTAL_WIDTH", "40"},
        {"MEMORY_DEVICE_1_RANK", "2"},
        {"MEMORY_DEVICE_1_CONFIGURED_VOLTAGE", "500"},
        {"MEMORY_DEVICE_1_MANUFACTURER", "Samsung"}
    };
    snapshot.values["physical_memory"] = available("34359738368");
    snapshot.memoryDevices = parseMemoryDevices(ramProps);
    snapshot.memoryDevices.edac.probed = true;
    snapshot.memoryDevices.edac.controllerCount = 1;
    snapshot.memoryDevices.edac.edacModes = {"SECDED"};

    check(systemRamInstalledSummary(snapshot) == "32 GiB · 2 of 2 records populated",
          "Installed RAM counts populated records even without explicit PRESENT flag");
    check(systemRamTypeSummary(snapshot) == "LPDDR5 · Row Of Chips · Synchronous",
          "Uniform RAM type and form factor are lifted into Memory summary");
    check(systemRamConfiguredSummary(snapshot) == "8533 MT/s · 0.50 V",
          "Configured RAM speed and voltage summarize cleanly");
    check(systemRamArraySummary(snapshot) == "Up to 32 GiB max · System Board Or Motherboard",
          "Array summary formats max capacity and location");
    check(systemRamEccSummary(snapshot) == "None (firmware) · Kernel EDAC active: SECDED, 1 controller",
          "ECC summary combines firmware declaration and active kernel EDAC");
    const auto ramTable = systemMemoryDeviceTable(snapshot).table;
    check(ramTable.headers == QStringList({"Location", "Capacity", "Rated", "Width / Rank", "Module"})
          && ramTable.rows.size() == 2
          && ramTable.rows[0].cells[0] == "Bottom - on board (BANK 0)"
          && ramTable.rows[0].cells[1] == "16 GiB"
          && ramTable.rows[0].cells[2] == "8533 MT/s"
          && ramTable.rows[0].cells[3] == "32-bit · 2R"
          && ramTable.rows[0].cells[4] == "Samsung"
          && ramTable.rows[1].cells[3] == "32/40-bit (ECC) · 2R",
          "Memory devices table formats compact per-device columns and ECC bus width");
    const auto gui = build(SystemPage::Ram, snapshot);
    const auto terminal = build(SystemPage::Ram, snapshot, MemoryLayout::Records);
    const auto published = ReportInternal::disclosed(gui).text();
    check(published.contains("Samsung") && published.contains("16 GiB")
          && ReportInternal::disclosed(gui, false).text().contains("Samsung")
          && !ReportInternal::disclosed(terminal).text().contains("Samsung"),
          "RAM publication preserves the dynamic module column and excludes local records");
    check(!gui.sections.empty() && gui.sections.back().records.isEmpty()
          && gui.text().contains(ramTable.headers.join('\t'))
          && ramTable.rows.value(0).hint.contains("MEMORY_DEVICE_0_")
          && !gui.text().contains("MEMORY_DEVICE_0_"),
          "RAM table keeps row provenance out of clipboard text");
    check(!terminal.sections.empty() && terminal.sections.back().records.size() == 2
          && terminal.sections.back().records[0].id == "0"
          && terminal.sections.back().records[1].id == "1"
          && terminal.text().contains("BANK 1"),
          "Terminal RAM records retain firmware order and individual values");
    return failures ? 1 : 0;
}
