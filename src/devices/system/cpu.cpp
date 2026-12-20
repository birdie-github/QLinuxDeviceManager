#include "internal.h"
#include "directoryscan.h"

#include <QMap>
#include <QStringList>
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <functional>
#include <limits>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace {
using namespace SystemInternal;

qulonglong readKhz(const QString &path)
{
    const Attribute text = readText(path, 64);
    qulonglong value = 0;
    if (text.state == ReadState::Available && unsignedDecimal(text.value, value) && value <= 1000000000ULL)
        return value;
    return 0;
}

qulonglong readUnsigned(const QString &path, bool &ok)
{
    ok = false;
    const Attribute text = readText(path, 64);
    qulonglong value = 0;
    if (text.state == ReadState::Available && unsignedDecimal(text.value, value)) {
        ok = true;
        return value;
    }
    return 0;
}
} // namespace

namespace SystemInternal {
void cpuTopology(SystemProperties &result)
{
    const QString base = "/sys/devices/system/cpu";
    const Attribute present = readText(base + "/present");
    const Attribute online = readText(base + "/online");
    QSet<int> cpus, active;
    const bool havePresent = present.state == ReadState::Available && parseCpuList(present.value, cpus);
    const bool haveOnline = online.state == ReadState::Available && parseCpuList(online.value, active);
    result.values["logical"] = havePresent ? available(QString::number(cpus.size()))
        : present.state == ReadState::Available ? failed(EINVAL) : present;
    result.values["online"] = haveOnline ? available(QString::number(active.size()))
        : online.state == ReadState::Available ? failed(EINVAL) : online;
    result.values["smt"] = readText(base + "/smt/control");
    result.sources["smt"] = base + "/smt/control";
    const QString pmuBase = "/sys/bus/event_source/devices/";
    const Attribute corePmu = readText(pmuBase + "cpu_core/cpus");
    const Attribute atomPmu = readText(pmuBase + "cpu_atom/cpus");
    QSet<int> performance, efficiency;
    const bool haveKinds = corePmu.state == ReadState::Available && atomPmu.state == ReadState::Available
        && parseCpuList(corePmu.value, performance) && parseCpuList(atomPmu.value, efficiency)
        && !performance.intersects(efficiency);
    QVector<CpuTopologyRecord> records;
    result.sources["core_groups"] = base + "/cpu*/topology, cpu*/cpufreq/cpuinfo_max_freq; "
        + pmuBase + "{cpu_core,cpu_atom}/cpus; online CPUs only; groups use core type and cache geometry/sharing, not clock speed";
    QSet<QString> packages, cores;
    Attribute topologyError;
    bool topologyComplete = havePresent;
    if (havePresent) {
        for (int cpu : cpus) {
            const QString path = base + QStringLiteral("/cpu%1/topology/").arg(cpu);
            const Attribute package = readText(path + "physical_package_id");
            const Attribute core = readText(path + "core_id");
            const Attribute die = readText(path + "die_id");
            qlonglong packageId, coreId, dieId;
            if (!number(package, packageId) || !number(core, coreId)) {
                topologyError = package.state != ReadState::Available ? package
                    : core.state != ReadState::Available ? core : failed(ENODATA);
                topologyComplete = false;
                break; // No apparently complete count from partial topology.
            }
            if (die.state == ReadState::PermissionDenied || die.state == ReadState::Error) {
                topologyError = die;
                topologyComplete = false;
                break;
            }
            packages.insert(QString::number(packageId));
            const QString coreIdentity = QStringLiteral("%1:%2:%3").arg(packageId)
                .arg(number(die, dieId) ? QString::number(dieId) : QStringLiteral("unknown"))
                .arg(coreId);
            cores.insert(coreIdentity);
            if (active.contains(cpu)) {
                Attribute maximum = readText(base + QStringLiteral("/cpu%1/cpufreq/cpuinfo_max_freq").arg(cpu));
                qulonglong khz = 0;
                if (maximum.state == ReadState::Available
                    && (!unsignedDecimal(maximum.value, khz) || khz == 0 || khz > 1000000000))
                    maximum = failed(EINVAL);
                const int kind = !haveKinds ? 0 : performance.contains(cpu) ? 1 : efficiency.contains(cpu) ? 2 : 0;
                records.append({cpu, QString::number(packageId), coreIdentity, kind, maximum});
            }
        }
    } else topologyError = result.values.value("logical");
    result.values["sockets"] = topologyComplete ? available(QString::number(packages.size())) : topologyError;
    result.values["cores"] = topologyComplete ? available(QString::number(cores.size())) : topologyError;
    for (const char *key : {"logical", "online", "sockets", "cores"})
        result.sources[QLatin1String(key)] = base + "/present, online and cpu*/topology";

    if (!haveOnline || !havePresent || !(active - cpus).isEmpty()) {
        result.values["caches"] = result.values["core_groups"] = result.values["cache_topology"] =
            !haveOnline ? result.values.value("online") : !havePresent ? result.values.value("logical") : failed(EAGAIN);
        return;
    }

    // Deduplicate by level/type and canonical sharing set, never by CPU number.
    QHash<QString, qulonglong> seen;
    QMap<QString, QPair<qulonglong, int>> totals;
    int entries = 0;
    int sharingEntries = 0;
    Attribute cacheError;
    bool complete = true;
    for (int cpu : active) {
        const QString path = base + QStringLiteral("/cpu%1/cache").arg(cpu);
        struct stat st {};
        if (stat(path.toUtf8().constData(), &st) != 0) { cacheError = failed(errno); complete = false; break; }
        const int cacheFd = open(path.toUtf8().constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (cacheFd < 0) { cacheError = failed(errno); complete = false; break; }
        close(cacheFd);
        const DirectoryNames indexes = boundedDirectoryNames(path, 16384 - entries, {"index*"});
        if (indexes.error) { cacheError = failed(indexes.error); complete = false; break; }
        if (indexes.names.isEmpty()) { complete = false; break; }
        for (const QString &index : indexes.names) {
            ++entries;
            const QString prefix = path + '/' + index + '/';
            const Attribute level = readText(prefix + "level"), type = readText(prefix + "type"),
                size = readText(prefix + "size"), sharing = readText(prefix + "shared_cpu_list");
            for (const Attribute &value : {level, type, size, sharing})
                if (value.state != ReadState::Available) { cacheError = value; complete = false; break; }
            if (!complete) break;
            qlonglong levelNumber;
            QSet<int> siblings;
            QString sizeText = size.value;
            qulonglong scale = 1;
            if (sizeText.endsWith('K')) { scale = 1024; sizeText.chop(1); }
            else if (sizeText.endsWith('M')) { scale = 1024 * 1024; sizeText.chop(1); }
            bool ok = false;
            const qulonglong amount = sizeText.toULongLong(&ok);
            if (!number(level, levelNumber) || !levelNumber || levelNumber > 255 || !ok || !amount
                || amount > std::numeric_limits<qulonglong>::max() / scale
                || !parseCpuList(sharing.value, siblings) || !siblings.contains(cpu)
                || (type.value != "Data" && type.value != "Instruction" && type.value != "Unified")) {
                cacheError = failed(EINVAL); complete = false; break;
            }
            QList<int> sorted = siblings.values();
            std::sort(sorted.begin(), sorted.end());
            QStringList ids;
            for (int id : sorted) ids.append(QString::number(id));
            const QString kind = QStringLiteral("L%1 %2").arg(levelNumber).arg(type.value);
            const QString key = kind + ':' + ids.join(',');
            const qulonglong bytes = amount * scale;
            if (seen.contains(key)) {
                if (seen.value(key) != bytes) { cacheError = failed(EAGAIN); complete = false; break; }
            } else {
                sharingEntries += siblings.size();
                if (sharingEntries > 65536) { cacheError = failed(EOVERFLOW); complete = false; break; }
                seen.insert(key, bytes);
                const auto geometry = [&](const char *name) -> qulonglong {
                    qlonglong value = 0;
                    return number(readText(prefix + QLatin1String(name), 64), value) ? value : 0;
                };
                result.cpuCaches.append({static_cast<int>(levelNumber), type.value, bytes, siblings,
                    geometry("coherency_line_size"), geometry("ways_of_associativity"), geometry("number_of_sets")});
                auto &total = totals[kind];
                if (bytes > static_cast<qulonglong>(std::numeric_limits<qlonglong>::max())
                    || total.first > static_cast<qulonglong>(std::numeric_limits<qlonglong>::max()) - bytes) {
                    cacheError = failed(EOVERFLOW); complete = false; break;
                }
                total.first += bytes;
                ++total.second;
            }
        }
        if (!complete) break;
    }
    QStringList lines;
    for (auto it = totals.cbegin(); it != totals.cend(); ++it)
        lines.append(QStringLiteral("%1\t%2\t%3").arg(it.key()).arg(it.value().first).arg(it.value().second));
    result.values["caches"] = complete && !lines.isEmpty() ? available(lines.join('\n')) : cacheError;
    result.sources["caches"] = base + "/cpu*/cache/index*/{level,type,size,shared_cpu_list}; online CPUs only";
    if (!complete) result.cpuCaches.clear();
    result.values["cache_topology"] = result.values.value("caches");
    result.sources["cache_topology"] = result.sources.value("caches") + "; geometry from coherency_line_size, "
        "ways_of_associativity and number_of_sets for each cache instance";
    result.values["core_groups"] = topologyComplete ? available(QString()) : topologyError;
    if (topologyComplete) result.cpuGroups = groupCpuTopology(records, result.cpuCaches);
    // Detect observed hotplug during collection rather than publish mixed counts.
    if (readText(base + "/present").value != present.value || readText(base + "/online").value != online.value) {
        for (const char *key : {"logical", "online", "sockets", "cores", "caches", "core_groups", "cache_topology"})
            result.values[QLatin1String(key)] = failed(EAGAIN);
        result.cpuGroups.clear();
        result.cpuCaches.clear();
    }
}

void collectCpuPower(SystemProperties &result)
{
    const QString base = QStringLiteral("/sys/devices/system/cpu");
    CpuPowerInfo &power = result.cpuPower;
    power.scalingSource = base + "/cpu*/cpufreq/{scaling_driver,scaling_governor,energy_performance_preference,cpuinfo_*_freq,base_frequency,scaling_{min,max}_freq}";

    // Keep frequency groups strictly 1-to-1 with hardware core groups (or /online fallback).
    struct CpuBucket {
        int kind = 0;
        QString package;
        QVector<int> cpus;
    };
    QVector<CpuBucket> buckets;
    QVector<int> allOnline;
    if (!result.cpuGroups.isEmpty()) {
        for (const CpuCoreGroup &group : result.cpuGroups) {
            if (group.members.isEmpty()) continue;
            CpuBucket bucket;
            bucket.kind = group.members.constFirst().kind;
            bucket.package = group.members.constFirst().package;
            for (const auto &member : group.members) {
                bucket.cpus.append(member.cpu);
                allOnline.append(member.cpu);
            }
            std::sort(bucket.cpus.begin(), bucket.cpus.end());
            buckets.append(std::move(bucket));
        }
    } else {
        QSet<int> onlineSet;
        const Attribute online = readText(base + "/online");
        if (online.state == ReadState::Available && parseCpuList(online.value, onlineSet)) {
            CpuBucket bucket;
            for (int cpu : onlineSet) {
                bucket.cpus.append(cpu);
                allOnline.append(cpu);
            }
            std::sort(bucket.cpus.begin(), bucket.cpus.end());
            buckets.append(std::move(bucket));
        }
    }
    std::sort(allOnline.begin(), allOnline.end());

    // Aggregate frequency scaling (P-states) within each hardware core group.
    QStringList drivers;
    for (const CpuBucket &bucket : buckets) {
        if (QThread::currentThread()->isInterruptionRequested()) return;
        CpuFrequencyGroup g;
        g.kind = bucket.kind;
        g.package = bucket.package;
        QMap<qulonglong, QSet<int>> maxMap;
        QMap<QPair<qulonglong, qulonglong>, QSet<int>> overrideMap;
        for (int cpu : bucket.cpus) {
            if (QThread::currentThread()->isInterruptionRequested()) return;
            const QString dir = base + QStringLiteral("/cpu%1/cpufreq/").arg(cpu);
            const Attribute drv = readText(dir + "scaling_driver", 128);
            const Attribute gov = readText(dir + "scaling_governor", 128);
            const qulonglong minKhz = readKhz(dir + "cpuinfo_min_freq");
            const qulonglong baseKhz = readKhz(dir + "base_frequency");
            const qulonglong maxKhz = readKhz(dir + "cpuinfo_max_freq");
            const qulonglong policyMinKhz = readKhz(dir + "scaling_min_freq");
            const qulonglong policyMaxKhz = readKhz(dir + "scaling_max_freq");
            if (drv.state != ReadState::Available && gov.state != ReadState::Available && !maxKhz && !minKhz)
                continue;
            g.cpus.insert(cpu);
            if (drv.state == ReadState::Available && !drv.value.isEmpty() && !drivers.contains(drv.value))
                drivers.append(drv.value);
            if (gov.state == ReadState::Available && !gov.value.isEmpty() && !g.governors.contains(gov.value))
                g.governors.append(gov.value);
            const Attribute availGov = readText(dir + "scaling_available_governors", 512);
            if (availGov.state == ReadState::Available) {
                for (const QString &token : availGov.value.split(' ', Qt::SkipEmptyParts))
                    if (!g.availableGovernors.contains(token)) g.availableGovernors.append(token);
            }
            const Attribute epp = readText(dir + "energy_performance_preference", 128);
            if (epp.state == ReadState::Available && !epp.value.isEmpty() && !g.epps.contains(epp.value))
                g.epps.append(epp.value);
            if (minKhz) g.minKhz = g.minKhz ? qMin(g.minKhz, minKhz) : minKhz;
            if (baseKhz) {
                g.baseMinKhz = g.baseMinKhz ? qMin(g.baseMinKhz, baseKhz) : baseKhz;
                g.baseMaxKhz = qMax(g.baseMaxKhz, baseKhz);
            }
            if (maxKhz) {
                g.maxMinKhz = g.maxMinKhz ? qMin(g.maxMinKhz, maxKhz) : maxKhz;
                g.maxMaxKhz = qMax(g.maxMaxKhz, maxKhz);
                maxMap[maxKhz].insert(cpu);
            }
            if (policyMinKhz) g.policyMinKhz = g.policyMinKhz ? qMin(g.policyMinKhz, policyMinKhz) : policyMinKhz;
            if (policyMaxKhz) g.policyMaxKhz = qMax(g.policyMaxKhz, policyMaxKhz);
            if ((policyMinKhz && minKhz && policyMinKhz != minKhz)
                || (policyMaxKhz && maxKhz && policyMaxKhz != maxKhz)) {
                g.policyDiffers = true;
                overrideMap[qMakePair(policyMinKhz, policyMaxKhz)].insert(cpu);
            }
        }
        if (g.cpus.isEmpty()) continue;
        QList<qulonglong> maxKeys = maxMap.keys();
        std::sort(maxKeys.begin(), maxKeys.end(), std::greater<qulonglong>());
        for (qulonglong khz : maxKeys)
            g.maxTiers.append({khz, maxMap.value(khz)});
        for (auto it = overrideMap.cbegin(); it != overrideMap.cend(); ++it)
            g.policyOverrides.append({it.key().first, it.key().second, it.value()});
        power.frequencyGroups.append(std::move(g));
    }
    power.scalingDriver = drivers.join(QStringLiteral(", "));
    power.scalingStatus = !power.frequencyGroups.isEmpty() ? available(QStringLiteral("reported")) : Attribute {};

    // ACPI CPPC metadata across online CPUs.
    QMap<qulonglong, QSet<int>> perfTiers;
    for (int cpu : allOnline) {
        if (QThread::currentThread()->isInterruptionRequested()) return;
        const QString dir = base + QStringLiteral("/cpu%1/acpi_cppc/").arg(cpu);
        bool okHighest = false;
        const qulonglong highest = readUnsigned(dir + "highest_perf", okHighest);
        if (!okHighest || !highest) continue;
        power.cppc.present = true;
        power.cppc.highestPerfMin = power.cppc.highestPerfMin ? qMin(power.cppc.highestPerfMin, highest) : highest;
        power.cppc.highestPerfMax = qMax(power.cppc.highestPerfMax, highest);
        perfTiers[highest].insert(cpu);
        bool ok = false;
        const qulonglong lowFreq = readUnsigned(dir + "lowest_freq", ok);
        if (ok && lowFreq) power.cppc.lowestFreqMhz = power.cppc.lowestFreqMhz ? qMin(power.cppc.lowestFreqMhz, lowFreq) : lowFreq;
        const qulonglong nomFreq = readUnsigned(dir + "nominal_freq", ok);
        if (ok && nomFreq) power.cppc.nominalFreqMhz = qMax(power.cppc.nominalFreqMhz, nomFreq);
        const qulonglong lowPerf = readUnsigned(dir + "lowest_perf", ok);
        if (ok && lowPerf) power.cppc.lowestPerf = power.cppc.lowestPerf ? qMin(power.cppc.lowestPerf, lowPerf) : lowPerf;
        const qulonglong nlPerf = readUnsigned(dir + "lowest_nonlinear_perf", ok);
        if (ok && nlPerf) power.cppc.lowestNonlinearPerf = power.cppc.lowestNonlinearPerf ? qMin(power.cppc.lowestNonlinearPerf, nlPerf) : nlPerf;
        const qulonglong nomPerf = readUnsigned(dir + "nominal_perf", ok);
        if (ok && nomPerf) power.cppc.nominalPerf = qMax(power.cppc.nominalPerf, nomPerf);
        const qulonglong guarPerf = readUnsigned(dir + "guaranteed_perf", ok);
        if (ok && guarPerf) power.cppc.guaranteedPerf = qMax(power.cppc.guaranteedPerf, guarPerf);
    }
    if (power.cppc.present) {
        power.cppc.source = base + "/cpu*/acpi_cppc/{lowest_freq,nominal_freq,*_perf}";
        QList<qulonglong> keys = perfTiers.keys();
        std::sort(keys.begin(), keys.end(), std::greater<qulonglong>());
        for (qulonglong perf : keys)
            power.cppc.ranking.append({perf, perfTiers.value(perf)});
    }

    // Idle states (C-states) from cpuidle driver and first online CPU.
    const Attribute idleDriver = readText(base + "/cpuidle/current_driver", 128);
    if (idleDriver.state == ReadState::Available && !idleDriver.value.isEmpty()
        && idleDriver.value != QLatin1String("none"))
        power.idle.driver = idleDriver.value;
    if (!allOnline.isEmpty()) {
        const QString idleDir = base + QStringLiteral("/cpu%1/cpuidle").arg(allOnline.constFirst());
        const DirectoryNames states = boundedDirectoryNames(idleDir, 64, {QStringLiteral("state*")});
        if (!states.error && !states.names.isEmpty()) {
            QVector<QPair<int, QString>> ordered;
            for (const QString &name : states.names) {
                bool ok = false;
                const int idx = name.mid(5).toInt(&ok);
                if (ok && idx >= 0) ordered.append({idx, name});
            }
            std::sort(ordered.begin(), ordered.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
            for (const auto &entry : ordered) {
                if (QThread::currentThread()->isInterruptionRequested()) return;
                const QString prefix = idleDir + '/' + entry.second + '/';
                const Attribute name = readText(prefix + "name", 128);
                if (name.state != ReadState::Available || name.value.isEmpty()) continue;
                CpuIdleState state;
                state.name = name.value;
                const Attribute desc = readText(prefix + "desc", 256);
                if (desc.state == ReadState::Available) state.description = desc.value;
                bool ok = false;
                state.latencyUs = readUnsigned(prefix + "latency", ok);
                state.residencyUs = readUnsigned(prefix + "residency", ok);
                const Attribute dis = readText(prefix + "disable", 16);
                state.disabled = dis.state == ReadState::Available && dis.value == QLatin1String("1");
                power.idle.states.append(std::move(state));
            }
            if (!power.idle.states.isEmpty() || !power.idle.driver.isEmpty()) {
                power.idle.present = true;
                power.idle.source = base + "/cpuidle/current_driver; " + idleDir + "/state*/{name,desc,latency,residency,disable}";
            }
        }
    }
}

void collectCpuVulnerabilities(SystemProperties &result)
{
    const QString root = QStringLiteral("/sys/devices/system/cpu/vulnerabilities");
    result.cpuVulnerabilities.source = root + "/*";
    const DirectoryNames entries = boundedDirectoryNames(root, 128);
    if (entries.error) {
        result.cpuVulnerabilities.status = failed(entries.error);
        return;
    }
    if (entries.names.isEmpty()) return;
    for (const QString &name : entries.names) {
        if (QThread::currentThread()->isInterruptionRequested()) {
            result.cpuVulnerabilities.entries.clear();
            result.cpuVulnerabilities.status = failed(ECANCELED);
            return;
        }
        const Attribute text = readText(root + '/' + name, 1024);
        if (text.state != ReadState::Available) continue;
        result.cpuVulnerabilities.entries.append(parseCpuVulnerability(name, text.value));
    }
    if (!result.cpuVulnerabilities.entries.isEmpty())
        result.cpuVulnerabilities.status = available(QString::number(result.cpuVulnerabilities.entries.size()));
}

void collectNumaTopology(SystemProperties &result)
{
    const QString root = QStringLiteral("/sys/devices/system/node");
    const Attribute online = readText(root + "/online", 256);
    QSet<int> nodes;
    if (online.state != ReadState::Available || !parseCpuList(online.value, nodes) || nodes.size() <= 1)
        return;
    QList<int> sorted = nodes.values();
    std::sort(sorted.begin(), sorted.end());
    for (int id : sorted) {
        if (QThread::currentThread()->isInterruptionRequested()) {
            result.numaNodes.clear();
            return;
        }
        const QString dir = root + QStringLiteral("/node%1/").arg(id);
        NumaNodeInfo node;
        node.id = id;
        const Attribute cpus = readText(dir + "cpulist", 256);
        if (cpus.state == ReadState::Available) node.cpuList = cpus.value;
        const Attribute meminfo = readText(dir + "meminfo", 65536);
        if (meminfo.state == ReadState::Available) {
            for (const QString &line : meminfo.value.split('\n')) {
                const int idx = line.indexOf(QLatin1String("MemTotal:"));
                if (idx < 0) continue;
                const QStringList parts = line.mid(idx + 9).simplified().split(' ');
                qulonglong kib = 0;
                if (parts.size() == 2 && parts.at(1) == QLatin1String("kB")
                    && unsignedDecimal(parts.at(0), kib)
                    && kib <= std::numeric_limits<qulonglong>::max() / 1024)
                    node.memTotalBytes = kib * 1024;
                break;
            }
        }
        result.numaNodes.append(std::move(node));
    }
    result.sources["numa"] = root + "/online and node*/{cpulist,meminfo}";
}

CpuSmbiosSockets collectCpuSmbiosSockets()
{
    CpuSmbiosSockets result;
    const QString root = QStringLiteral("/sys/firmware/dmi/entries");
    result.source = root + "/4-*/raw: SMBIOS Type 4 processor socket, external clock, max speed and voltage";
    const DirectoryNames entries = boundedDirectoryNames(root, 64, {QStringLiteral("4-*")});
    if (entries.error) {
        result.status = failed(entries.error);
        return result;
    }
    if (entries.names.isEmpty()) return result;
    for (const QString &entry : entries.names) {
        if (QThread::currentThread()->isInterruptionRequested()) {
            result.records.clear();
            result.status = failed(ECANCELED);
            return result;
        }
        QByteArray raw;
        const Attribute status = readSystemBytes(root + '/' + entry + "/raw", 4096, raw);
        if (status.state != ReadState::Available) {
            result.status = status;
            return result;
        }
        CpuSmbiosSocket socket;
        if (parseCpuSmbiosSocket(raw, socket))
            result.records.append(std::move(socket));
    }
    if (!result.records.isEmpty())
        result.status = available(QString::number(result.records.size()));
    return result;
}
} // namespace SystemInternal

Attribute parseCpuInstructionSets(const QString &cpuinfo)
{
    using namespace SystemInternal;

    // Reuse the bounded /proc/cpuinfo snapshot, never claim a union of features
    // is supported on every CPU. Preserve kernel tokens, including non-ISA flags.
    if (cpuinfo.size() > 4 * 1024 * 1024) return failed(EOVERFLOW);
    QMap<int, QString> processors;
    QHash<QString, QString> record;
    Attribute error;
    bool complete = true;
    const auto commit = [&] {
        if (!record.contains("processor")) return;
        bool ok = false;
        const int id = record.value("processor").toInt(&ok);
        if (!ok || id < 0 || processors.contains(id)) { error = failed(EINVAL); complete = false; return; }
        if (processors.size() >= 4096) { error = failed(EOVERFLOW); complete = false; return; }
        QString features;
        for (const char *key : {"flags", "Features", "isa"}) {
            if (!record.value(QLatin1String(key)).isEmpty()) {
                features = record.value(QLatin1String(key)).simplified();
                break;
            }
        }
        if (features.isEmpty()) { complete = false; return; }
        QStringList tokens = features.split(' ', Qt::SkipEmptyParts);
        if (tokens.size() > 4096) { error = failed(EOVERFLOW); complete = false; return; }
        tokens.removeDuplicates();
        tokens.sort(Qt::CaseSensitive);
        processors.insert(id, tokens.join(' '));
    };
    for (const QString &line : cpuinfo.split('\n')) {
        if (QThread::currentThread()->isInterruptionRequested()) return failed(ECANCELED);
        if (line.trimmed().isEmpty()) { commit(); record.clear(); continue; }
        const int colon = line.indexOf(':');
        if (colon < 0) continue;
        const QString key = line.left(colon).trimmed();
        if (key == "processor" || key == "flags" || key == "Features" || key == "isa")
            record.insert(key, line.mid(colon + 1).trimmed());
    }
    commit();
    if (!complete) return error;
    if (processors.isEmpty()) return {};
    QMap<QString, QStringList> groups;
    for (auto it = processors.cbegin(); it != processors.cend(); ++it)
        groups[it.value()].append(QString::number(it.key()));
    QStringList lines;
    for (auto it = groups.cbegin(); it != groups.cend(); ++it)
        lines.append(it.value().join(", ") + '\t' + it.key());
    return available(lines.join('\n'));
}

QHash<QString, Attribute> parseCpuExtraInfo(const QString &cpuinfo)
{
    using namespace SystemInternal;

    QHash<QString, Attribute> result;
    if (cpuinfo.size() > 4 * 1024 * 1024) return result;
    QString vendor, addrSizes, clflush;
    for (const QString &line : cpuinfo.split('\n')) {
        const int colon = line.indexOf(':');
        if (colon < 0) continue;
        const QString key = line.left(colon).trimmed();
        const QString val = line.mid(colon + 1).trimmed();
        if (val.isEmpty()) continue;
        if (vendor.isEmpty() && key == QLatin1String("vendor_id")) vendor = val;
        else if (addrSizes.isEmpty() && key == QLatin1String("address sizes")) addrSizes = val;
        else if (clflush.isEmpty() && key == QLatin1String("clflush size")) clflush = val;
        if (!vendor.isEmpty() && !addrSizes.isEmpty() && !clflush.isEmpty()) break;
    }
    if (!vendor.isEmpty()) result.insert(QStringLiteral("cpu_vendor"), available(vendor));
    if (!addrSizes.isEmpty()) result.insert(QStringLiteral("cpu_address_sizes"), available(addrSizes));
    if (!clflush.isEmpty()) {
        qulonglong bytes = 0;
        if (unsignedDecimal(clflush, bytes) && bytes > 0 && bytes <= 4096)
            result.insert(QStringLiteral("cpu_clflush"), available(QString::number(bytes)));
    }
    return result;
}

CpuVulnerability parseCpuVulnerability(const QString &id, const QString &text)
{
    CpuVulnerability entry;
    entry.id = id;
    entry.status = text.trimmed();
    if (entry.status.startsWith(QLatin1String("Not affected"), Qt::CaseInsensitive))
        entry.state = CpuVulnerability::State::NotAffected;
    else if (entry.status.startsWith(QLatin1String("Mitigation:"), Qt::CaseInsensitive))
        entry.state = CpuVulnerability::State::Mitigated;
    else if (entry.status.startsWith(QLatin1String("Vulnerable"), Qt::CaseInsensitive))
        entry.state = CpuVulnerability::State::Vulnerable;
    else
        entry.state = CpuVulnerability::State::Unknown;
    return entry;
}

bool parseCpuSmbiosSocket(const QByteArray &raw, CpuSmbiosSocket &socket)
{
    const auto byte = [&](qsizetype index) { return static_cast<unsigned char>(raw.at(index)); };
    if (raw.size() < 0x1c || byte(0) != 4) return false;
    const int length = byte(1);
    if (length < 0x1a || length + 2 > raw.size()) return false;
    const auto end = raw.indexOf(QByteArray(2, '\0'), length);
    if (end < 0) return false;
    // Skip unpopulated sockets (SMBIOS Type 4 offset 0x18 bit 6 = CPU Socket Populated).
    if ((byte(0x18) & 0x40u) == 0) return false;
    const auto strings = raw.mid(length, end - length).split('\0');
    const int idx = byte(0x04);
    if (idx > 0 && idx <= strings.size())
        socket.designation = QString::fromLatin1(strings.at(idx - 1).left(128)).simplified();
    const unsigned voltageByte = byte(0x11);
    if (voltageByte & 0x80u) {
        const unsigned tenths = voltageByte & 0x7fu;
        if (tenths > 0) socket.voltage = static_cast<double>(tenths) / 10.0;
    }
    socket.externalClockMhz = static_cast<int>(byte(0x12) | (byte(0x13) << 8));
    socket.maxSpeedMhz = static_cast<int>(byte(0x14) | (byte(0x15) << 8));
    socket.currentSpeedMhz = static_cast<int>(byte(0x16) | (byte(0x17) << 8));
    return !socket.designation.isEmpty() || socket.externalClockMhz > 0
        || socket.maxSpeedMhz > 0 || socket.voltage > 0.0;
}

bool parseCpuList(const QString &text, QSet<int> &cpus)
{
    QSet<int> parsed;
    for (const QString &range : text.split(',')) {
        const QStringList limits = range.trimmed().split('-');
        bool firstOk = false, lastOk = false;
        const int first = limits.value(0).toInt(&firstOk);
        const int last = limits.size() == 1 ? first : limits.value(1).toInt(&lastOk);
        if (!firstOk || (limits.size() != 1 && !lastOk) || limits.size() > 2
            || first < 0 || last < first || last > 1048575 || last - first >= 4096) return false;
        for (int cpu = first; cpu <= last; ++cpu) parsed.insert(cpu);
        if (parsed.size() > 4096) return false;
    }
    if (parsed.isEmpty()) return false;
    cpus = std::move(parsed);
    return true;
}
