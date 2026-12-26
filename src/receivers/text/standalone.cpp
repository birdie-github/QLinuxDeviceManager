#include "receivers/compact.h"

namespace {
using namespace ReportInternal;

QString formatTextTable(const ReportTableBlock &tbl)
{
    QStringList out;
    if (!tbl.title.isEmpty()) {
        out.append(QString());
        out.append(QStringLiteral("[%1]").arg(tbl.title));
    }
    const qsizetype cols = tbl.headers.size();
    QVector<qsizetype> widths(cols, 0);
    for (qsizetype c = 0; c < cols; ++c)
        widths[c] = qMin<qsizetype>(tbl.headers.at(c).size(), 36);
    for (const QStringList &row : tbl.rows) {
        for (qsizetype c = 0; c < cols && c < row.size(); ++c) {
            const QString firstLine = row.at(c).section(QLatin1Char('\n'), 0, 0);
            if (c + 1 < cols)
                widths[c] = qMax(widths[c], qMin<qsizetype>(firstLine.size(), 40));
        }
    }
    const auto padRow = [&](const QStringList &cells) {
        QStringList lines;
        QString first;
        for (qsizetype c = 0; c < cols; ++c) {
            const QString cell = cells.value(c);
            const QString head = cell.section(QLatin1Char('\n'), 0, 0);
            if (c + 1 < cols)
                first += head.leftJustified(static_cast<int>(widths[c]) + 2, QLatin1Char(' '));
            else
                first += head;
        }
        lines.append(first);
        // Emit continuation lines for multi-line last column cells cleanly aligned.
        if (cols > 0 && cells.value(cols - 1).contains(QLatin1Char('\n'))) {
            qsizetype indent = 0;
            for (qsizetype c = 0; c < cols - 1; ++c)
                indent += widths[c] + 2;
            const QString pad(static_cast<int>(indent), QLatin1Char(' '));
            const QStringList tail = cells.value(cols - 1).split(QLatin1Char('\n'));
            for (qsizetype i = 1; i < tail.size(); ++i)
                lines.append(pad + tail.at(i));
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
} // namespace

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

            qsizetype keyWidth = 0;
            for (const ReportKV &kv : sec.fields)
                keyWidth = qMax(keyWidth, kv.key.size() + 1);
            for (const ReportKV &kv : sec.fields) {
                const QString prefix = (kv.key + QLatin1Char(':')).leftJustified(static_cast<int>(keyWidth) + 2, QLatin1Char(' '));
                const QStringList valLines = kv.value.split(QLatin1Char('\n'));
                lines.append(prefix + valLines.first());
                const QString pad(static_cast<int>(keyWidth) + 2, QLatin1Char(' '));
                for (qsizetype i = 1; i < valLines.size(); ++i)
                    lines.append(pad + valLines.at(i));
            }
            for (const ReportTableBlock &tbl : sec.tables)
                lines.append(formatTextTable(tbl));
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
