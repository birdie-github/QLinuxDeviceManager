#pragma once
#include "pages.h"

namespace DeviceReport::System {
enum class EmptyPage { Keep, Omit };

// Explicit publication order. Consume one document at a time, including the
// potentially large DMI table. The receiver still enforces field disclosure.
template<class Consumer>
void forEachStandalonePage(const SystemProperties &sys, bool redact,
                           bool (&publicCertificate)(const MokCertificate &), Consumer consume,
                           MemoryLayout memoryLayout = MemoryLayout::Table)
{
    const auto titles = systemPageTitles();
    const auto title = [&](SystemPage page) { return titles.at(static_cast<int>(page)); };

    consume(QStringLiteral("sec-os"), title(SystemPage::OperatingSystem), operatingSystem(sys), EmptyPage::Keep);
    {
        auto board = motherboard(sys);
        board.group({})->table(certificateSummary(sys.mok, redact ? &publicCertificate : nullptr));
        consume(QStringLiteral("sec-motherboard"), title(SystemPage::Motherboard), board, EmptyPage::Keep);
    }
    {
        auto cpu = processor(sys);
        cpu.group({})->table(vulnerabilitySummary(sys));
        consume(QStringLiteral("sec-processor"), title(SystemPage::Processor), cpu, EmptyPage::Keep);
    }
    consume(QStringLiteral("sec-power"), title(SystemPage::PowerAndClocks), powerClocks(sys), EmptyPage::Omit);
    consume(QStringLiteral("sec-ram"), title(SystemPage::Ram), ram(sys, memoryLayout), EmptyPage::Keep);
    if (sys.dmi.status.state == ReadState::Available && !sys.dmi.records.isEmpty()) {
        const auto heading = sys.dmi.version.isEmpty() ? title(SystemPage::Dmi)
            : QCoreApplication::translate("ExportDialog", "DMI (SMBIOS %1)").arg(sys.dmi.version);
        consume(QStringLiteral("sec-dmi"), heading, dmi(sys, redact), EmptyPage::Keep);
    }
}
}
