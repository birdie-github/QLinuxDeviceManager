#include "pages.h"
#include "core/commonproperties.h"

namespace DeviceReport::System {
Document powerClocks(const SystemProperties &snapshot)
{
    Document doc;
    const bool collected = !snapshot.values.isEmpty();
    const CpuPowerInfo &power = snapshot.cpuPower;

    // Frequency scaling (P-states): common Driver + one subsection per distinct core group.
    auto *scaling = doc.group(tr("Frequency scaling (P-states)"));
    if (!collected) {
        scaling->field(tr("Driver"), tr("Not collected"));
    } else if (power.frequencyGroups.isEmpty() && power.scalingDriver.isEmpty()) {
        scaling->field(tr("Driver"), tr("Unavailable"), power.scalingSource);
    } else {
        scaling->field(tr("Driver"),
                 power.scalingDriver.isEmpty() ? tr("Unavailable") : power.scalingDriver,
                 power.scalingSource).disclosure = power.scalingDriver.isEmpty() ? Disclosure::Local : Disclosure::Include;

        const Attribute sockets = snapshot.values.value("sockets");
        const bool showPackage = sockets.state != ReadState::Available || sockets.value.toUInt() != 1;
        const int totalGroups = power.frequencyGroups.size();
        for (const CpuFrequencyGroup &group : power.frequencyGroups) {
            const QString groupTitle = systemFrequencyGroupTitle(group, totalGroups, showPackage);
            auto &subsection = scaling->subgroup(groupTitle);

            const QString policy = systemFrequencyGroupPolicy(group);
            if (!policy.isEmpty()) {
                QStringList policySources {power.scalingSource};
                if (!group.availableGovernors.isEmpty()) {
                    policySources.prepend(tr("Available governors: %1")
                        .arg(group.availableGovernors.join(QStringLiteral(", "))));
                }
                subsection.reportField(tr("Policy"), policy, combineSources(policySources));
            }

            const QString range = systemFrequencyGroupRange(group);
            if (!range.isEmpty()) {
                QStringList rangeSources;
                const QString details = systemFrequencyGroupRangeDetails(group);
                if (!details.isEmpty()) rangeSources.append(details + QLatin1Char('\n'));
                rangeSources.append(tr("Kernel-reported frequency limits (hardware min–max, base, and active scaling policy)."));
                rangeSources.append(power.scalingSource);
                subsection.reportField(tr("Range"), range, combineSources(rangeSources));
            }
        }
    }

    // ACPI CPPC (only shown when exposed by kernel)
    if (collected && power.cppc.present) {
        auto *cppc = doc.group(tr("ACPI CPPC"));
        const QString freqs = systemCppcFrequencies(power.cppc);
        if (!freqs.isEmpty())
            cppc->reportField(tr("Frequencies"), freqs, power.cppc.source);
        const QString scale = systemCppcPerfScale(power.cppc);
        if (!scale.isEmpty())
            cppc->reportField(tr("Performance scale"), scale,
                     combineSources({tr("Abstract ACPI Collaborative Processor Performance Control (CPPC) scale reported by firmware."),
                                     power.cppc.source}));
        const QString ranking = systemCppcRanking(power.cppc);
        if (!ranking.isEmpty())
            cppc->reportField(tr("Core ranking"), ranking,
                     combineSources({tr("Online CPUs grouped by descending CPPC highest_perf (preferred cores appear first)."),
                                     power.cppc.source}));
    }

    // Idle states (C-states)
    if (collected && power.idle.present) {
        auto *idle = doc.group(tr("Idle states (C-states)"));
        if (!power.idle.driver.isEmpty()) {
            idle->field(tr("Driver"), power.idle.driver, power.idle.source);
        }
        const auto data = systemIdleTable(power.idle);
        if (!data.rows.isEmpty()) {
            Table table(data.headers);
            table.hint = power.idle.source;
            table.reportTitle = power.idle.driver.isEmpty() ? idle->title : tr("Idle states (%1)").arg(power.idle.driver);
            for (const auto &cells : data.rows) table.rows.append(Row{cells, {}, {}});
            idle->table(std::move(table));
        }
    }
    return doc;
}
}
