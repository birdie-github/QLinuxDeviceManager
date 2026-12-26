#include "receivers/compact.h"

namespace ReportInternal {

QString formatTextTable(const ReportTableBlock &tbl)
{
    QStringList out;
    if (!tbl.title.isEmpty()) {
        out.append(QString());
        out.append(QStringLiteral("[%1]").arg(tbl.title));
    }
    const qsizetype cols = tbl.headers.size();
    QVector<qsizetype> widths(cols, 0);
    const auto measure = [&](const QStringList &cells) {
        for (qsizetype c = 0; c + 1 < cols && c < cells.size(); ++c) {
            for (const auto &line : cells.at(c).split(QLatin1Char('\n')))
                widths[c] = qMax(widths[c], qMin<qsizetype>(line.size(), 40));
        }
    };
    measure(tbl.headers);
    for (const auto &row : tbl.rows) measure(row);

    const auto padRow = [&](const QStringList &cells) {
        QVector<QStringList> columns;
        qsizetype height = 1;
        for (qsizetype c = 0; c < cols; ++c) {
            columns.append(cells.value(c).split(QLatin1Char('\n')));
            height = qMax(height, columns.last().size());
        }
        QStringList lines;
        for (qsizetype i = 0; i < height; ++i) {
            QString line;
            qsizetype offset = 0;
            for (qsizetype c = 0; c < cols; ++c) {
                const QString part = columns.at(c).value(i);
                if (!part.isEmpty()) {
                    line = line.leftJustified(offset, QLatin1Char(' '));
                    line += part;
                }
                offset = qMax(offset + widths.at(c), line.size()) + 2;
            }
            lines.append(line);
        }
        return lines.join(QLatin1Char('\n'));
    };

    out.append(padRow(tbl.headers));
    QString sep;
    for (qsizetype c = 0; c < cols; ++c) {
        const qsizetype w = (c + 1 < cols) ? widths[c] : qMax<qsizetype>(tbl.headers.at(c).size(), 16);
        sep += QString(static_cast<int>(w), QLatin1Char('-'));
        if (c + 1 < cols) sep += QStringLiteral("  ");
    }
    out.append(sep);
    for (const QStringList &row : tbl.rows)
        out.append(padRow(row));
    return out.join(QLatin1Char('\n'));
}
} // namespace ReportInternal

QByteArray buildReportText(const ReportExportData &data, const ReportExportOptions &options)
{
    using namespace ReportInternal;

    const auto redactor = compactRedactor(data, options.redactPrivate);
    const auto view = options.redactPrivate ? redactor.redact(data.tree.view) : data.tree.view;
    QStringList lines;

    const QString version = !data.appVersion.isEmpty() ? data.appVersion : QCoreApplication::applicationVersion();
    const QString appLabel = version.isEmpty()
        ? QStringLiteral("QLinuxDeviceManager")
        : QStringLiteral("QLinuxDeviceManager %1").arg(version);
    const QString reportTitle = options.includeSystem && options.includeTree
        ? ExportText::tr("%1 — System Report").arg(appLabel)
        : options.includeSystem
            ? ExportText::tr("%1 — System Information").arg(appLabel)
            : ExportText::tr("%1 — Device Tree (%2)").arg(appLabel, view);

    lines.append(reportTitle);
    const QString stamp = !data.capturedAt.isEmpty() ? data.capturedAt : data.tree.capturedAt;
    if (!stamp.isEmpty())
        lines.append(ExportText::tr("Captured: %1").arg(stamp));
    if (options.redactPrivate)
        lines.append(ExportText::tr("Privacy:  Private information redacted"));
    if (options.includeTree && !data.tree.query.isEmpty()) {
        lines.append(options.redactPrivate
                         ? ExportText::tr("Filter:   Filtered device tree")
                         : ExportText::tr("Filter:   %1").arg(treeExportLine(data.tree.query)));
    }

    if (options.includeSystem) {
        const QVector<ReportSection> sections = buildSystemSections(data.system, options.redactPrivate, redactor);
        for (const ReportSection &sec : sections) {
            lines.append(QString());
            lines.append(QString(72, QLatin1Char('=')));
            lines.append(sec.title);
            lines.append(QString(72, QLatin1Char('=')));

            for (const auto &group : sec.groups) {
                if (!group.title.isEmpty() && group.title != sec.title) {
                    lines.append(QString());
                    lines.append(QStringLiteral("[%1]").arg(group.title));
                }
                qsizetype keyWidth = 0;
                for (const ReportKV &kv : group.fields)
                    keyWidth = qMax(keyWidth, kv.key.size() + 1);
                for (const ReportKV &kv : group.fields) {
                    const QString prefix = (kv.key + QLatin1Char(':')).leftJustified(static_cast<int>(keyWidth) + 2, QLatin1Char(' '));
                    const QStringList valLines = kv.value.split(QLatin1Char('\n'));
                    lines.append(prefix + valLines.first());
                    const QString pad(static_cast<int>(keyWidth) + 2, QLatin1Char(' '));
                    for (qsizetype i = 1; i < valLines.size(); ++i)
                        lines.append(pad + valLines.at(i));
                }
                for (const ReportTableBlock &tbl : group.tables)
                    lines.append(formatTextTable(tbl));
            }
        }
    }

    if (options.includeTree) {
        lines.append(QString());
        lines.append(QString(72, QLatin1Char('=')));
        lines.append(data.tree.view.isEmpty()
                         ? ExportText::tr("Device Tree")
                         : ExportText::tr("Device Tree — %1").arg(view));
        lines.append(QString(72, QLatin1Char('=')));
        for (const TreeExportRow &row : data.tree.rows) {
            lines.append(QString(row.depth * 2, QLatin1Char(' '))
                         + treeRowLabel(row, options.redactPrivate, redactor));
        }
    }

    lines.append(QString());
    return lines.join(QLatin1Char('\n')).toUtf8();
}
