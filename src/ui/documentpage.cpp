#include "documentpage.h"
#include "propertyreport.h"
#include "reporttable.h"
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
using namespace DeviceReport;

struct Grid {
    QGridLayout *layout;
    int row = 0;
    int captionWidth = 0;

    explicit Grid(QWidget *parent) : layout(new QGridLayout(parent))
    {
        layout->setColumnStretch(1, 1);
    }

    void span(QWidget *widget) { layout->addWidget(widget, row++, 0, 1, 2); }

    void pair(const QString &caption, QWidget *widget, const QString &hint = {})
    {
        auto *label = new QLabel(layout->parentWidget());
        label->setTextFormat(Qt::PlainText);
        label->setText(caption);
        label->setToolTip(hint);
        captionWidth = qMax(captionWidth, label->sizeHint().width());
        layout->addWidget(label, row, 0, Qt::AlignLeading | Qt::AlignTop);
        layout->addWidget(widget, row++, 1);
    }

    void render(const Content &content)
    {
        auto *parent = layout->parentWidget();
        for (const auto &item : content.items) {
            if (const auto *field = std::get_if<Field>(&item)) {
                auto *value = propertyValueLabel(field->value, parent);
                value->setFocusPolicy(Qt::StrongFocus);
                value->setToolTip(propertyToolTip(field->source));
                if (field->caption.isEmpty()) span(value);
                else pair(field->caption, value, value->toolTip());
                continue;
            }
            const auto &table = std::get<Table>(item);
            if (!table.title.isEmpty()) span(plainLabel(table.title, parent));
            auto *view = new ReportTable(table.rows.size(), table.headers.size(), parent);
            view->setHorizontalHeaderLabels(table.headers);
            if (table.selectRows) view->setSelectionBehavior(QAbstractItemView::SelectRows);
            for (int r = 0; r < table.rows.size(); ++r) {
                const auto &data = table.rows.at(r);
                const QString hint = propertyToolTip(data.hint);
                for (int c = 0; c < table.headers.size(); ++c) {
                    auto *cell = new QTableWidgetItem(data.cells.value(c));
                    cell->setToolTip(hint);
                    cell->setTextAlignment(Qt::AlignLeading | Qt::AlignTop);
                    view->setItem(r, c, cell);
                }
            }
            span(view);
            view->fitContents();
        }
    }

    void selector(const Section &section, const QString &previous)
    {
        auto *parent = layout->parentWidget();
        auto *combo = new QComboBox(parent);
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(24);
        for (const auto &record : section.records) combo->addItem(record.title, record.id);
        combo->setCurrentIndex(qMax(0, combo->findData(previous)));
        pair(section.selectorLabel, combo);
        auto *body = new QVBoxLayout;
        layout->addLayout(body, row++, 0, 1, 2);
        // Only the selected record owns widgets. The captured vector shares its data.
        const auto show = [body, records = section.records](int index) {
            if (auto *old = body->takeAt(0)) {
                delete old->widget();
                delete old;
            }
            if (index < 0 || index >= records.size()) return;
            auto *pane = new QWidget(body->parentWidget());
            Grid(pane).render(records.at(index).body);
            body->addWidget(pane);
        };
        QObject::connect(combo, &QComboBox::currentIndexChanged, combo, show);
        show(combo->currentIndex());
    }
};
}

DocumentPage::DocumentPage(QWidget *parent)
    : QWidget(parent), widgets_(setupPropertyPage(this, {}, {}, {}, [] {
        PropertyPageOptions options;
        options.headingPolicy = QSizePolicy::Maximum;
        return options;
    }()))
{
    connect(widgets_.copyButton, &QPushButton::clicked, this, [this] {
        QApplication::clipboard()->setText(document_.text());
    });
}

void DocumentPage::clear()
{
    while (auto *item = widgets_.groups->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    document_ = {};
}

void DocumentPage::display(DeviceReport::Document document)
{
    QStringList selected;
    for (auto *combo : findChildren<QComboBox *>()) selected.append(combo->currentData().toString());
    clear();
    document_ = std::move(document);
    widgets_.notice->setText(document_.heading);
    widgets_.notice->setToolTip(document_.hint);
    widgets_.copyButton->setText(document_.copyCaption);
    QVector<QGridLayout *> forms;
    int width = 0, selector = 0;
    for (const auto &section : document_.sections) {
        auto *box = new QGroupBox(section.title, widgets_.groups->parentWidget());
        Grid grid(box);
        grid.render(section);
        if (!section.records.isEmpty()) grid.selector(section, selected.value(selector++));
        if (!section.footer.isEmpty()) grid.span(plainLabel(section.footer, box));
        width = qMax(width, grid.captionWidth);
        forms.append(grid.layout);
        widgets_.groups->addWidget(box);
    }
    for (auto *form : forms) form->setColumnMinimumWidth(0, width);
    widgets_.groups->addStretch();
}
