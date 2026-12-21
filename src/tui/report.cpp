#include "report.h"
#include "terminaltext.h"
#include <algorithm>

namespace {
// Wrap long prose/features without clipping values or splitting Unicode text.
QStringList wrap(const QString &text)
{
    QStringList result;
    for (QString line : text.split('\n')) {
        while (finalcut::getColumnWidth(display(line)) > 88) {
            int end = std::min<qsizetype>(88, line.size());
            const int space = line.lastIndexOf(' ', end);
            if (space <= 0) break; // Unbroken paths/identifiers scroll horizontally.
            result.append(line.left(space));
            line = line.mid(space + 1);
        }
        result.append(line);
    }
    return result;
}
class Renderer {
public:
    explicit Renderer(std::size_t columns) : columns_(columns) {}
    void heading(const QString &text);
    void table(const QString &title, const QVector<QStringList> &rows);
    void content(const DeviceReport::Content &body);
    void fields(const QVector<QStringList> &rows);
    void line(const QString &text, bool shaded = false)
    {
        if (shaded) result_.shadedLines.append(line_);
        result_.text += text + '\n';
        line_ += 1 + text.count('\n');
    }
    PropertyPage take() { return std::move(result_); }

private:
    PropertyPage result_;
    int line_ = 0;
    std::size_t columns_;
};

void Renderer::heading(const QString &text)
{
    if (text.isEmpty()) return;
    if (!result_.text.isEmpty()) line({});
    line(text);
}

void Renderer::fields(const QVector<QStringList> &rows)
{
    if (rows.isEmpty()) return;
    if (!columns_) {
        table({}, rows);
        return;
    }
    std::size_t width = 0;
    for (const auto &row : rows)
        width = std::max(width, finalcut::getColumnWidth(display(row.first())));
    const bool stacked = width + 22 > columns_;
    const std::size_t indent = stacked ? 2 : width + 2;
    for (qsizetype i = 0; i < rows.size(); ++i) {
        const auto &row = rows.at(i);
        if (stacked)
            for (const auto &part : wrapTerminalLine(row.first(), columns_)) line(part, i % 2);
        QString label = stacked ? QString() : row.first();
        for (const auto &physical : row.last().split('\n')) {
            for (const auto &part : wrapTerminalLine(physical, columns_ > indent ? columns_ - indent : 2)) {
                const auto cells = finalcut::getColumnWidth(display(label));
                line(label + QString(static_cast<qsizetype>(indent - cells), QLatin1Char(' ')) + part, i % 2);
                label.clear();
            }
        }
    }
}

void Renderer::table(const QString &title, const QVector<QStringList> &rows)
{
    if (!title.isEmpty()) heading(title);
    if (rows.isEmpty()) return;
    qsizetype columns = 0;
    for (const auto &row : rows) columns = std::max(columns, row.size());
    QVector<std::size_t> widths(columns, 0);
    for (const auto &row : rows)
        for (qsizetype c = 0; c < row.size(); ++c)
            for (const auto &line : wrap(row[c]))
                widths[c] = std::max(widths[c], finalcut::getColumnWidth(display(line)));
    for (qsizetype rowIndex = 0; rowIndex < rows.size(); ++rowIndex) {
        QVector<QStringList> cells;
        qsizetype height = 1;
        for (qsizetype c = 0; c < columns; ++c) {
            cells.append(wrap(rows[rowIndex].value(c)));
            height = std::max(height, cells.constLast().size());
        }
        for (qsizetype y = 0; y < height; ++y) {
            for (qsizetype c = 0; c < columns; ++c) {
                const QString cell = cells[c].value(y);
                result_.text += cell;
                if (c + 1 < columns)
                    result_.text += QString(static_cast<qsizetype>(widths[c] - finalcut::getColumnWidth(display(cell))) + 2, QLatin1Char(' '));
            }
            result_.text += '\n';
            if (rowIndex % 2) result_.shadedLines.append(line_);
            ++line_;
        }
    }
}

void Renderer::content(const DeviceReport::Content &body)
{
    QVector<QStringList> pending;
    for (const auto &item : body.items) {
        if (const auto *field = std::get_if<DeviceReport::Field>(&item)) {
            const auto &fallback = field->action.fallback;
            const auto &value = fallback.isEmpty() ? field->value : fallback;
            pending.append({field->caption, value.isEmpty() ? QStringLiteral("Unavailable") : value});
        } else {
            fields(pending);
            pending.clear();
            const auto &data = std::get<DeviceReport::Table>(item);
            QVector<QStringList> rows;
            if (!data.headers.isEmpty()) rows.append(data.headers);
            for (const auto &row : data.rows) rows.append(row.cells);
            table(data.title, rows);
        }
    }
    fields(pending);
}
}

PropertyPage renderRecord(const DeviceReport::Record &record)
{
    Renderer renderer(0);
    renderer.content(record.body);
    return renderer.take();
}

PropertyPage renderReport(const DeviceReport::Document &doc, std::size_t columns)
{
    Renderer renderer(columns);
    for (const auto &line : doc.preamble) renderer.line(line);
    if (doc.mode == DeviceReport::Document::Mode::Form) {
        QVector<QStringList> rows;
        for (const auto &value : doc.values)
            rows.append({value.label, value.text.isEmpty() ? QStringLiteral("Unavailable") : value.text});
        renderer.fields(rows);
    } else if (doc.mode == DeviceReport::Document::Mode::Rows) {
        QVector<QStringList> rows {doc.summaryHeaders};
        for (const auto &row : doc.rows) rows.append(row.cells);
        renderer.table({}, rows);
    }
    for (const auto &section : doc.sections) {
        if (!section.records.isEmpty()) continue; // Rendered by the native selector.
        renderer.heading(section.title);
        renderer.content(section);
        for (const auto &group : section.subgroups) {
            renderer.heading(group.title);
            renderer.content(group);
        }
        if (!section.footer.isEmpty()) {
            if (columns) {
                for (const auto &part : wrapTerminalLine(section.footer, columns)) renderer.line(part);
            } else renderer.line(section.footer);
        }
    }
    return renderer.take();
}

void setContent(finalcut::FTextView &view, const PropertyPage &content, bool resetScroll)
{
    using namespace finalcut;
    view.setText(display(content.text));
    if (!FTerm::isMonochron()) {
        const auto background = view.getBackgroundColor() == FColor::White ? FColor::LightGray : FColor::White;
        const FColorPair stripe{FColor::Black, background};
        for (int line : content.shadedLines)
            view.addHighlight(static_cast<std::size_t>(line), FTextView::FTextHighlight{0, stripe});
    }
    if (resetScroll) view.scrollToBegin();
}
