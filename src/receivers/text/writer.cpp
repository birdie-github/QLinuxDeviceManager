#include "writer.h"
#include "receivers/compact.h"
#include <QJsonArray>
#include <QRegularExpression>
#include <utility>

namespace ReportInternal {
namespace {
QStringList strings(const QJsonArray &array)
{
    QStringList result;
    for (const auto &value : array) result.append(value.toString());
    return result;
}

void table(QStringList &lines, const QJsonArray &headers, const QJsonArray &rows, const QString &title = {})
{
    ReportTableBlock block{title, strings(headers), {}};
    for (const auto &row : rows)
        block.rows.append(strings(row.toObject().value("cells").toArray()));
    lines.append(formatTextTable(block));
}

void field(QStringList &lines, const QString &label, const QString &value)
{
    if (label.isEmpty()) lines.append(value);
    else if (value.contains('\n')) lines.append(label + ":\n  " + QString(value).replace("\n", "\n  "));
    else lines.append(label + ": " + value);
}

// Sections, subgroups, selector entries and records carry ordered item lists.
void items(QStringList &lines, const QJsonObject &parent)
{
    for (const auto &value : parent.value("items").toArray()) {
        const auto item = value.toObject();
        if (item.contains("rows")) {
            table(lines, item.value("headers").toArray(), item.value("rows").toArray(), item.value("title").toString());
        } else if (item.contains("fields")) {
            for (const auto &pair : item.value("fields").toArray()) {
                const auto cells = pair.toArray();
                field(lines, cells[0].toString(), cells[1].toString());
            }
        } else {
            const auto title = item.value("title").toString();
            if (!title.isEmpty()) lines.append("\n[" + title + ']');
            items(lines, item);
        }
    }
}

QString pageBody(const QJsonObject &page, const QString &fallback)
{
    QStringList lines;
    const auto notice = page.value("notice").toString();

    items(lines, page);
    const auto entries = page.value("entries").toArray();
    const auto rows = page.value("rows").toArray();
    const auto headers = page.value("headers").toArray();
    if (!rows.isEmpty()) table(lines, headers, rows);
    if (!entries.isEmpty() && !headers.isEmpty() && page.value("mode").toString() == "Summary")
        table(lines, headers, entries);
    for (const auto &entry : entries) {
        const auto record = entry.toObject();
        const auto title = record.value("title").toString();
        if (!title.isEmpty()) lines.append("\n[" + title + ']');
        items(lines, record);
    }
    for (const auto &value : page.value("values").toArray()) {
        const auto item = value.toObject();
        field(lines, item.value("label").toString(), item.value("text").toString());
        const auto status = item.value("status").toString();
        if (!status.isEmpty()) lines.append(status);
    }
    if (lines.isEmpty() && (notice.isEmpty() || page.contains("empty")))
        lines.append(page.value("empty").toString(fallback));
    if (!notice.isEmpty()) lines.prepend(notice);
    return lines.join('\n');
}
} // namespace

bool TextWriter::section(int level, QString title, QString body)
{
    title = treeExportLine(title);
    body.replace("\r\n", "\n").replace('\r', '\n');
    QString block;
    switch (format_) {
    case ReportFormat::Markdown: {
        // Indented code cannot be closed by backtick fences in hardware data.
        block = QString(level, '#') + ' ';
        for (const QChar c : std::as_const(title)) {
            if (QStringLiteral("\\`*_{}[]<>()#+!|~&").contains(c)) block += '\\';
            block += c;
        }
        if (!body.isEmpty()) block += "\n\n    " + body.replace("\n", "\n    ");
        break;
    }
    case ReportFormat::BBCode: {
        // Keep ordinary brackets (including [redacted]) readable inside code.
        static const QRegularExpression codeTag(QStringLiteral(R"(\[(?=\s*/?\s*code\b))"),
                                                QRegularExpression::CaseInsensitiveOption);
        block = "[b]" + title.replace('[', QChar(0xff3b)) + "[/b]";
        if (!body.isEmpty()) block += "\n[code]\n" + body.replace(codeTag, QString(QChar(0xff3b))) + "\n[/code]";
        break;
    }
    case ReportFormat::Text:
        if (level == 1) block = title;
        else if (level == 2) {
            const QString rule(72, '=');
            block = rule + '\n' + title + '\n' + rule;
        } else block = "--- " + title + " ---";
        if (!body.isEmpty()) block += '\n' + body;
        break;
    case ReportFormat::Html:
        return false;
    }
    const auto bytes = block.toUtf8();
    const qsizetype separators = output_.isEmpty() ? 1 : 2;
    if (bytes.size() + separators > maxStandalonePayloadBytes - output_.size()) return false;
    if (!output_.isEmpty()) output_.append('\n');
    output_.append(bytes).append('\n');
    return true;
}

bool TextWriter::appendTreeLine(QString &tree, int depth, const QString &label) const
{
    const qsizetype indent = qsizetype(depth) * 2;
    if (depth < 0 || indent + label.size() + 1 > maxStandalonePayloadBytes - output_.size() - tree.size())
        return false;
    if (!tree.isEmpty()) tree += '\n';
    tree += QString(indent, ' ') + label;
    return true;
}

bool TextWriter::begin(const QJsonObject &inventory, const QJsonObject &system)
{
    labels_ = inventory.value("labels").toObject();
    if (!section(1, labels_.value("title").toString(), inventory.value("metadata").toString()
                 + '\n' + inventory.value("scope").toString())) return false;
    if (!system.isEmpty() && !pages(system)) return false;
    QString tree;
    for (const auto &value : inventory.value("rows").toArray()) {
        const auto row = value.toObject();
        const auto id = row.value("id").toString();
        QString name = treeExportLine(row.value("name").toString());
        if (!id.isEmpty() && id != "pc") {
            if (!names_.contains(id)) names_.insert(id, name);
            name = id + "  " + name;
        }
        if (!appendTreeLine(tree, row.value("depth").toInt(), name)) return false;
    }
    return tree.isEmpty() || section(2, labels_.value("tree").toString(), std::move(tree));
}

bool TextWriter::pages(const QJsonObject &response)
{
    const int level = response.value("id").toString() == "pc" ? 2 : 3;
    for (const auto &value : response.value("pages").toArray()) {
        const auto page = value.toObject();
        if (!section(level, page.value("title").toString(), pageBody(page, labels_.value("emptyPage").toString())))
            return false;
    }
    return true;
}

bool TextWriter::device(const QJsonObject &response)
{
    const auto id = response.value("id").toString();
    if (!names_.contains(id)) return false;
    QString reason;
    if (response.contains("error"))
        reason = response.value("message").toString(labels_.value("missing").toString());
    return section(2, id + "  " + names_.value(id), reason) && pages(response);
}

QByteArray TextWriter::finish(int failed, int total)
{
    if (failed && !section(2, labels_.value("partial").toString().arg(failed).arg(total), {})) return {};
    return std::move(output_);
}

} // namespace ReportInternal
