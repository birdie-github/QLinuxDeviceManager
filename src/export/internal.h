#pragma once

#include "ui/exportdialog.h"
#include <QCoreApplication>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QVector>

namespace DeviceReport { struct Document; }

namespace ReportInternal {
inline QString trExport(const char *source)
{
    return QCoreApplication::translate("ExportDialog", source);
}

inline QString singleLine(QString value)
{
    for (QChar &c : value)
        if (c.isSpace()) c = QLatin1Char(' ');
    return value;
}

class ReportRedactor {
public:
    ReportRedactor() = default;
    explicit ReportRedactor(const QStringList &secrets);
    ReportRedactor(const SystemProperties &sys, const TreeExportSnapshot &tree);

    QString redact(const QString &text) const;

private:
    QVector<QRegularExpression> secretPatterns_;
};

struct ReportKV {
    QString key;
    QString value;
};

struct ReportTableBlock {
    QString title;
    QStringList headers;
    QVector<QStringList> rows;
};

struct ReportSection {
    QString id;
    QString title;
    QVector<ReportKV> fields;
    QVector<ReportTableBlock> tables;
};

QString treeRowLabel(const TreeExportRow &row, bool redact, const ReportRedactor &redactor);
void appendDisclosedContent(ReportSection &section, const DeviceReport::Document &document,
                            bool redact, const ReportRedactor &redactor);
QVector<ReportSection> buildSystemSections(const SystemProperties &sys, bool redact,
                                           const ReportRedactor &redactor);
} // namespace ReportInternal
