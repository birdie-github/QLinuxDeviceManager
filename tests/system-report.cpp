#include "systemreport.h"
#include <QCoreApplication>
#include <QLocale>
#include <cstdio>
#include <cerrno>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QLocale::setDefault(QLocale::c());
    int failures = 0;
    const auto check = [&](bool ok, const char *message) {
        if (!ok) { std::fprintf(stderr, "%s\n", message); ++failures; }
    };
    const auto available = [](const QString &text) { return Attribute{ReadState::Available, text, 0}; };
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
        members.append({cpu, "0", QString::number(cpu % 2), 0, available("4000000")});
    snapshot.cpuGroups.append({members});
    snapshot.cpuCaches = {{1, "Data", 32768, {0, 2}}, {1, "Data", 32768, {1, 3}}};
    snapshot.values["cache_topology"] = available("present");
    const auto compact = systemProcessorTable(snapshot, "cache_topology", true);
    const auto detailed = systemProcessorTable(snapshot, "cache_topology");
    const QString sharing = detailed.rows.value(0).value(2);
    check(compact.rows.value(0).value(2) == "Private per core" && sharing.contains("0,2") && sharing.contains("1,3"),
          "Compact SMT topology retains explicit domains in detailed output");

    CpuFrequencyGroup freqGroup;
    freqGroup.kind = 1;
    freqGroup.cpus = {0, 1, 2, 3};
    freqGroup.minKhz = 400000;
    freqGroup.baseMinKhz = 1900000;
    freqGroup.baseMaxKhz = 1900000;
    freqGroup.maxMinKhz = 4700000;
    freqGroup.maxMaxKhz = 4800000;
    freqGroup.maxTiers = {{4800000, {2}}, {4700000, {0, 1, 3}}};
    const QString range = systemFrequencyGroupRange(freqGroup);
    const QString details = systemFrequencyGroupRangeDetails(freqGroup);
    check(range.contains("0.40") && range.contains("4.80 GHz") && range.contains("per-CPU max: 4.70")
          && range.contains("Base 1.90 GHz"),
          "Heterogeneous per-CPU max clocks stay summarized inside one core group");
    check(details.contains("4.80 GHz — CPU 2 (fastest)") && details.contains("4.70 GHz — CPUs 0-1,3"),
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
          && systemFrequencyGroupRangeDetails(freqGroup).contains("0.40–0.40 GHz — CPU 14"),
          "Per-CPU scaling policy overrides stay inside their core group with tooltip details");
    return failures ? 1 : 0;
}
