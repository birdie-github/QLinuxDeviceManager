#include "pages.h"
#include "processorformat.h"
#include "reports/valueformat.h"

namespace DeviceReport::System {
Document powerClocks(const SystemProperties &snapshot)
{
    Document doc;
    const bool collected = !snapshot.values.isEmpty();
    const CpuPowerInfo &power = snapshot.cpuPower;

    // Frequency scaling (P-states): common Driver + one subsection per distinct core group.
    auto *scaling = doc.reportGroup(SystemText::tr("Frequency scaling (P-states)"));
    if (!collected) {
        scaling->field(SystemText::tr("Driver"), SystemText::tr("Not collected"));
    } else if (power.frequencyGroups.isEmpty() && power.scalingDriver.isEmpty()) {
        scaling->field(SystemText::tr("Driver"), SystemText::tr("Unavailable"), power.scalingSource);
    } else {
        scaling->field(SystemText::tr("Driver"),
                 power.scalingDriver.isEmpty() ? SystemText::tr("Unavailable") : power.scalingDriver,
                 power.scalingSource).disclosure = power.scalingDriver.isEmpty() ? Disclosure::Local : Disclosure::Include;

        const Attribute sockets = snapshot.values.value("sockets");
        const bool showPackage = sockets.state != ReadState::Available || sockets.value.toUInt() != 1;
        const int totalGroups = power.frequencyGroups.size();
        for (const CpuFrequencyGroup &group : power.frequencyGroups) {
            const QString groupTitle = systemFrequencyGroupTitle(group, totalGroups, showPackage);
            auto &subsection = scaling->subgroup(groupTitle);
            subsection.titleDisclosure = Disclosure::Include;

            const QString policy = systemFrequencyGroupPolicy(group);
            if (!policy.isEmpty()) {
                QStringList policySources {power.scalingSource};
                if (!group.availableGovernors.isEmpty()) {
                    policySources.prepend(SystemText::tr("Available governors: %1")
                        .arg(group.availableGovernors.join(QStringLiteral(", "))));
                }
                subsection.reportField(SystemText::tr("Policy"), policy, combineSources(policySources));
            }

            const QString range = systemFrequencyGroupRange(group);
            if (!range.isEmpty()) {
                QStringList rangeSources;
                const QString details = systemFrequencyGroupRangeDetails(group);
                if (!details.isEmpty()) rangeSources.append(details + QLatin1Char('\n'));
                rangeSources.append(SystemText::tr("Kernel-reported frequency limits (hardware min–max, base, and active scaling policy)."));
                rangeSources.append(power.scalingSource);
                subsection.reportField(SystemText::tr("Range"), range, combineSources(rangeSources));
            }
        }
    }

    // ACPI CPPC (only shown when exposed by kernel)
    if (collected && power.cppc.present) {
        auto *cppc = doc.reportGroup(SystemText::tr("ACPI CPPC"));
        const QString freqs = systemCppcFrequencies(power.cppc);
        if (!freqs.isEmpty())
            cppc->reportField(SystemText::tr("Frequencies"), freqs, power.cppc.source);
        const QString scale = systemCppcPerfScale(power.cppc);
        if (!scale.isEmpty())
            cppc->reportField(SystemText::tr("Performance scale"), scale,
                     combineSources({SystemText::tr("Abstract ACPI Collaborative Processor Performance Control (CPPC) scale reported by firmware."),
                                     power.cppc.source}));
        const QString ranking = systemCppcRanking(power.cppc);
        if (!ranking.isEmpty())
            cppc->reportField(SystemText::tr("Core ranking"), ranking,
                     combineSources({SystemText::tr("Online CPUs grouped by descending CPPC highest_perf (preferred cores appear first)."),
                                     power.cppc.source}));
    }

    // Idle states (C-states)
    if (collected && power.idle.present) {
        auto *idle = doc.reportGroup(SystemText::tr("Idle states (C-states)"));
        if (!power.idle.driver.isEmpty()) {
            idle->field(SystemText::tr("Driver"), power.idle.driver, power.idle.source);
        }
        auto table = systemIdleTable(power.idle);
        if (!table.rows.isEmpty()) {
            table.hint = power.idle.source;
            table.reportTitle = power.idle.driver.isEmpty() ? idle->title : SystemText::tr("Idle states (%1)").arg(power.idle.driver);
            idle->table(std::move(table));
        }
    }
    return doc;
}
}
