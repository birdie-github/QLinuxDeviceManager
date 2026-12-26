#pragma once
#include "reports/document.h"
#include "pagetitles.h"
#include "collectors/system/systemproperties.h"
#include <QCoreApplication>

namespace DeviceReport::System {
struct SystemText { Q_DECLARE_TR_FUNCTIONS(SystemDialog) };

Document operatingSystem(const SystemProperties &snapshot);
Document motherboard(const SystemProperties &snapshot);
Document processor(const SystemProperties &snapshot);
Document powerClocks(const SystemProperties &snapshot);
enum class MemoryLayout { Table, Records };
Document ram(const SystemProperties &snapshot, MemoryLayout layout = MemoryLayout::Table);
QString formatSmbiosSummary(const SmbiosRecord &record, bool redact = false);
Document dmi(const SystemProperties &snapshot, bool redact = false);

// Standalone reports retain every vulnerability and summarize certificates.
// The caller controls which certificate identities can be disclosed.
using CertificateFilter = bool (*)(const MokCertificate &);
Table certificateSummary(const MokCertificates &certificates, CertificateFilter visible);
Table vulnerabilitySummary(const SystemProperties &snapshot);

// The order comes from the shared SystemPage enumeration and systemPageTitles().
inline Document build(SystemPage page, const SystemProperties &snapshot,
                      MemoryLayout memory = MemoryLayout::Table)
{
    switch (page) {
    case SystemPage::OperatingSystem: return operatingSystem(snapshot);
    case SystemPage::Motherboard: return motherboard(snapshot);
    case SystemPage::Processor: return processor(snapshot);
    case SystemPage::PowerAndClocks: return powerClocks(snapshot);
    case SystemPage::Ram: return ram(snapshot, memory);
    case SystemPage::Dmi: return dmi(snapshot);
    }
    return {};
}
}
