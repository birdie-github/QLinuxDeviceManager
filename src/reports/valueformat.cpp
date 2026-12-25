#include "valueformat.h"
#include <QCoreApplication>
#include <QLocale>
#include <cmath>
#include <cerrno>
#include <unistd.h>

namespace {
struct Text { Q_DECLARE_TR_FUNCTIONS(PropertiesDialog) };
}

QString formatMemorySize(quint64 bytes)
{
    constexpr quint64 KiB = 1024, MiB = KiB * 1024, GiB = MiB * 1024;
    const QLocale locale;
    if (bytes < KiB) return locale.toString(bytes) + " B";
    if (bytes >= GiB) return locale.toString(double(bytes) / GiB, 'f', 1) + " GiB";

    const auto unit = bytes < MiB ? KiB : MiB;
    const double value = double(bytes) / unit;
    const bool whole = bytes % unit == 0 || bytes >= 100 * MiB;
    return (whole ? locale.toString(std::llround(value)) : locale.toString(value, 'f', 1))
        + (unit == KiB ? " KiB" : " MiB");
}

QString combineSources(const QStringList &sources)
{
    QStringList lines;
    for (const auto &source : sources)
        if (!source.trimmed().isEmpty() && !lines.contains(source))
            lines.append(source);
    return lines.join('\n');
}

bool isPureHexValue(QStringView text)
{
    const QStringView s = text.trimmed();
    if (s.isEmpty()) return false;
    const auto isHex = [](QChar c) {
        const ushort u = c.unicode();
        return (u >= '0' && u <= '9') || (u >= 'a' && u <= 'f') || (u >= 'A' && u <= 'F');
    };
    const auto allHex = [&](QStringView part) {
        if (part.isEmpty()) return false;
        for (QChar c : part)
            if (!isHex(c)) return false;
        return true;
    };
    const auto isPrefixedHex = [&](QStringView part) {
        return part.size() >= 3 && part.at(0) == QLatin1Char('0')
            && (part.at(1) == QLatin1Char('x') || part.at(1) == QLatin1Char('X'))
            && allHex(part.mid(2));
    };
    const auto isDash = [](QChar c) { return c == QLatin1Char('-') || c == QChar(0x2013); };

    if (isPrefixedHex(s)) return true;

    qsizetype dash = -1;
    for (qsizetype i = 0; i < s.size(); ++i) {
        if (isDash(s.at(i))) {
            if (dash >= 0) return false;
            dash = i;
        }
    }
    if (dash <= 0 || dash + 1 >= s.size()) return false;
    const QStringView leftRaw = s.left(dash);
    const QStringView rightRaw = s.mid(dash + 1);
    const QStringView left = leftRaw.trimmed();
    const QStringView right = rightRaw.trimmed();
    if (isPrefixedHex(left) && isPrefixedHex(right)) return true;
    // Unprefixed hex ranges (e.g. PCI/PnP memory and I/O windows) require
    // whitespace around the dash and at least four hex digits per endpoint.
    const bool spaced = leftRaw.size() > left.size() && rightRaw.size() > right.size();
    return spaced && left.size() >= 4 && right.size() >= 4 && allHex(left) && allHex(right);
}

QString propertyReadValue(const Attribute &a)
{
    switch (a.state) {
    case ReadState::Available:
        return a.value.isEmpty() ? Text::tr("Empty value") : a.value;
    case ReadState::Unavailable: return Text::tr("Unavailable");
    case ReadState::PermissionDenied: return Text::tr("Permission denied");
    case ReadState::Removed: return Text::tr("Device removed");
    case ReadState::Unsupported: return Text::tr("Unsupported");
    case ReadState::NotApplicable: return Text::tr("Not applicable");
    case ReadState::Error:
        switch (a.error) {
        case ETIMEDOUT: return Text::tr("Query timed out (errno %1)").arg(a.error);
        case EOVERFLOW: return Text::tr("Data exceeds supported limits (errno %1)").arg(a.error);
        case EAGAIN: return Text::tr("Temporarily unavailable; retry the query (errno %1)").arg(a.error);
        case EINVAL:
        case EPROTO: return Text::tr("Invalid data or query (errno %1)").arg(a.error);
        case ECANCELED: return Text::tr("Query cancelled (errno %1)").arg(a.error);
        default: return Text::tr("Read error (errno %1)").arg(a.error);
        }
    }
    return {};
}

static bool suggestRootForRead(const Attribute &attribute)
{
    return attribute.state == ReadState::PermissionDenied && geteuid() != 0;
}

QString administrativeReadValue(const Attribute &attribute)
{
    return suggestRootForRead(attribute)
        ? Text::tr("⚠️ Requires root access")
        : propertyReadValue(attribute);
}

QString administrativeReadHint(const Attribute &attribute)
{
    if (suggestRootForRead(attribute))
        return Text::tr(
            "To read this property, run the application as root (for example, with sudo).");
    if (attribute.state == ReadState::PermissionDenied)
        return Text::tr(
            "Access is blocked even as root. Check the system's access policy.");
    return {};
}
