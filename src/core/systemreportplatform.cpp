#include "systemreport.h"
#include "commonproperties.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QLocale>
#include <algorithm>
#include <limits>

namespace {
struct Text { Q_DECLARE_TR_FUNCTIONS(SystemDialog) };
}

static SystemFields motherboardFields()
{
    return {{"manufacturer", Text::tr("System manufacturer")},
        {"model", Text::tr("System model")},
        {"board_vendor", Text::tr("Motherboard manufacturer")},
        {"board_model", Text::tr("Motherboard model")},
        {"firmware", Text::tr("Firmware version")},
        {"firmware_date", Text::tr("Firmware date (reported)")},
        {"tpm_kernel", Text::tr("TPM detected by Linux")},
        {"tpm_firmware", Text::tr("TPM reported by firmware")}};
}

QString systemOsValue(const SystemProperties &snapshot, const QString &key, const Attribute &value)
{
    if (key == "virtualization" && value.state == ReadState::Unavailable)
        return Text::tr("Unknown (no hypervisor identity reported)");
    if (key == "gpu_rebar") {
        if (snapshot.gpuRebarStatus.state != ReadState::Available)
            return propertyReadValue(snapshot.gpuRebarStatus);
        if (snapshot.gpuRebar.isEmpty()) return Text::tr("No PCI display controller reported");
        const auto size = [](const Attribute &value) {
            if (value.state != ReadState::Available) return propertyReadValue(value);
            const qulonglong bytes = value.value.toULongLong();
            if (bytes <= static_cast<qulonglong>(std::numeric_limits<qlonglong>::max()))
                return QLocale().formattedDataSize(static_cast<qlonglong>(bytes), 0, QLocale::DataSizeIecFormat);
            return Text::tr("%1 bytes").arg(QLocale().toString(bytes));
        };
        QStringList devices;
        for (const GpuResizableBar &gpu : snapshot.gpuRebar) {
            QStringList lines {Text::tr("GPU [%1]").arg(gpu.pciAddress)};
            if (gpu.status.state == ReadState::Unavailable) lines.append(Text::tr("Capability: Not exposed by kernel"));
            else if (gpu.status.state != ReadState::Available) lines.append(propertyReadValue(gpu.status));
            else {
                lines.append(Text::tr("Capability: Supported"));
                QList<int> bars = gpu.supportedSizes.keys();
                std::sort(bars.begin(), bars.end());
                for (int bar : bars) {
                    const Attribute bitmap = gpu.supportedSizes.value(bar);
                    QString supported = propertyReadValue(bitmap);
                    if (bitmap.state == ReadState::Available) {
                        const qulonglong bits = bitmap.value.toULongLong(nullptr, 16);
                        QStringList sizes;
                        for (int bit = 0; bit < 44; ++bit)
                            if (bits & (1ULL << bit)) sizes.append(size({ReadState::Available, QString::number(1ULL << (bit + 20)), 0}));
                        supported = sizes.join(", ");
                    }
                    lines.append(Text::tr("BAR %1 — Current allocation: %2; supported sizes: %3")
                        .arg(bar).arg(size(gpu.currentSizes.value(bar)), supported));
                }
            }
            lines.append(Text::tr("BIOS setting: Unknown"));
            devices.append(lines.join('\n'));
        }
        return devices.join("\n\n");
    }

    if (value.state != ReadState::Available)
        return key == "secure_boot" ? administrativeReadValue(value) : propertyReadValue(value);
    if (key == "secure_boot") return value.value == "enabled" ? Text::tr("Enabled") : Text::tr("Disabled");
    if (key == "boot")
        return value.value == "uefi" ? Text::tr("UEFI")
            : Text::tr("UEFI not exposed (legacy boot or restricted environment)");
    if (key == "virtualization") return Text::tr("Reported hypervisor: %1").arg(value.value);
    if (key == "uptime") {
        const qulonglong seconds = value.value.toULongLong();
        return Text::tr("%1 days, %2 hours, %3 minutes").arg(seconds / 86400).arg(seconds / 3600 % 24).arg(seconds / 60 % 60);
    }
    return value.value;
}

