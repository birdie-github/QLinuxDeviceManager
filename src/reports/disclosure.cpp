#include "disclosure.h"
#include <QCoreApplication>

namespace ReportInternal {
using namespace DeviceReport;

QString disclosedText(const QString &text, Disclosure policy, bool redact, const ReportRedactor &redactor,
                      QStringView versionToken)
{
    if (policy == Disclosure::Local) return {};
    if (!redact) return text;
    return policy == Disclosure::Private ? QStringLiteral("[redacted]") : redactor.redact(text, versionToken);
}

QString disclosedLabel(const QString &label, bool computer, Disclosure policy,
                       bool redact, const ReportRedactor &redactor, int ordinal)
{
    if (policy == Disclosure::Local) return {};
    if (redact && computer) return QCoreApplication::translate("ExportDialog", "This computer");
    if (redact && policy == Disclosure::Private && ordinal > 0)
        return QCoreApplication::translate("ExportDialog", "Device %1").arg(ordinal);
    return disclosedText(label, policy, redact, redactor);
}

namespace {
struct Projection {
    bool redact;
    const ReportRedactor &redactor;
    int sequence = 0;

    QString id() { return QString::number(++sequence); }
    QString text(const QString &value, Disclosure policy = Disclosure::Include) const
    {
        return disclosedText(value, policy, redact, redactor);
    }
    QStringList cells(const QStringList &input, const QVector<qsizetype> &hidden = {},
                      Disclosure policy = Disclosure::Include) const
    {
        QStringList out;
        for (qsizetype i = 0; i < input.size(); ++i)
            out.append(text(input.at(i), hidden.contains(i) ? Disclosure::Private : policy));
        return out;
    }
    void content(const Content &source, Content &out)
    {
        for (const auto &item : source.items) {
            if (const auto *field = std::get_if<Field>(&item)) {
                if (field->disclosure == Disclosure::Local) continue;
                out.field(text(field->caption), disclosedText(field->value, field->disclosure, redact,
                                                              redactor, field->versionToken));
                continue;
            }
            const auto &table = std::get<Table>(item);
            if (table.reportTitle.isEmpty() || table.rows.isEmpty()) continue;
            Table safe(cells(table.headers));
            safe.title = text(table.reportTitle);
            for (const auto &row : table.rows) {
                Row clean;
                clean.id = id();
                clean.cells = cells(row.cells, table.privateColumns);
                safe.rows.append(std::move(clean));
            }
            out.table(std::move(safe));
        }
    }
    void body(const Body &source, Body &out)
    {
        for (const auto &section : source.sections) {
            Section safe;
            safe.title = redact && section.titleDisclosure == Disclosure::Private && !section.redactedTitle.isEmpty()
                ? text(section.redactedTitle) : text(section.title, section.titleDisclosure);
            content(section, safe);
            for (const auto &part : section.subgroups) {
                Subgroup group;
                group.title = text(part.title, part.titleDisclosure);
                content(part, group);
                if (!group.items.isEmpty()) safe.subgroups.append(std::move(group));
            }
            for (const auto &record : section.records) {
                if (record.disclosure == Disclosure::Local) continue;
                Record clean;
                clean.id = id();
                clean.title = text(record.title, record.disclosure);
                content(record.body, clean.body);
                safe.records.append(std::move(clean));
            }
            if (!safe.items.isEmpty() || !safe.records.isEmpty() || !safe.subgroups.isEmpty())
                out.sections.push_back(std::move(safe));
        }
    }
};
} // namespace

Document disclosed(const Document &source, bool redact, const ReportRedactor &redactor)
{
    Projection project{redact, redactor};
    Document out;
    out.mode = source.mode;
    out.notice = project.text(source.notice, source.noticeDisclosure);
    out.emptyText = project.text(source.emptyText, source.emptyDisclosure);
    project.body(source, out);
    if (source.headersDisclosure != Disclosure::Local)
        out.summaryHeaders = project.cells(source.summaryHeaders, {}, source.headersDisclosure);
    for (const auto &entry : source.entries) {
        if (entry.disclosure == Disclosure::Local) continue;
        Entry safe;
        safe.id = project.id();
        safe.title = project.text(entry.title, entry.disclosure);
        if (source.headersDisclosure != Disclosure::Local)
            safe.cells = project.cells(entry.cells, source.privateColumns, source.headersDisclosure);
        project.body(entry, safe);
        out.entries.append(std::move(safe));
    }
    for (const auto &row : source.rows) {
        if (row.disclosure == Disclosure::Local || source.headersDisclosure == Disclosure::Local) continue;
        Row safe;
        safe.id = project.id();
        safe.cells = project.cells(row.cells, source.privateColumns,
                                   source.headersDisclosure == Disclosure::Private ? Disclosure::Private : row.disclosure);
        out.rows.append(std::move(safe));
    }
    for (const auto &value : source.values) {
        if (value.disclosure == Disclosure::Local) continue;
        Value safe;
        safe.id = project.id();
        safe.label = project.text(value.label);
        safe.text = project.text(value.text, value.disclosure);
        if (!value.status.isEmpty()) safe.status = project.text(value.status, value.disclosure);
        safe.advanced = value.advanced;
        safe.preformatted = value.preformatted;
        out.values.append(std::move(safe));
    }
    return out;
}
} // namespace ReportInternal
