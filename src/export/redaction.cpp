#include "internal.h"

#include <algorithm>
#include <utility>

namespace {
bool isGenericSecretPlaceholder(const QString &s)
{
    const QString t = s.trimmed();
    if (t.size() < 3) return true;
    return t.compare(QLatin1String("localhost"), Qt::CaseInsensitive) == 0
        || t.compare(QLatin1String("localhost.localdomain"), Qt::CaseInsensitive) == 0
        || t.compare(QLatin1String("None"), Qt::CaseInsensitive) == 0
        || t.compare(QLatin1String("Unknown"), Qt::CaseInsensitive) == 0
        || t.compare(QLatin1String("Not Available"), Qt::CaseInsensitive) == 0
        || t.compare(QLatin1String("Not Specified"), Qt::CaseInsensitive) == 0
        || t.compare(QLatin1String("Default string"), Qt::CaseInsensitive) == 0
        || t.compare(QLatin1String("To Be Filled By O.E.M."), Qt::CaseInsensitive) == 0
        || t.compare(QLatin1String("SerialNumber"), Qt::CaseInsensitive) == 0
        || t.compare(QLatin1String("Serial Number"), Qt::CaseInsensitive) == 0;
}

QStringList collectKnownSecrets(const SystemProperties &sys, const TreeExportSnapshot &tree)
{
    QStringList raw;
    const auto addSecret = [&](const QString &value) {
        const QString v = value.trimmed();
        if (!isGenericSecretPlaceholder(v) && !raw.contains(v))
            raw.append(v);
    };
    const Attribute hostname = sys.values.value(QStringLiteral("hostname"));
    if (hostname.state == ReadState::Available)
        addSecret(hostname.value);
    for (const TreeExportRow &row : tree.rows) {
        if (!row.computer) continue;
        const QString host = row.label.trimmed();
        if (host.compare(QLatin1String("This computer"), Qt::CaseInsensitive) != 0
            && host.compare(ReportInternal::trExport("This computer"), Qt::CaseInsensitive) != 0)
            addSecret(host);
    }
    for (const SmbiosRecord &rec : sys.dmi.records) {
        for (const QString &sensitive : rec.sensitiveValues)
            addSecret(sensitive);
    }
    std::sort(raw.begin(), raw.end(), [](const QString &a, const QString &b) {
        return a.size() > b.size();
    });
    return raw;
}
} // namespace

namespace ReportInternal {
ReportRedactor::ReportRedactor(const QStringList &secrets)
{
    secretPatterns_.reserve(secrets.size());
    for (const QString &secret : secrets) {
        if (isGenericSecretPlaceholder(secret)) continue;
        QRegularExpression re(QStringLiteral("(?<![A-Za-z0-9_])%1(?![A-Za-z0-9_])")
                                  .arg(QRegularExpression::escape(secret)),
                              QRegularExpression::CaseInsensitiveOption);
        re.optimize();
        secretPatterns_.append(std::move(re));
    }
}

ReportRedactor::ReportRedactor(const SystemProperties &sys, const TreeExportSnapshot &tree)
    : ReportRedactor(collectKnownSecrets(sys, tree))
{
}

QString ReportRedactor::redact(const QString &text) const
{
    if (text.isEmpty())
        return text;
    QString out = text;

    // 1. Exact known secrets (hostname, structured SMBIOS serials).
    for (const QRegularExpression &re : secretPatterns_)
        out.replace(re, QStringLiteral("[redacted]"));

    // 2. MAC addresses (colon- or hyphen-separated 6 octets; never matches PCI BDF or HH:MM:SS).
    static const QRegularExpression macColonRe(
        QStringLiteral("(?<![0-9A-Fa-f:])(?:[0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}(?![0-9A-Fa-f:])"));
    static const QRegularExpression macHyphenRe(
        QStringLiteral("(?<![0-9A-Fa-f-])(?:[0-9A-Fa-f]{2}-){5}[0-9A-Fa-f]{2}(?![0-9A-Fa-f-])"));
    out.replace(macColonRe, QStringLiteral("XX:XX:XX:XX:XX:XX"));
    out.replace(macHyphenRe, QStringLiteral("XX:XX:XX:XX:XX:XX"));

    // 3. Systemd predictable MAC-derived USB interface names (enx<12hex>, wlx<12hex>).
    static const QRegularExpression enxRe(QStringLiteral("\\b(enx|wlx)[0-9A-Fa-f]{12}\\b"));
    out.replace(enxRe, QStringLiteral("\\1XXXXXXXXXXXX"));

    // 4. Standard UUIDs.
    static const QRegularExpression uuidRe(
        QStringLiteral("\\b[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}\\b"));
    out.replace(uuidRe, QStringLiteral("[redacted]"));

    return out;
}

QString treeRowLabel(const TreeExportRow &row, bool redact, const ReportRedactor &redactor)
{
    if (redact && row.computer)
        return treeExportLine(trExport("This computer"));
    const QString label = treeExportLine(row.label);
    return redact ? redactor.redact(label) : label;
}
} // namespace ReportInternal

bool isPublicMokCertificate(const MokCertificate &cert)
{
    static const QStringList kPublicVendors {
        QStringLiteral("Microsoft"),
        QStringLiteral("Fedora"),
        QStringLiteral("Red Hat"),
        QStringLiteral("Canonical"),
        QStringLiteral("Ubuntu"),
        QStringLiteral("Debian"),
        QStringLiteral("SUSE"),
        QStringLiteral("openSUSE"),
        QStringLiteral("Arch Linux"),
        QStringLiteral("CentOS"),
        QStringLiteral("Rocky Linux"),
        QStringLiteral("AlmaLinux"),
        QStringLiteral("Oracle"),
        QStringLiteral("Shim"),
        QStringLiteral("UEFI CA"),
        QStringLiteral("Secure Boot"),
        QStringLiteral("Intel"),
        QStringLiteral("AMD"),
        QStringLiteral("NVIDIA"),
        QStringLiteral("Hewlett-Packard"),
        QStringLiteral("HP Inc"),
        QStringLiteral("Dell"),
        QStringLiteral("Lenovo"),
        QStringLiteral("ASUSTeK"),
        QStringLiteral("ASUS"),
        QStringLiteral("Acer"),
        QStringLiteral("Gigabyte"),
        QStringLiteral("ASRock"),
        QStringLiteral("Framework"),
        QStringLiteral("System76"),
        QStringLiteral("Valve"),
        QStringLiteral("SteamOS"),
        QStringLiteral("Linux Mint"),
        QStringLiteral("Manjaro"),
        QStringLiteral("Gentoo"),
        QStringLiteral("NixOS"),
        QStringLiteral("CachyOS"),
        QStringLiteral("Nobara"),
        QStringLiteral("Bazzite"),
        QStringLiteral("VirtualBox"),
        QStringLiteral("VMware"),
    };
    const QString combined = cert.subjectDisplay + QLatin1Char(' ') + cert.subject
        + QLatin1Char(' ') + cert.issuerDisplay + QLatin1Char(' ') + cert.issuer;
    for (const QString &vendor : kPublicVendors) {
        if (combined.contains(vendor, Qt::CaseInsensitive))
            return true;
    }
    return false;
}

QString redactPrivateText(const QString &text, const QStringList &extraSecrets)
{
    return ReportInternal::ReportRedactor(extraSecrets).redact(text);
}
