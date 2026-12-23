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
                lines.append(row.copyText.isEmpty() ? row.cells.join('\t') : row.copyText);
            if (!table.copySource.isEmpty())
                lines.append(QCoreApplication::translate("PropertiesDialog", "Source: %1").arg(table.copySource));
        }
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
    if (mode == Mode::Values) {
        QStringList lines;
        for (const auto &value : values) {
            if (value.advanced && !includeAdvanced) continue;
            QString block = value.label.isEmpty() ? value.text : value.label + ":\n" + value.text;
            if (!value.source.isEmpty()) block += '\n' + value.source;
            lines.append(block);
        }
        return lines.join("\n\n");
    }
    if (mode == Mode::Rows) {
        QStringList texts = copyIntroduction();
        for (const auto &row : rows) texts.append(row.copyText);
        return texts.join("\n\n");
    }
    if (!entries.isEmpty()) {
        QStringList texts;
        for (const auto &entry : entries) texts.append(entry.copyText);
        return texts.join("\n\n");
    }
    QStringList lines = copyIntroduction();
    for (const auto &section : sections) {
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
    if (!copyFooter.isEmpty()) lines.append(copyFooter);
    return lines.join('\n');
}
}
