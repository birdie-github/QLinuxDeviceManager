#include "receivers/gui/documentpage.h"
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTabWidget>
#include <cstdio>
#include <utility>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    using namespace DeviceReport;
    QTabWidget tabs;
    auto *page = new DocumentPage(&tabs);
    tabs.addTab(page, "Fixture");
    Document doc;
    auto *section = doc.group("Wide report");
    const QString prose = QStringLiteral("Readable wrapped text. ").repeated(20);
    section->field("Note", prose);
    QStringList headers;
    for (int i = 0; i < 12; ++i) headers.append(QStringLiteral("Long column heading %1").arg(i));
    Table table(headers);
    table.rows.append(Row{headers, {}, {}});
    section->table(std::move(table));
    section->selectorLabel = "Choose";
    section->records.append(Record{"first", "A&B <test>", {}});
    section->records.append(Record{"second", "Second record", {}});
    page->display(std::move(doc));
    tabs.resize(650, 500);
    tabs.show();
    auto *scroll = page->findChild<QScrollArea *>();
    QLabel *note = nullptr;
    for (auto *label : page->findChildren<QLabel *>())
        if (label->text() == prose) note = label;
    if (!scroll || !note) return 1;

    int previous = 0;
    for (int width : {650, 850}) {
        tabs.resize(width, 500);
        // Allow queued column fitting and height-for-width updates to settle.
        for (int step = 0; step < 12; ++step) app.processEvents();
        const int left = note->mapTo(scroll->widget(), QPoint()).x();
        if (scroll->horizontalScrollBar()->maximum() <= 0 || note->width() <= previous
            || left + note->width() > scroll->viewport()->width()
            || note->height() < note->heightForWidth(note->width())) {
            std::fprintf(stderr, "Wrapped label did not fit at width %d\n", width);
            return 2;
        }
        previous = note->width();
    }
    auto *combo = page->findChild<QComboBox *>();
    if (!combo || combo->toolTip() != "<qt>A&amp;B &lt;test&gt;</qt>"
        || combo->itemData(0, Qt::ToolTipRole).toString() != combo->toolTip()) return 3;
    combo->setCurrentIndex(1);
    if (combo->toolTip() != "<qt>Second record</qt>") return 4;

    Document values;
    values.mode = Document::Mode::Values;
    values.selectorLabel = "Property";
    values.values.append(Value{"key", "Property name", "Text", {}, "Unavailable"});
    page->display(std::move(values));
    combo = page->findChild<QComboBox *>();
    if (!combo || combo->toolTip() != "<qt>Property name (Unavailable)</qt>") return 5;

    Document summary;
    summary.mode = Document::Mode::Summary;
    summary.summaryHeaders = {"Name"};
    summary.detailsAction = "Open details";
    summary.detailsTitle = "Record details";
    Entry entry;
    entry.cells = {"Fixture"};
    summary.entries.append(std::move(entry));
    page->display(std::move(summary));
    for (auto *button : page->findChildren<QPushButton *>())
        if (button->text() == "Open details") button->click();
    auto *dialog = page->findChild<QDialog *>();
    if (!dialog || !dialog->isModal() || !dialog->windowFlags().testFlag(Qt::WindowMaximizeButtonHint))
        return 6;
    dialog->reject();
    return 0;
}
