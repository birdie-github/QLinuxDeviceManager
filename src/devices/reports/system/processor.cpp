#include "pages.h"
#include "core/commonproperties.h"
#include <algorithm>

namespace DeviceReport::System {
Table vulnerabilitySummary(const SystemProperties &snapshot)
{
    Table table({tr("Vulnerability"), tr("Status")});
    table.reportTitle = tr("CPU vulnerabilities");
    for (const auto &entry : snapshot.cpuVulnerabilities.entries)
        table.rows.append(Row{{systemVulnerabilityName(entry.id), entry.status}, {}, {}});
    return table;
}

Document processor(const SystemProperties &snapshot)
{
    Document doc;
    const bool collected = !snapshot.values.isEmpty();

    // Identification
    auto *id = doc.group(tr("Identification"));
    if (!collected) {
        id->field(tr("Model"), tr("Not collected"));
    } else {
        const Attribute model = snapshot.values.value("cpu");
        id->field(tr("Model"), systemProcessorValue(snapshot, QStringLiteral("cpu"), model),
                 snapshot.sources.value("cpu"));

        const QString idSource = combineSources({
            snapshot.sources.value("cpu_vendor"), snapshot.sources.value("cpu_family"),
            snapshot.sources.value("cpu_model_id"), snapshot.sources.value("cpu_stepping"),
            snapshot.sources.value("cpu_microcode")
        });
        id->reportField(tr("Identification"), systemProcessorIdentitySummary(snapshot), idSource);

        const QString socketText = systemProcessorSocketSummary(snapshot);
        if (!socketText.isEmpty()) {
            QString socketSource = snapshot.cpuSockets.source;
            if (snapshot.cpuSockets.status.state == ReadState::PermissionDenied)
                socketSource = combineSources({socketSource, administrativeReadHint(snapshot.cpuSockets.status)});
            id->reportField(tr("Socket"), socketText, socketSource);
        }

        const QString topoSource = combineSources({
            snapshot.sources.value("cores"),
            snapshot.sources.value("smt"),
            tr("Present and online counts are combined when equal; otherwise both are shown.")
        });
        id->reportField(tr("Topology"), systemProcessorTopologySummary(snapshot), topoSource);

        const QString addrText = systemProcessorAddressingSummary(snapshot);
        if (!addrText.isEmpty()) {
            id->reportField(tr("Addressing"), addrText,
                     combineSources({snapshot.sources.value("cpu_address_sizes"),
                                     snapshot.sources.value("cpu_clflush")}));
        }

        const Attribute features = snapshot.values.value("instruction_sets");
        const QString featuresText = systemProcessorValue(snapshot, QStringLiteral("instruction_sets"), features);
        auto &field = id->field(tr("Features"), featuresText, combineSources({
            snapshot.sources.value("instruction_sets"),
            tr("Kernel-exposed instruction-set and CPU-feature flags from /proc/cpuinfo.")
        }));
        field.action.id = ActionId::CopyValue;
        field.action.fallback = tr("Run `cat /proc/cpuinfo` to find out");
        field.action.caption = tr("Copy");
        field.action.accessibleName = tr("Copy instruction sets and CPU features");
        field.action.enabled = features.state == ReadState::Available && !features.value.isEmpty();
        if (field.action.enabled) field.disclosure = Disclosure::Include;
        field.action.hint = features.state == ReadState::Available
            ? tr("Copy kernel-reported instruction sets and CPU features to the clipboard.")
            : propertyReadValue(features);
    }

    const auto addProcessorTable = [&](const QString &key, const QString &title, const QString &extraNote) {
        auto *section = doc.group(title);
        const auto hint = combineSources({snapshot.sources.value(key), extraNote});
        if (!collected) {
            section->field({}, tr("Not collected"));
            return;
        }
        const auto data = systemProcessorTable(snapshot, key, true);
        if (data.rows.isEmpty()) {
            section->field({}, data.status, hint);
            return;
        }
        Table table(data.headers);
        table.hint = hint;
        table.reportTitle = title;
        SystemProcessorTable detailed;
        if (key == QLatin1String("cache_topology"))
            detailed = systemProcessorTable(snapshot, key, false);
        for (int i = 0; i < data.rows.size(); ++i) {
            Row row{data.rows.at(i), {}, {}};
            if (i < detailed.rows.size()) {
                const auto &full = detailed.rows.at(i);
                row.copyText = full.join('\t');
                row.info.resize(3);
                row.info[2].hint = full.value(2);
            }
            table.rows.append(std::move(row));
        }
        section->table(std::move(table));
    };

    addProcessorTable(QStringLiteral("core_groups"), tr("Core groups (online CPUs)"),
                      tr("Maximum frequencies are kernel-reported limits, not live clocks. Core and thread counts include online CPUs only."));
    addProcessorTable(QStringLiteral("cache_topology"), tr("Cache hierarchy (online CPUs)"), {});

    // NUMA topology (only shown on multi-node systems)
    const QString numaText = systemNumaSummary(snapshot);
    if (!numaText.isEmpty()) {
        auto *numa = doc.group(tr("NUMA topology"));
        numa->reportField(tr("Nodes"), numaText, snapshot.sources.value("numa"));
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

        auto *mit = doc.group(tr("Hardware vulnerability mitigations"));
        const QString summary = tr("%1 mitigated · %2 not affected · %3 vulnerable")
            .arg(mitigatedCount).arg(notAffectedCount).arg(vulnCount);
        mit->field(tr("Status"), summary, snapshot.cpuVulnerabilities.source);

        if (!active.isEmpty()) {
            Table table({tr("Vulnerability"), tr("Kernel status")});
            table.hint = snapshot.cpuVulnerabilities.source;
            for (const auto *entry : active)
                table.rows.append(Row{{systemVulnerabilityName(entry->id), entry->status}, {}, {}});
            mit->table(std::move(table));
        }

        if (!notAffected.isEmpty()) {
            mit->field(tr("Not affected"), notAffected.join(QStringLiteral(", ")),
                     snapshot.cpuVulnerabilities.source);
        }
    }
    return doc;
}
}
