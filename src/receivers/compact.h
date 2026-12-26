#pragma once

#include "reportexport.h"
#include <QCoreApplication>
#include "reports/disclosure.h"
#include <QString>
#include <QStringList>
#include <QVector>

namespace DeviceReport { struct Document; }

namespace ReportInternal {
struct ExportText { Q_DECLARE_TR_FUNCTIONS(ExportDialog) };

ReportRedactor compactRedactor(const ReportExportData &data, bool redact);

struct ReportKV {
    QString key;
    QString value;
};

struct ReportTableBlock {
    QString title;
    QStringList headers;
    QVector<QStringList> rows;
};

QString formatTextTable(const ReportTableBlock &table);

struct ReportGroup {
    QString title;
    QVector<ReportKV> fields;
    QVector<ReportTableBlock> tables;
};

struct ReportSection {
    QString title;
    QVector<ReportGroup> groups;
};

QString treeRowLabel(const TreeExportRow &row, bool redact, const ReportRedactor &redactor);
void appendDisclosedContent(ReportSection &section, const DeviceReport::Document &document,
                            bool redact, const ReportRedactor &redactor);
QVector<ReportSection> buildSystemSections(const SystemProperties &sys, bool redact,
                                           const ReportRedactor &redactor);
} // namespace ReportInternal
