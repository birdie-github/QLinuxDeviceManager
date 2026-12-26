#include "disclosure.h"

#include <QCoreApplication>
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

QStringList collectKnownSecrets(const SystemProperties &sys, const QStringList &hosts)
{
    QStringList raw;
    const auto addSecret = [&](const QString &value) {
        const QString v = value.trimmed();
        if (!isGenericSecretPlaceholder(v) && !raw.contains(v))
            raw.append(v);
    };
    const auto addHost = [&](const QString &label) {
        const QString host = label.trimmed();
        if (host == "This computer" || host == QCoreApplication::translate("ExportDialog", "This computer")
            || host == QCoreApplication::translate("DeviceModel", "This computer")) return;
        addSecret(host);
        // A device alias may use the short host name. Never derive tokens
        // from dotted serials, IP addresses or free-form tree labels.
        static const QRegularExpression fqdn(QStringLiteral(
            R"(^([A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?)(?:\.[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?)+\.?$)"));
        const auto match = fqdn.match(host);
        if (match.hasMatch()) {
            const auto name = match.captured(1);
            if (std::any_of(name.cbegin(), name.cend(), [](QChar c) { return c.isLetter(); }))
                addSecret(name);
        }
    };
    const Attribute hostname = sys.values.value(QStringLiteral("hostname"));
    if (hostname.state == ReadState::Available)
        addHost(hostname.value);
    for (const auto &host : hosts) addHost(host);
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

ReportRedactor::ReportRedactor(const SystemProperties &sys, const QStringList &hosts)
    : ReportRedactor(collectKnownSecrets(sys, hosts))
{
}

QString ReportRedactor::redact(const QString &text, QStringView versionToken) const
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

    // 3. Interface names carrying a full 12-digit hardware address.
    static const QRegularExpression macNameRe(QStringLiteral("\\b(enx|wlx|wwx|ibx)[0-9A-Fa-f]{12}\\b"));
    out.replace(macNameRe, QStringLiteral("\\1XXXXXXXXXXXX"));

    // 4. Standard UUIDs.
    static const QRegularExpression uuidRe(
        QStringLiteral("\\b[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}\\b"));
    out.replace(uuidRe, QStringLiteral("[redacted]"));

    // Also mask zero-padded octets. A valid address and a four-part version
    // can be identical, so only a builder can identify the version token.
    static const QRegularExpression ipv4(QStringLiteral(R"(\b(?:%1\.){3}%1\b)")
        .arg(QStringLiteral(R"((?:25[0-5]|2[0-4][0-9]|[01]?[0-9]?[0-9]))")));
    static const QRegularExpression ipv6(QStringLiteral(
        R"((?<![\w:])(?=[\da-fA-F:]*::|(?:[\da-fA-F]{1,4}:){7})[\da-fA-F:]+(?:%[\w.-]+)?)"));
    static const QRegularExpression path(QStringLiteral(R"((?<!\w)/(?:home|run|media|mnt|sys|dev|root|var|etc|boot|proc|lib|usr|tmp|opt|srv|snap)/[^\s]*)"));
    if (versionToken.isEmpty()) {
        out.replace(ipv4, QStringLiteral("[redacted]"));
    } else {
        auto matches = ipv4.globalMatch(out);
        qsizetype shift = 0;
        const QString mask = QStringLiteral("[redacted]");
        while (matches.hasNext()) {
            const auto match = matches.next();
            if (match.capturedView() == versionToken) continue;
            out.replace(match.capturedStart() + shift, match.capturedLength(), mask);
            shift += mask.size() - match.capturedLength();
        }
    }
    out.replace(ipv6, QStringLiteral("[redacted]"));
    out.replace(path, QStringLiteral("[redacted]"));
    return out;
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