QString systemMokText(const SystemProperties &snapshot)
{
    const MokCertificates &mok = snapshot.mok;
    if (mok.status.state != ReadState::Available) return administrativeReadValue(mok.status);
    QStringList certificates;
    const auto known = [](const QString &text) { return text.isEmpty() ? Text::tr("Unavailable") : text; };
    for (const MokCertificate &certificate : mok.certificates)
        certificates.append(Text::tr("Owner: %1\nIssuer: %2\nExpires: %3")
            .arg(known(certificate.subject), known(certificate.issuer), known(certificate.expires)));
    if (certificates.isEmpty()) certificates.append(Text::tr("No X.509 certificates in the exposed MOK list"));
    if (mok.otherSignatures) certificates.append(systemMokOmitted(mok.otherSignatures));
    return certificates.join("\n\n");
}

QStringList systemPageTitles()
{
    return {Text::tr("Operating System"), Text::tr("Motherboard"), Text::tr("Processor"),
            Text::tr("Power and Clocks"), Text::tr("RAM"), Text::tr("DMI")};
}
SystemFields systemFields(SystemPage page)
{
    switch (page) {
    case SystemPage::OperatingSystem: return {
        {"hostname", Text::tr("Hostname")},
        {"os", Text::tr("Linux distribution")},
        {"architecture", Text::tr("Kernel architecture")},
        {"kernel", Text::tr("Kernel version")},
        {"build", Text::tr("Kernel build")},
        {"boot", Text::tr("Boot mode")},
        {"secure_boot", Text::tr("Secure Boot")},
        {"virtualization", Text::tr("Virtualization environment")},
        {"uptime", Text::tr("Uptime")},
        {"gpu_rebar", Text::tr("Resizable BAR (GPU)")}};
    case SystemPage::Motherboard: return motherboardFields();
    case SystemPage::Processor: return {
        {"cpu", Text::tr("CPU model(s)")},
        {"cpu_family", Text::tr("CPU family")},
        {"cpu_model_id", Text::tr("Model ID")},
        {"cpu_stepping", Text::tr("Stepping")},
        {"cpu_microcode", Text::tr("Loaded microcode revision")},
        {"sockets", Text::tr("Sockets")},
        {"cores", Text::tr("Physical cores")},
        {"logical", Text::tr("Logical CPUs")},
        {"smt", Text::tr("SMT/HT")},
        {"instruction_sets", Text::tr("Instruction sets / CPU features")},
        {"core_groups", Text::tr("Core groups (online CPUs)")},
        {"cache_topology", Text::tr("Cache hierarchy (online CPUs)")}};
    case SystemPage::PowerAndClocks: return {};
    case SystemPage::Ram: return {{"physical_memory", Text::tr("Physical RAM")},
        {"memory", Text::tr("Usable RAM")}};
    case SystemPage::Dmi: return {};
    }
    return {};
}
QString systemFieldCaption(SystemPage page, const QString &key)
{
    for (const auto &field : systemFields(page)) if (field.first == key) return field.second;
    return {};
}

SystemCertificateReport systemCertificateReport(const MokCertificate &certificate, int index, int count)
{
    const auto known = [](const QString &text) { return text.isEmpty() ? Text::tr("Unavailable") : text; };
    const QString owner = certificate.subjectDisplay.isEmpty() ? certificate.subject : certificate.subjectDisplay;
    const QString issuer = !certificate.subject.isEmpty() && certificate.subject == certificate.issuer
        ? Text::tr("Same as owner")
        : (certificate.issuerDisplay.isEmpty() ? certificate.issuer : certificate.issuerDisplay);
    const QDateTime expires = QDateTime::fromString(certificate.expires, Qt::ISODate);
    const QString date = expires.isValid()
        ? Text::tr("%1 UTC").arg(QLocale().toString(expires.toUTC(), "d MMM yyyy, HH:mm:ss")) : known(certificate.expires);
    return {count == 1 ? Text::tr("MOK Certificate") : Text::tr("MOK Certificate %1").arg(index),
        {{Text::tr("Owner:"), known(owner)},
        {Text::tr("Issuer:"), known(issuer)},
        {Text::tr("Expires:"), date}}};
}

