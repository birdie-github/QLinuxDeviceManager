#include "efitext.h"
#include "reports/valueformat.h"
#include <QCoreApplication>
#include <QStringList>

QString efiHexDump(const QByteArray &bytes)
{
    QStringList lines;
    for (int offset = 0; offset < bytes.size(); offset += 16) {
        QStringList hex;
        QString printable;
        for (int i = offset; i < qMin(offset + 16, static_cast<int>(bytes.size())); ++i) {
            const unsigned char byte = static_cast<unsigned char>(bytes.at(i));
            hex.append(QStringLiteral("%1").arg(byte, 2, 16, QLatin1Char('0')));
            printable += byte >= 32 && byte <= 126 ? QLatin1Char(static_cast<char>(byte)) : QLatin1Char('.');
        }
        lines.append(QStringLiteral("%1  %2  %3").arg(offset, 8, 16, QLatin1Char('0'))
            .arg(hex.join(' ').leftJustified(47), printable));
    }
    return lines.join('\n');
}

QString efiSnapshotText(const Attribute &status, const QByteArray &bytes, bool truncated)
{
    if (status.state == ReadState::PermissionDenied)
        return QCoreApplication::translate("PropertiesDialog",
            "Permission denied. The EFI variable viewer only reads world-readable files, even when run as root.");
    if (status.state != ReadState::Available) return propertyReadValue(status);
    QString text = bytes.isEmpty() ? QCoreApplication::translate("PropertiesDialog", "Empty file") : efiHexDump(bytes);
    if (truncated) text += '\n' + QCoreApplication::translate("PropertiesDialog", "Truncated: first 65536 bytes shown.");
    return text;
}
