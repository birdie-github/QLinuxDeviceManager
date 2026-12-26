#include "pages.h"
#include "processorformat.h"
#include "reports/valueformat.h"
#include <algorithm>

namespace DeviceReport::System {
Table vulnerabilitySummary(const SystemProperties &snapshot)
{
    Table table({SystemText::tr("Vulnerability"), SystemText::tr("Status")});
    table.reportTitle = SystemText::tr("CPU vulnerabilities");
    for (const auto &entry : snapshot.cpuVulnerabilities.entries)
        table.rows.append(Row{{systemVulnerabilityName(entry.id), entry.status}, {}, {}});
    return table;
}

Document processor(const SystemProperties &snapshot)
{
    Document doc;
    const bool collected = !snapshot.values.isEmpty();

    // Identification
    auto *id = doc.reportGroup(SystemText::tr("Identification"));
    if (!collected) {
        id->field(SystemText::tr("Model"), SystemText::tr("Not collected"));
    } else {
        const Attribute model = snapshot.values.value("cpu");
        id->reportField(SystemText::tr("Model"), systemProcessorValue(snapshot, QStringLiteral("cpu"), model),
                        snapshot.sources.value("cpu"));

        const QString idSource = combineSources({
            snapshot.sources.value("cpu_vendor"), snapshot.sources.value("cpu_family"),
            snapshot.sources.value("cpu_model_id"), snapshot.sources.value("cpu_stepping"),
            snapshot.sources.value("cpu_microcode")
        });
        id->reportField(SystemText::tr("Identification"), systemProcessorIdentitySummary(snapshot), idSource);

        const QString socketText = systemProcessorSocketSummary(snapshot);
        if (!socketText.isEmpty()) {
            QString socketSource = snapshot.cpuSockets.source;
            if (snapshot.cpuSockets.status.state == ReadState::PermissionDenied)
                socketSource = combineSources({socketSource, administrativeReadHint(snapshot.cpuSockets.status)});
            id->reportField(SystemText::tr("Socket"), socketText, socketSource);
        }

        const QString topoSource = combineSources({
            snapshot.sources.value("cores"),
            snapshot.sources.value("smt"),
            SystemText::tr("Present and online counts are combined when equal; otherwise both are shown.")
        });
        id->reportField(SystemText::tr("Topology"), systemProcessorTopologySummary(snapshot), topoSource);

        const QString addrText = systemProcessorAddressingSummary(snapshot);
        if (!addrText.isEmpty()) {
            id->reportField(SystemText::tr("Addressing"), addrText,
                     combineSources({snapshot.sources.value("cpu_address_sizes"),
                                     snapshot.sources.value("cpu_clflush")}));
        }

        const Attribute features = snapshot.values.value("instruction_sets");
        const QString featuresText = systemProcessorValue(snapshot, QStringLiteral("instruction_sets"), features);
        auto &field = id->field(SystemText::tr("Features"), featuresText, combineSources({
            snapshot.sources.value("instruction_sets"),
            SystemText::tr("Kernel-exposed instruction-set and CPU-feature flags from /proc/cpuinfo.")
        }));
        field.action.id = ActionId::CopyValue;
        field.action.fallback = SystemText::tr("Run `cat /proc/cpuinfo` to find out");
        field.action.caption = SystemText::tr("Copy");
        field.action.accessibleName = SystemText::tr("Copy instruction sets and CPU features");
        field.action.enabled = features.state == ReadState::Available && !features.value.isEmpty();
        if (field.action.enabled) field.disclosure = Disclosure::Include;
        field.action.hint = features.state == ReadState::Available
            ? SystemText::tr("Copy kernel-reported instruction sets and CPU features to the clipboard.")
            : propertyReadValue(features);
    }

    const auto addProcessorTable = [&](const QString &key, const QString &title, const QString &extraNote) {
        auto *section = doc.group(title);
        const auto hint = combineSources({snapshot.sources.value(key), extraNote});
        if (!collected) {
            section->field({}, SystemText::tr("Not collected"));
            return;
        }
        auto result = systemProcessorTable(snapshot, key);
        auto &table = result.table;
        if (table.rows.isEmpty()) {
            section->field({}, result.status, hint);
            return;
        }
        table.hint = hint;
        table.reportTitle = title;
        section->table(std::move(table));
    };

    addProcessorTable(QStringLiteral("core_groups"), SystemText::tr("Core groups (online CPUs)"),
                      SystemText::tr("Maximum frequencies are kernel-reported limits, not live clocks. Core and thread counts include online CPUs only."));
    addProcessorTable(QStringLiteral("cache_topology"), SystemText::tr("Cache hierarchy (online CPUs)"), {});

    // NUMA topology (only shown on multi-node systems)
    const QString numaText = systemNumaSummary(snapshot);
    if (!numaText.isEmpty()) {
        auto *numa = doc.reportGroup(SystemText::tr("NUMA topology"));
        numa->reportField(SystemText::tr("Nodes"), numaText, snapshot.sources.value("numa"));
    }

    // Hardware vulnerability mitigations (compact: Vulnerable & Mitigated in table, Not affected on one line)
    if (collected && !snapshot.cpuVulnerabilities.entries.isEmpty()) {
        int vulnCount = 0, mitigatedCount = 0, notAffectedCount = 0;
        QVector<const CpuVulnerability *> active;
        QStringList notAffected;
        for (const CpuVulnerability &entry : snapshot.cpuVulnerabilities.entries) {
            switch (entry.state) {
            case CpuVulnerability::State::Vulnerable:
                ++vulnCount;
                active.append(&entry);
                break;
            case CpuVulnerability::State::Mitigated:
                ++mitigatedCount;
                active.append(&entry);
                break;
            case CpuVulnerability::State::NotAffected:
                ++notAffectedCount;
                notAffected.append(systemVulnerabilityName(entry.id));
                break;
            case CpuVulnerability::State::Unknown:
                active.append(&entry);
                break;
            }
        }
        std::stable_sort(active.begin(), active.end(), [](const CpuVulnerability *a, const CpuVulnerability *b) {
            const auto rank = [](CpuVulnerability::State s) {
                return s == CpuVulnerability::State::Vulnerable ? 0
                    : s == CpuVulnerability::State::Unknown ? 1 : 2;
            };
            return rank(a->state) < rank(b->state);
        });

        auto *mit = doc.reportGroup(SystemText::tr("Hardware vulnerability mitigations"));
        const QString summary = SystemText::tr("%1 mitigated · %2 not affected · %3 vulnerable")
            .arg(mitigatedCount).arg(notAffectedCount).arg(vulnCount);
        mit->field(SystemText::tr("Status"), summary, snapshot.cpuVulnerabilities.source);

        if (!active.isEmpty()) {
            Table table({SystemText::tr("Vulnerability"), SystemText::tr("Kernel status")});
            table.hint = snapshot.cpuVulnerabilities.source;
            for (const auto *entry : active)
                table.rows.append(Row{{systemVulnerabilityName(entry->id), entry->status}, {}, {}});
            mit->table(std::move(table));
        }

        if (!notAffected.isEmpty()) {
            mit->field(SystemText::tr("Not affected"), notAffected.join(QStringLiteral(", ")),
                     snapshot.cpuVulnerabilities.source);
        }
    }
    return doc;
}
}