QString systemMotherboardValue(const QString &key, const Attribute &value)
{
    if (value.state == ReadState::Available) return value.value;
    return key == "tpm_firmware" ? administrativeReadValue(value) : propertyReadValue(value);
}

namespace {
bool isDmiPlaceholder(const QString &text)
{
    const QString lower = text.trimmed().toLower();
    if (lower.isEmpty()) return true;
    static const QStringList placeholders {
        QStringLiteral("default string"),
        QStringLiteral("to be filled by o.e.m."),
        QStringLiteral("not specified"),
        QStringLiteral("not provided"),
        QStringLiteral("not applicable"),
        QStringLiteral("none"),
        QStringLiteral("unknown"),
        QStringLiteral("n/a"),
        QStringLiteral("o.e.m."),
        QStringLiteral("system version"),
        QStringLiteral("system product name"),
        QStringLiteral("system manufacturer"),
        QStringLiteral("base board version"),
        QStringLiteral("type1productconfigid")
    };
    return placeholders.contains(lower);
}

QString availableText(const SystemProperties &snapshot, const QString &key)
{
    const Attribute attr = snapshot.values.value(key);
    return attr.state == ReadState::Available ? attr.value.trimmed() : QString();
}
} // namespace

QString systemSystemSummary(const SystemProperties &snapshot)
{
    QStringList parts;
    const QString vendor = availableText(snapshot, QStringLiteral("manufacturer"));
    const QString model = availableText(snapshot, QStringLiteral("model"));
    const QString version = availableText(snapshot, QStringLiteral("product_version"));
    if (!vendor.isEmpty()) parts.append(vendor);
    if (!model.isEmpty() && model.compare(vendor, Qt::CaseInsensitive) != 0) parts.append(model);
    if (!isDmiPlaceholder(version)
        && !model.contains(version, Qt::CaseInsensitive)
        && version.compare(vendor, Qt::CaseInsensitive) != 0) {
        parts.append(version);
    }
    return parts.isEmpty() ? Text::tr("Unavailable") : parts.join(QStringLiteral(" · "));
}

QString systemSystemDetails(const SystemProperties &snapshot)
{
    QStringList lines;
    const QString family = availableText(snapshot, QStringLiteral("product_family"));
    if (!isDmiPlaceholder(family))
        lines.append(Text::tr("Product family: %1").arg(family));
    const QString sku = availableText(snapshot, QStringLiteral("product_sku"));
    if (!isDmiPlaceholder(sku))
        lines.append(Text::tr("SKU: %1").arg(sku));
    return lines.join('\n');
}

QString systemChassisSummary(const SystemProperties &snapshot)
{
    const QString raw = availableText(snapshot, QStringLiteral("chassis_type"));
    if (raw.isEmpty()) return {};
    bool ok = false;
    const int code = raw.toInt(&ok);
    if (!ok) return {};
    return decodeChassisType(code);
}

QString systemBoardSummary(const SystemProperties &snapshot)
{
    QStringList parts;
    const QString vendor = availableText(snapshot, QStringLiteral("board_vendor"));
    const QString model = availableText(snapshot, QStringLiteral("board_model"));
    const QString version = availableText(snapshot, QStringLiteral("board_version"));
    if (!vendor.isEmpty()) parts.append(vendor);
    if (!model.isEmpty() && model.compare(vendor, Qt::CaseInsensitive) != 0) parts.append(model);
    if (!isDmiPlaceholder(version) && !model.contains(version, Qt::CaseInsensitive)) {
        const bool prefixed = version.startsWith(QLatin1String("rev"), Qt::CaseInsensitive)
            || version.startsWith(QLatin1String("v"), Qt::CaseInsensitive);
        parts.append(prefixed ? version : Text::tr("Rev %1").arg(version));
    }
    return parts.isEmpty() ? Text::tr("Unavailable") : parts.join(QStringLiteral(" · "));
}

