#include "processorformat.h"
#include "reports/valueformat.h"
#include "collectors/system/cpumetadata.h"
#include "collectors/system/cputopology.h"
#include <QCoreApplication>
#include <QHash>
#include <QLocale>
#include <QMap>
#include <QSet>
#include <algorithm>
#include <iterator>
#include <limits>
#include <utility>

namespace DeviceReport::System {
namespace {
struct Text { Q_DECLARE_TR_FUNCTIONS(SystemDialog) };
}

QString systemProcessorValue(const SystemProperties &snapshot, const QString &key, const Attribute &value)
{
    if (key == "logical") {
        const Attribute online = snapshot.values.value("online");
        if (value.state == ReadState::Available && online.state == ReadState::Available && value.value == online.value)
            return value.value;
        return Text::tr("%1 present; %2 online").arg(propertyReadValue(value), propertyReadValue(online));
    }
    if (value.state != ReadState::Available) return propertyReadValue(value);
    if (key == "smt") {
        if (value.value == "on") return Text::tr("Enabled (kernel policy)");
        if (value.value == "off") return Text::tr("Disabled");
        if (value.value == "forceoff") return Text::tr("Disabled by system policy");
        if (value.value == "notsupported") return Text::tr("Not supported");
        if (value.value == "notimplemented") return Text::tr("Status reporting not implemented by kernel");
        return Text::tr("Unknown (%1)").arg(value.value);
    }
    const bool identity = std::any_of(std::begin(cpuIdentityFields), std::end(cpuIdentityFields),
        [&](const auto &field) { return key == QLatin1String(field.key); });
    if (key == "instruction_sets" || identity) {
        const QStringList groups = value.value.split('\n');
        QStringList lines;
        for (const QString &group : groups) {
            if (!identity && !group.contains('\t')) {
                lines.append(group.trimmed());
                continue;
            }
            const QStringList parts = group.split('\t');
            const QString item = parts.value(1).isEmpty() ? Text::tr("Unavailable") : parts.value(1);
            lines.append(groups.size() == 1 ? item
                : Text::tr("Logical CPUs %1: %2").arg(parts.value(0), item));
        }
        return lines.join(identity ? "\n" : "\n\n");
    }
    if (key == "caches") {
        QStringList lines;
        for (const QString &raw : value.value.split('\n')) {
            const QStringList parts = raw.split('\t');
            const QString kind = parts.value(0);
            QString type = kind.section(' ', 1);
            if (type == "Data") type = Text::tr("data");
            else if (type == "Instruction") type = Text::tr("instruction");
            else if (type == "Unified") type = Text::tr("unified");
            lines.append(Text::tr("%1 %2: %3 (%4 unique instances)")
                .arg(kind.section(' ', 0, 0), type,
                     QLocale().formattedDataSize(parts.value(1).toLongLong()), parts.value(2)));
        }
        return lines.join('\n');
    }
    return value.value;
}

TableResult systemProcessorTable(const SystemProperties &snapshot, const QString &key)
{
    TableResult result;
    auto &table = result.table;
    const Attribute value = snapshot.values.value(key);
    if (value.state != ReadState::Available) {
        result.status = propertyReadValue(value);
        return result;
    }
    if (key == "core_groups") {
        table.headers = {Text::tr("Core group"), Text::tr("Cores / threads"), Text::tr("Maximum frequency"), Text::tr("Logical CPUs")};
        const Attribute sockets = snapshot.values.value("sockets");
        const bool showPackage = sockets.state != ReadState::Available || sockets.value.toUInt() != 1;
        for (const CpuCoreGroup &group : snapshot.cpuGroups) {
            if (group.members.isEmpty()) continue;
            const auto &first = group.members.constFirst();
            const QString kind = first.kind == 1 ? Text::tr("Performance cores")
                : first.kind == 2 ? Text::tr("Efficiency cores") : Text::tr("Cores (type unspecified)");
            QSet<int> cpus;
            QMap<QString, int> threads;
            qulonglong minimum = std::numeric_limits<qulonglong>::max(), maximum = 0;
            Attribute frequencyError;
            bool frequencyComplete = true;
            for (const auto &member : group.members) {
                cpus.insert(member.cpu);
                ++threads[member.core];
                if (member.maximumKhz.state != ReadState::Available) {
                    if (frequencyComplete) frequencyError = member.maximumKhz;
                    frequencyComplete = false;
                } else {
                    const qulonglong khz = member.maximumKhz.value.toULongLong();
                    minimum = qMin(minimum, khz);
                    maximum = qMax(maximum, khz);
                }
            }
            const auto ghz = [](qulonglong khz) { return QLocale().toString(khz / 1000000.0, 'g', 6); };
            const QString frequency = !frequencyComplete ? propertyReadValue(frequencyError)
                : minimum == maximum ? Text::tr("%1 GHz").arg(ghz(maximum))
                : Text::tr("%1–%2 GHz").arg(ghz(minimum), ghz(maximum));
            const QString name = showPackage ? Text::tr("%1 (package %2)").arg(kind, first.package) : kind;
            table.rows.append(Row{{name, Text::tr("%1 / %2").arg(threads.size()).arg(cpus.size()),
                                   frequency, cpuListText(cpus)}, {}, {}});
        }
    } else if (key == "cache_topology") {
        // Aggregate instances only when capacity and reported geometry agree.
        QMap<QString, QVector<CpuCacheRecord>> kinds;
        for (const auto &cache : snapshot.cpuCaches)
            kinds[QStringLiteral("%1/%2/%3/%4/%5/%6").arg(cache.level).arg(cache.type).arg(cache.bytes)
                .arg(cache.lineBytes).arg(cache.ways).arg(cache.sets)].append(cache);
        QMap<int, QString> cpuCores;
        QMap<QString, QSet<int>> coreCpus;
        QSet<int> onlineCpus;
        for (const auto &group : snapshot.cpuGroups) {
            for (const auto &member : group.members) {
                cpuCores.insert(member.cpu, member.core);
                coreCpus[member.core].insert(member.cpu);
                onlineCpus.insert(member.cpu);
            }
        }
        table.headers = {Text::tr("Cache"), Text::tr("Configuration"), Text::tr("Sharing (logical CPUs)"), Text::tr("Geometry")};
        for (auto it = kinds.cbegin(); it != kinds.cend(); ++it) {
            auto instances = it.value();
            std::sort(instances.begin(), instances.end(), [](const auto &a, const auto &b) {
                return *std::min_element(a.cpus.cbegin(), a.cpus.cend())
                    < *std::min_element(b.cpus.cbegin(), b.cpus.cend());
            });
            const auto &cache = instances.constFirst();
            const QString type = cache.type == "Data" ? Text::tr("data")
                : cache.type == "Instruction" ? Text::tr("instruction") : Text::tr("unified");
            QStringList sharing;
            QSet<int> privateCpus;
            bool allPrivate = true;
            for (const auto &instance : instances) {
                sharing.append(cpuListText(instance.cpus));
                allPrivate = allPrivate && instance.cpus.size() == 1;
                privateCpus.unite(instance.cpus);
            }
            QString domains = allPrivate ? Text::tr("Private to CPUs %1").arg(cpuListText(privateCpus))
                : instances.size() == 1 ? Text::tr("Shared by CPUs %1").arg(sharing.constFirst())
                : Text::tr("CPU groups %1").arg(sharing.join("; "));
            // Retain the exact sharing sets for the tooltip and clipboard.
            const QString explicitDomains = domains;
            if (!onlineCpus.isEmpty()) {
                // Require an exact match to a known core's online threads. Unknown
                // or offline sharing IDs keep the explicit kernel sharing sets.
                bool perCore = true;
                QSet<QString> seenCores;
                for (const auto &instance : instances) {
                    const int cpu = *instance.cpus.cbegin();
                    const QString core = cpuCores.value(cpu);
                    if (!cpuCores.contains(cpu) || instance.cpus != coreCpus.value(core)
                        || seenCores.contains(core)) {
                        perCore = false;
                        break;
                    }
                    seenCores.insert(core);
                }
                if (perCore)
                    domains = privateCpus == onlineCpus ? Text::tr("Private per core")
                        : Text::tr("Private per core · CPUs %1").arg(cpuListText(privateCpus));
                else if (instances.size() == 1 && cache.cpus == onlineCpus)
                    domains = Text::tr("Shared by all online cores");
            }
            const QString size = QLocale().formattedDataSize(static_cast<qlonglong>(cache.bytes), 0, QLocale::DataSizeIecFormat);
            QStringList geometry;
            if (cache.lineBytes) geometry.append(Text::tr("%1 B/line").arg(cache.lineBytes));
            if (cache.ways) geometry.append(Text::tr("%1-way").arg(cache.ways));
            if (cache.sets) geometry.append(Text::tr("%1 sets").arg(cache.sets));
            Row row{{Text::tr("L%1 %2").arg(cache.level).arg(type),
                instances.size() == 1 ? size : Text::tr("%1 × %2").arg(instances.size()).arg(size),
                explicitDomains, geometry.isEmpty() ? Text::tr("Unavailable") : geometry.join(", ")}, {}, {}};
            row.copyText = row.cells.join('\t');
            row.info.resize(3);
            row.info[2].hint = explicitDomains;
            row.cells[2] = domains;
            table.rows.append(std::move(row));
        }
    }
    if (table.rows.isEmpty()) result.status = Text::tr("Unavailable");
    return result;
}

namespace {
QString formatGhzFromKhz(qulonglong khz)
{
    return QLocale().toString(static_cast<double>(khz) / 1000000.0, 'f', 2);
}

QString formatGhzFromMhz(qulonglong mhz)
{
    return QLocale().toString(static_cast<double>(mhz) / 1000.0, 'f', 2);
}

QString singleIdentityToken(const SystemProperties &snapshot, const QString &key)
{
    const Attribute value = snapshot.values.value(key);
    if (value.state != ReadState::Available || value.value.isEmpty()) return {};
    const QStringList groups = value.value.split('\n', Qt::SkipEmptyParts);
    if (groups.size() != 1) return {};
    return groups.constFirst().section('\t', 1);
}
} // namespace

QString systemProcessorIdentitySummary(const SystemProperties &snapshot)
{
    QStringList parts;
    const Attribute vendor = snapshot.values.value("cpu_vendor");
    if (vendor.state == ReadState::Available && !vendor.value.isEmpty())
        parts.append(vendor.value);

    const QString family = singleIdentityToken(snapshot, QStringLiteral("cpu_family"));
    const QString model = singleIdentityToken(snapshot, QStringLiteral("cpu_model_id"));
    const QString stepping = singleIdentityToken(snapshot, QStringLiteral("cpu_stepping"));
    const QString microcode = singleIdentityToken(snapshot, QStringLiteral("cpu_microcode"));

    QStringList fms;
    if (!family.isEmpty()) fms.append(Text::tr("Family %1").arg(family));
    if (!model.isEmpty()) fms.append(Text::tr("Model %1").arg(model));
    if (!stepping.isEmpty()) fms.append(Text::tr("Stepping %1").arg(stepping));
    if (!fms.isEmpty()) parts.append(fms.join(QStringLiteral(", ")));
    if (!microcode.isEmpty()) parts.append(Text::tr("Microcode %1").arg(microcode));

    if (!parts.isEmpty()) return parts.join(QStringLiteral(" · "));

    // Heterogeneous per-CPU identity fallback.
    QStringList lines;
    for (const auto &field : cpuIdentityFields) {
        const Attribute attr = snapshot.values.value(QLatin1String(field.key));
        if (attr.state == ReadState::Available) {
            lines.append(Text::tr(field.caption) + ": "
                         + systemProcessorValue(snapshot, QLatin1String(field.key), attr));
        }
    }
    return lines.isEmpty() ? Text::tr("Unavailable") : lines.join('\n');
}

QString systemProcessorTopologySummary(const SystemProperties &snapshot)
{
    QStringList parts;
    const Attribute sockets = snapshot.values.value("sockets");
    if (sockets.state == ReadState::Available) {
        const int n = sockets.value.toInt();
        parts.append(n == 1 ? Text::tr("1 socket") : Text::tr("%1 sockets").arg(n));
    }
    const Attribute cores = snapshot.values.value("cores");
    if (cores.state == ReadState::Available) {
        const int n = cores.value.toInt();
        parts.append(n == 1 ? Text::tr("1 physical core") : Text::tr("%1 physical cores").arg(n));
    }
    const Attribute logical = snapshot.values.value("logical");
    const Attribute online = snapshot.values.value("online");
    if (logical.state == ReadState::Available) {
        const int n = logical.value.toInt();
        if (online.state == ReadState::Available && online.value != logical.value)
            parts.append(Text::tr("%1 logical CPUs (%2 online)").arg(logical.value, online.value));
        else
            parts.append(n == 1 ? Text::tr("1 logical CPU") : Text::tr("%1 logical CPUs").arg(n));
    }
    const Attribute smt = snapshot.values.value("smt");
    if (smt.state == ReadState::Available) {
        if (smt.value == QLatin1String("on")) parts.append(Text::tr("SMT enabled"));
        else if (smt.value == QLatin1String("off")) parts.append(Text::tr("SMT disabled"));
        else if (smt.value == QLatin1String("forceoff")) parts.append(Text::tr("SMT disabled by policy"));
        else if (smt.value == QLatin1String("notsupported")) parts.append(Text::tr("SMT not supported"));
    }
    return parts.isEmpty() ? Text::tr("Unavailable") : parts.join(QStringLiteral(" · "));
}

QString systemProcessorAddressingSummary(const SystemProperties &snapshot)
{
    QStringList parts;
    const Attribute addr = snapshot.values.value("cpu_address_sizes");
    if (addr.state == ReadState::Available && !addr.value.isEmpty())
        parts.append(addr.value);
    const Attribute clflush = snapshot.values.value("cpu_clflush");
    if (clflush.state == ReadState::Available && !clflush.value.isEmpty())
        parts.append(Text::tr("%1 B cache line").arg(clflush.value));
    return parts.join(QStringLiteral(" · "));
}

QString systemProcessorSocketSummary(const SystemProperties &snapshot)
{
    const CpuSmbiosSockets &sockets = snapshot.cpuSockets;
    if (sockets.status.state == ReadState::PermissionDenied)
        return administrativeReadValue(sockets.status);
    if (sockets.status.state != ReadState::Available || sockets.records.isEmpty())
        return {};
    const QLocale locale;
    QStringList lines;
    for (const CpuSmbiosSocket &sock : sockets.records) {
        QStringList parts;
        if (!sock.designation.isEmpty()) parts.append(sock.designation);
        if (sock.externalClockMhz > 0)
            parts.append(Text::tr("%1 MHz ext. clock").arg(locale.toString(sock.externalClockMhz)));
        if (sock.maxSpeedMhz > 0)
            parts.append(Text::tr("%1 GHz max").arg(formatGhzFromMhz(static_cast<qulonglong>(sock.maxSpeedMhz))));
        if (sock.voltage > 0.0)
            parts.append(Text::tr("%1 V").arg(locale.toString(sock.voltage, 'f', 1)));
        if (!parts.isEmpty()) lines.append(parts.join(QStringLiteral(" · ")));
    }
    return lines.join('\n');
}

QString systemNumaSummary(const SystemProperties &snapshot)
{
    if (snapshot.numaNodes.size() <= 1) return {};
    const QLocale locale;
    QStringList parts;
    for (const NumaNodeInfo &node : snapshot.numaNodes) {
        QString item = Text::tr("Node %1: CPUs %2").arg(node.id).arg(node.cpuList.isEmpty() ? Text::tr("none") : node.cpuList);
        if (node.memTotalBytes > 0)
            item += QStringLiteral(" (%1)").arg(locale.formattedDataSize(static_cast<qlonglong>(node.memTotalBytes), 1, QLocale::DataSizeIecFormat));
        parts.append(item);
    }
    return parts.join(QStringLiteral(" · "));
}

QString systemVulnerabilityName(const QString &id)
{
    static const QHash<QString, QString> known {
        {QStringLiteral("gather_data_sampling"), QStringLiteral("Gather Data Sampling (GDS)")},
        {QStringLiteral("ghostwrite"), QStringLiteral("GhostWrite")},
        {QStringLiteral("indirect_target_selection"), QStringLiteral("Indirect Target Selection (ITS)")},
        {QStringLiteral("itlb_multihit"), QStringLiteral("iTLB Multihit")},
        {QStringLiteral("l1tf"), QStringLiteral("L1TF")},
        {QStringLiteral("mds"), QStringLiteral("MDS")},
        {QStringLiteral("meltdown"), QStringLiteral("Meltdown")},
        {QStringLiteral("mmio_stale_data"), QStringLiteral("MMIO Stale Data")},
        {QStringLiteral("old_microcode"), QStringLiteral("Old Microcode")},
        {QStringLiteral("reg_file_data_sampling"), QStringLiteral("Register File Data Sampling (RFDS)")},
        {QStringLiteral("retbleed"), QStringLiteral("Retbleed")},
        {QStringLiteral("spec_rstack_overflow"), QStringLiteral("Speculative Return Stack Overflow (SRSO)")},
        {QStringLiteral("spec_store_bypass"), QStringLiteral("Speculative Store Bypass (SSB)")},
        {QStringLiteral("spectre_v1"), QStringLiteral("Spectre v1")},
        {QStringLiteral("spectre_v2"), QStringLiteral("Spectre v2")},
        {QStringLiteral("srbds"), QStringLiteral("SRBDS")},
        {QStringLiteral("tsa"), QStringLiteral("TSA")},
        {QStringLiteral("tsx_async_abort"), QStringLiteral("TSX Async Abort (TAA)")},
        {QStringLiteral("vmscape"), QStringLiteral("VMscape")}
    };
    const auto it = known.constFind(id);
    if (it != known.cend()) return it.value();
    QStringList words = id.split('_', Qt::SkipEmptyParts);
    for (QString &word : words)
        if (!word.isEmpty()) word[0] = word[0].toUpper();
    return words.join(' ');
}

QString systemFrequencyGroupTitle(const CpuFrequencyGroup &group, int totalGroups, bool showPackage)
{
    const QString cpuRange = cpuListText(group.cpus);
    QString base;
    if (group.kind == 1) base = Text::tr("Performance cores");
    else if (group.kind == 2) base = Text::tr("Efficiency cores");
    else if (totalGroups == 1) base = Text::tr("All online CPUs");
    else base = Text::tr("Core group");
    if (showPackage && !group.package.isEmpty())
        base = Text::tr("%1 (package %2)").arg(base, group.package);
    return cpuRange.isEmpty() ? base : Text::tr("%1 (CPUs %2)").arg(base, cpuRange);
}

QString systemFrequencyGroupPolicy(const CpuFrequencyGroup &group)
{
    QStringList parts;
    if (!group.governors.isEmpty())
        parts.append(Text::tr("Governor: %1").arg(group.governors.join(QStringLiteral(", "))));
    if (!group.epps.isEmpty())
        parts.append(Text::tr("EPP: %1").arg(group.epps.join(QStringLiteral(", "))));
    return parts.join(QStringLiteral(" · "));
}

QString systemFrequencyGroupRange(const CpuFrequencyGroup &group)
{
    QStringList parts;
    if (group.minKhz && group.maxMaxKhz) {
        QString range = Text::tr("%1–%2 GHz").arg(formatGhzFromKhz(group.minKhz), formatGhzFromKhz(group.maxMaxKhz));
        if (group.maxMinKhz && group.maxMinKhz != group.maxMaxKhz) {
            range += Text::tr(" (per-CPU max: %1–%2 GHz)")
                .arg(formatGhzFromKhz(group.maxMinKhz), formatGhzFromKhz(group.maxMaxKhz));
        }
        parts.append(range);
    } else if (group.maxMaxKhz) {
        parts.append(Text::tr("Up to %1 GHz").arg(formatGhzFromKhz(group.maxMaxKhz)));
    }
    if (group.baseMaxKhz) {
        parts.append(group.baseMinKhz && group.baseMinKhz != group.baseMaxKhz
            ? Text::tr("Base %1–%2 GHz").arg(formatGhzFromKhz(group.baseMinKhz), formatGhzFromKhz(group.baseMaxKhz))
            : Text::tr("Base %1 GHz").arg(formatGhzFromKhz(group.baseMaxKhz)));
    }
    if (group.policyDiffers && group.policyMinKhz && group.policyMaxKhz) {
        parts.append(group.policyOverrides.size() == 1 && group.policyOverrides.constFirst().cpus == group.cpus
            ? Text::tr("Policy %1–%2 GHz").arg(formatGhzFromKhz(group.policyMinKhz), formatGhzFromKhz(group.policyMaxKhz))
            : Text::tr("Policy limited on %1")
                .arg(group.policyOverrides.size() == 1 && group.policyOverrides.constFirst().cpus.size() == 1
                     ? Text::tr("CPU %1").arg(*group.policyOverrides.constFirst().cpus.cbegin())
                     : Text::tr("some CPUs")));
    }
    return parts.join(QStringLiteral(" · "));
}

QString systemFrequencyGroupRangeDetails(const CpuFrequencyGroup &group)
{
    QStringList sections;
    const auto cpuLabel = [](const QSet<int> &cpus) {
        return cpus.size() == 1 ? Text::tr("CPU %1").arg(*cpus.cbegin())
                                : Text::tr("CPUs %1").arg(cpuListText(cpus));
    };
    if (group.maxTiers.size() > 1) {
        QStringList lines {Text::tr("Maximum frequency per CPU:")};
        const qsizetype limit = qMin<qsizetype>(group.maxTiers.size(), 16);
        for (qsizetype i = 0; i < limit; ++i) {
            const CpuFrequencyTier &tier = group.maxTiers.at(i);
            const QString line = i == 0
                ? Text::tr("%1 GHz — %2 (fastest)").arg(formatGhzFromKhz(tier.khz), cpuLabel(tier.cpus))
                : Text::tr("%1 GHz — %2").arg(formatGhzFromKhz(tier.khz), cpuLabel(tier.cpus));
            lines.append(line);
        }
        if (group.maxTiers.size() > limit)
            lines.append(Text::tr("… %1 additional frequency tiers omitted").arg(group.maxTiers.size() - limit));
        sections.append(lines.join('\n'));
    }
    if (!group.policyOverrides.isEmpty()) {
        QStringList lines {Text::tr("Active scaling policy limits:")};
        const qsizetype limit = qMin<qsizetype>(group.policyOverrides.size(), 16);
        for (qsizetype i = 0; i < limit; ++i) {
            const CpuPolicyOverride &ov = group.policyOverrides.at(i);
            lines.append(Text::tr("%1–%2 GHz — %3")
                .arg(formatGhzFromKhz(ov.minKhz), formatGhzFromKhz(ov.maxKhz), cpuLabel(ov.cpus)));
        }
        if (group.policyOverrides.size() > limit)
            lines.append(Text::tr("… %1 additional policy limits omitted").arg(group.policyOverrides.size() - limit));
        sections.append(lines.join('\n'));
    }
    return sections.join(QStringLiteral("\n\n"));
}

QString systemCppcFrequencies(const CpuCppcInfo &cppc)
{
    QStringList parts;
    if (cppc.lowestFreqMhz) parts.append(Text::tr("Lowest %1 GHz").arg(formatGhzFromMhz(cppc.lowestFreqMhz)));
    if (cppc.nominalFreqMhz) parts.append(Text::tr("Nominal %1 GHz").arg(formatGhzFromMhz(cppc.nominalFreqMhz)));
    return parts.join(QStringLiteral(" · "));
}

QString systemCppcPerfScale(const CpuCppcInfo &cppc)
{
    const QLocale locale;
    QStringList parts;
    if (cppc.lowestPerf) parts.append(Text::tr("Lowest %1").arg(locale.toString(cppc.lowestPerf)));
    if (cppc.lowestNonlinearPerf) parts.append(Text::tr("Nonlinear %1").arg(locale.toString(cppc.lowestNonlinearPerf)));
    if (cppc.nominalPerf) parts.append(Text::tr("Nominal %1").arg(locale.toString(cppc.nominalPerf)));
    if (cppc.guaranteedPerf) parts.append(Text::tr("Guaranteed %1").arg(locale.toString(cppc.guaranteedPerf)));
    if (cppc.highestPerfMax) {
        parts.append(cppc.highestPerfMin && cppc.highestPerfMin != cppc.highestPerfMax
            ? Text::tr("Highest %1–%2").arg(locale.toString(cppc.highestPerfMin), locale.toString(cppc.highestPerfMax))
            : Text::tr("Highest %1").arg(locale.toString(cppc.highestPerfMax)));
    }
    return parts.join(QStringLiteral(" · "));
}

QString systemCppcRanking(const CpuCppcInfo &cppc)
{
    if (cppc.ranking.isEmpty()) return {};
    const QLocale locale;
    if (cppc.ranking.size() == 1) {
        return Text::tr("Uniform across all online CPUs (highest perf %1)")
            .arg(locale.toString(cppc.ranking.constFirst().highestPerf));
    }
    QStringList tiers;
    for (const CpuCppcTier &tier : cppc.ranking) {
        tiers.append(Text::tr("%1 (CPUs %2)").arg(locale.toString(tier.highestPerf), cpuListText(tier.cpus)));
    }
    return tiers.join(QStringLiteral(" · "));
}

Table systemIdleTable(const CpuIdleInfo &idle)
{
    Table table(QStringList{});
    if (!idle.present || idle.states.isEmpty()) return table;
    const QLocale locale;
    table.headers = {Text::tr("State"), Text::tr("Description"), Text::tr("Exit latency"), Text::tr("Target residency")};
    for (const CpuIdleState &state : idle.states) {
        const QString name = state.disabled ? Text::tr("%1 (disabled)").arg(state.name) : state.name;
        table.rows.append(Row{{
            name,
            state.description.isEmpty() ? Text::tr("Unavailable") : state.description,
            Text::tr("%1 µs").arg(locale.toString(state.latencyUs)),
            Text::tr("%1 µs").arg(locale.toString(state.residencyUs))
        }, {}, {}});
    }
    return table;
}
} // namespace DeviceReport::System
