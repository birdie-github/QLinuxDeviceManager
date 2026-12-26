#include "document.h"
#include <QCoreApplication>

namespace DeviceReport {
namespace {
void appendContent(QStringList &lines, const Content &content)
{
    for (const auto &item : content.items) {
        if (const auto *field = std::get_if<Field>(&item)) {
            if (!field->copyText.isNull()) lines.append(field->copyText);
            else lines.append(field->caption.isEmpty() ? field->value : field->caption + ": " + field->value);
            if (!field->copySource.isEmpty())
                lines.append(QCoreApplication::translate("PropertiesDialog", "Source: %1").arg(field->copySource));
            if (!field->copyNote.isEmpty()) lines.append(field->copyNote);
        } else {
            const auto &table = std::get<Table>(item);
            if (!table.title.isEmpty()) lines.append(table.title);
            lines.append(table.headers.join('\t'));
            for (const auto &row : table.rows)
                lines.append(row.clipboardText());
            if (!table.copySource.isEmpty())
                lines.append(QCoreApplication::translate("PropertiesDialog", "Source: %1").arg(table.copySource));
        }
    }
}

void appendSections(QStringList &lines, const Body &body)
{
    for (const auto &section : body.sections) {
        if (!lines.isEmpty()) lines.append(QString());
        if (!section.title.isEmpty()) lines.append(section.title);
        appendContent(lines, section);
        for (const auto &group : section.subgroups) {
            lines.append('\n' + group.title);
            appendContent(lines, group);
        }
        for (const auto &record : section.records) {
            lines.append('\n' + record.title);
            appendContent(lines, record.body);
        }
        if (!section.footer.isEmpty()) lines.append(section.footer);
    }
}
}

QStringList Document::copyIntroduction() const
{
    if (!copyPreamble.isEmpty()) return copyPreamble;
    return notice.isEmpty() ? QStringList{} : QStringList{notice};
}

QString Document::text(bool includeAdvanced) const
{
    QStringList lines = copyIntroduction();
    switch (mode) {
    case Mode::Report:
        appendSections(lines, *this);
        break;
    case Mode::Selector:
    case Mode::Summary:
        if (entries.isEmpty() && !emptyText.isEmpty()) lines.append(emptyText);
        for (const auto &entry : entries) lines.append(entry.copyText);
        break;
    case Mode::Rows:
        for (const auto &row : rows) lines.append(row.clipboardText());
        break;
    case Mode::Values:
        for (const auto &value : values) {
            if (value.advanced && !includeAdvanced) continue;
            QString block = value.label.isEmpty() ? value.text : value.label + ":\n" + value.text;
            if (!value.source.isEmpty()) block += '\n' + value.source;
            lines.append(block);
        }
        break;
    }
    if (!copyFooter.isEmpty()) lines.append(copyFooter);
    return lines.join(mode == Mode::Report ? "\n" : "\n\n");
}
}