QString systemFirmwareSummary(const SystemProperties &snapshot)
{
    QStringList parts;
    const QString vendor = availableText(snapshot, QStringLiteral("firmware_vendor"));
    const QString version = availableText(snapshot, QStringLiteral("firmware"));
    const QString release = availableText(snapshot, QStringLiteral("firmware_release"));
    const QString date = availableText(snapshot, QStringLiteral("firmware_date"));
    if (!vendor.isEmpty()) parts.append(vendor);
    if (!version.isEmpty()) {
        if (!release.isEmpty() && !version.contains(release, Qt::CaseInsensitive))
            parts.append(QStringLiteral("%1 (%2)").arg(version, release));
        else
            parts.append(version);
    } else if (!release.isEmpty()) {
        parts.append(release);
    }
    if (!date.isEmpty()) parts.append(date);
    return parts.isEmpty() ? Text::tr("Unavailable") : parts.join(QStringLiteral(" · "));
}

QString systemFirmwarePlatformSummary(const SystemProperties &snapshot)
{
    QStringList parts;
    const Attribute boot = snapshot.values.value(QStringLiteral("boot"));
    const QString efiBits = availableText(snapshot, QStringLiteral("efi_bits"));
    if (boot.state == ReadState::Available) {
        if (boot.value == QLatin1String("uefi")) {
            parts.append(!efiBits.isEmpty()
                ? Text::tr("%1-bit UEFI").arg(efiBits)
                : Text::tr("UEFI"));
        } else {
            parts.append(Text::tr("Legacy BIOS (UEFI not exposed)"));
        }
    }
    const QString ec = availableText(snapshot, QStringLiteral("ec_firmware_release"));
    if (!ec.isEmpty())
        parts.append(Text::tr("EC firmware %1").arg(ec));
    const QString rom = availableText(snapshot, QStringLiteral("firmware_rom_bytes"));
    if (!rom.isEmpty()) {
        bool ok = false;
        const qulonglong bytes = rom.toULongLong(&ok);
        if (ok && bytes > 0 && bytes <= static_cast<qulonglong>(std::numeric_limits<qlonglong>::max())) {
            parts.append(Text::tr("%1 flash ROM")
                .arg(QLocale().formattedDataSize(static_cast<qlonglong>(bytes), 0, QLocale::DataSizeIecFormat)));
        }
    }
    return parts.join(QStringLiteral(" · "));
}

QString systemIommuSummary(const SystemProperties &snapshot)
{
    const PlatformCapabilities &p = snapshot.platform;
    if (!p.iommuProbed) return {};
    if (p.iommuGroupCount > 0 || !p.iommuUnits.isEmpty()) {
        QStringList parts {Text::tr("Active")};
        if (!p.iommuUnits.isEmpty()) {
            const int n = p.iommuUnits.size();
            parts.append(n == 1 ? Text::tr("1 unit") : Text::tr("%1 units").arg(n));
        }
        if (p.iommuGroupCount > 0) {
            parts.append(p.iommuGroupCount == 1
                ? Text::tr("1 group")
                : Text::tr("%1 groups").arg(p.iommuGroupCount));
        }
        return parts.join(QStringLiteral(" · "));
    }
    return Text::tr("Inactive (no IOMMU groups exposed)");
}

QString systemIommuDetails(const SystemProperties &snapshot)
{
    const PlatformCapabilities &p = snapshot.platform;
    if (p.iommuUnits.isEmpty()) return {};
    return Text::tr("Hardware units: %1").arg(p.iommuUnits.join(QStringLiteral(", ")));
}

QString systemSleepStatesSummary(const SystemProperties &snapshot)
{
    const PlatformCapabilities &p = snapshot.platform;
    QStringList parts;
    if (!p.activeMemSleep.isEmpty()) {
        QString label = p.activeMemSleep;
        if (p.activeMemSleep == QLatin1String("s2idle")) label = Text::tr("s2idle (Modern Standby)");
        else if (p.activeMemSleep == QLatin1String("deep")) label = Text::tr("deep (S3)");
        else if (p.activeMemSleep == QLatin1String("shallow")) label = Text::tr("shallow (S1)");
        parts.append(Text::tr("Suspend: %1").arg(label));
    } else if (p.powerStates.contains(QLatin1String("mem"))) {
        parts.append(Text::tr("Suspend: mem"));
    } else if (p.powerStates.contains(QLatin1String("freeze"))) {
        parts.append(Text::tr("Suspend: freeze"));
    }
    if (p.powerStates.contains(QLatin1String("disk")) && !p.activeDiskMode.isEmpty())
        parts.append(Text::tr("Hibernate: disk"));
    return parts.join(QStringLiteral(" · "));
}

