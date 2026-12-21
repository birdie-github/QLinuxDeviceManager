#pragma once
#include "reports/document.h"
#include "systemreport.h"
#include <QCoreApplication>

namespace DeviceReport::System {
inline QString tr(const char *text)
{
    return QCoreApplication::translate("SystemDialog", text);
}

inline QString combineSources(const QStringList &sources)
{
    QStringList nonEmpty;
    for (const auto &source : sources)
        if (!source.trimmed().isEmpty() && !nonEmpty.contains(source)) nonEmpty.append(source);
    return nonEmpty.join('\n');
}

Document operatingSystem(const SystemProperties &snapshot);
// Only these summary groups are shared with export. Security and certificate
// data have separate disclosure rules.
Document boardSummary(const SystemProperties &snapshot, bool collected);
struct SlotText {
    QString name, type, length, usage, width, address;
};
SlotText expansionSlotText(const ExpansionSlot &slot);
Document motherboard(const SystemProperties &snapshot);
Document processor(const SystemProperties &snapshot);
Document powerClocks(const SystemProperties &snapshot);
enum class MemoryLayout { Table, Records };
Document ram(const SystemProperties &snapshot, MemoryLayout layout = MemoryLayout::Table);
Document dmi(const SystemProperties &snapshot);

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