QString systemSleepStatesDetails(const SystemProperties &snapshot)
{
    const PlatformCapabilities &p = snapshot.platform;
    QStringList lines;
    if (p.availableMemSleep.size() > 1)
        lines.append(Text::tr("Available suspend modes: %1").arg(p.availableMemSleep.join(QStringLiteral(", "))));
    if (!p.activeDiskMode.isEmpty())
        lines.append(Text::tr("Hibernate mode: %1").arg(p.activeDiskMode));
    if (!p.powerStates.isEmpty())
        lines.append(Text::tr("Kernel power states: %1").arg(p.powerStates.join(QStringLiteral(", "))));
    return lines.join('\n');
}

QString systemPlatformProfileSummary(const SystemProperties &snapshot)
{
    return snapshot.platform.platformProfile;
}

QString systemPlatformProfileDetails(const SystemProperties &snapshot)
{
    if (snapshot.platform.platformProfileChoices.isEmpty()) return {};
    return Text::tr("Available profiles: %1")
        .arg(snapshot.platform.platformProfileChoices.join(QStringLiteral(", ")));
}

QString systemKernelSummary(const SystemProperties &snapshot)
{
    const Attribute kernel = snapshot.values.value(QStringLiteral("kernel"));
    const Attribute arch = snapshot.values.value(QStringLiteral("architecture"));
    if (kernel.state != ReadState::Available && arch.state != ReadState::Available)
        return propertyReadValue(kernel);
    QStringList parts;
    if (kernel.state == ReadState::Available && !kernel.value.isEmpty()) parts.append(kernel.value);
    if (arch.state == ReadState::Available && !arch.value.isEmpty()) parts.append(arch.value);
    return parts.isEmpty() ? Text::tr("Unavailable") : parts.join(QStringLiteral(" · "));
}

QString systemBootTrustSummary(const SystemProperties &snapshot)
{
    QStringList parts;
    const Attribute boot = snapshot.values.value(QStringLiteral("boot"));
    const QString efiBits = availableText(snapshot, QStringLiteral("efi_bits"));
    if (boot.state == ReadState::Available && boot.value == QLatin1String("uefi")) {
        parts.append(!efiBits.isEmpty() ? Text::tr("UEFI (%1-bit)").arg(efiBits) : Text::tr("UEFI"));
    } else if (boot.state != ReadState::Unavailable || boot.error) {
        parts.append(systemOsValue(snapshot, QStringLiteral("boot"), boot));
    }
    const Attribute sb = snapshot.values.value(QStringLiteral("secure_boot"));
    if (sb.state != ReadState::Unavailable || sb.error || boot.value == QLatin1String("uefi")) {
        parts.append(Text::tr("Secure Boot: %1").arg(systemOsValue(snapshot, QStringLiteral("secure_boot"), sb)));
    }
    if (!snapshot.platform.lockdown.isEmpty())
        parts.append(Text::tr("Lockdown: %1").arg(snapshot.platform.lockdown));
    return parts.isEmpty() ? Text::tr("Unavailable") : parts.join(QStringLiteral(" · "));
}

QString systemClocksourceSummary(const SystemProperties &snapshot)
{
    return snapshot.platform.clocksource;
}

QString systemClocksourceDetails(const SystemProperties &snapshot)
{
    if (snapshot.platform.availableClocksources.isEmpty()) return {};
    return Text::tr("Available clocksources: %1")
        .arg(snapshot.platform.availableClocksources.join(QStringLiteral(", ")));
}
QString systemMokOmitted(int count)
{
    return Text::tr("%1 non-certificate signatures omitted").arg(count);
}
QString systemInformationTitle() { return Text::tr("System Information"); }
QString systemCollectingText() { return Text::tr("Collecting…"); }

QString systemMokTitle() { return Text::tr("MOK certificates"); }
