#include "documentpage.h"
#include "reporttable.h"
#include "reports/valueformat.h"
#include <QApplication>
#include <QClipboard>
#include <QCheckBox>
#include <QEvent>
#include <QFontDatabase>
#include <QComboBox>
#include <QDialog>
#include <QItemSelectionModel>
#include <QPlainTextEdit>
#include <QSet>
#include <QSignalBlocker>
#include <algorithm>
#include <QDialogButtonBox>
#include <QMessageBox>
#include <QScrollArea>
#include <QGridLayout>
#include <QHeaderView>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include <QPointer>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace {
using namespace DeviceReport;

void addChoice(QComboBox *combo, const QString &title, const QString &id, const QString &hint = {})
{
    combo->addItem(title, id);
    const QString text = hint.isEmpty() || hint == title ? title : title + '\n' + hint;
    combo->setItemData(combo->count() - 1, propertyToolTip(text), Qt::ToolTipRole);
}

void setChoice(QComboBox *combo, int index)
{
    combo->setCurrentIndex(index);
    const auto update = [combo] { combo->setToolTip(combo->currentData(Qt::ToolTipRole).toString()); };
    QObject::connect(combo, &QComboBox::currentIndexChanged, combo, update);
    update();
}

void populateTable(ReportTable *view, const Table &table)
{
    view->setRowCount(table.rows.size());
    for (int c = 0; c < table.headers.size(); ++c) {
        const auto headerHint = table.headerHints.value(c);
        if (!headerHint.isEmpty()) view->horizontalHeaderItem(c)->setToolTip(propertyToolTip(headerHint));
        const bool numeric = table.numericColumns.contains(c);
        for (int r = 0; r < table.rows.size(); ++r) {
            const auto &row = table.rows.at(r);
            const auto info = row.info.value(c);
            const auto rawCell = row.cells.value(c);
            auto *cell = new QTableWidgetItem(rawCell);
            if (isPureHexValue(rawCell))
                cell->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
            QString hint = headerHint;
            if (!info.hint.isEmpty()) hint.prepend(info.hint + '\n');
            if (!hint.isEmpty() && !row.hint.isEmpty()) hint += '\n';
            cell->setToolTip(propertyToolTip(hint + row.hint));
            cell->setTextAlignment(numeric ? Qt::AlignRight | Qt::AlignVCenter : Qt::AlignLeading | Qt::AlignTop);
            if (!info.notice.isEmpty()) {
                cell->setText(QStringLiteral("ℹ️ ") + cell->text());
                cell->setData(Qt::UserRole, info.notice);
            }
            view->setItem(r, c, cell);
        }
    }
}

ReportTable *makeTable(const Table &table, QWidget *parent)
{
    auto *view = new ReportTable(0, table.headers.size(), parent);
    view->setHorizontalHeaderLabels(table.headers);
    if (table.stretchLast) view->horizontalHeader()->setStretchLastSection(true);
    if (!table.hint.isEmpty()) view->setToolTip(propertyToolTip(table.hint));
    if (table.selectRows) view->setSelectionBehavior(QAbstractItemView::SelectRows);
    populateTable(view, table);
    if (!table.noticeTitle.isEmpty()) {
        QObject::connect(view, &QTableWidget::itemClicked, view, [view, title = table.noticeTitle](QTableWidgetItem *item) {
            const auto text = item->data(Qt::UserRole).toString();
            if (text.isEmpty()) return;
            auto *box = new QMessageBox(QMessageBox::Information, title, {}, QMessageBox::Ok, view);
            box->setTextFormat(Qt::PlainText);
            box->setText(text);
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->setWindowModality(Qt::WindowModal);
            box->show();
        });
    }
    return view;
}

void emptyLayout(QVBoxLayout *layout)
{
    while (auto *item = layout->takeAt(0)) {
        delete item->widget();
        delete item;
    }
}

// The page scrolls horizontally as a unit. A table can widen the grid, but
// wrapped prose should still fit the viewport at the initial scroll position.
class WrappedLabelItem final : public QObject, public QWidgetItem {
public:
    explicit WrappedLabelItem(QLabel *label) : QWidgetItem(label) {}

    int heightForWidth(int width) const override
    {
        return QWidgetItem::heightForWidth(qMin(width, limit_));
    }

    void setGeometry(const QRect &rect) override
    {
        auto *parent = widget()->parentWidget();
        if (!scroll_) {
            for (auto *p = parent; p; p = p->parentWidget()) {
                scroll_ = qobject_cast<QScrollArea *>(p);
                if (scroll_) {
                    scroll_->viewport()->installEventFilter(this);
                    break;
                }
            }
        }
        QRect bounds = rect;
        if (scroll_ && scroll_->widget()) {
            const auto *content = scroll_->widget();
            const bool rtl = parent->isRightToLeft();
            const int left = parent->mapTo(content, rect.topLeft()).x();
            const int leading = rtl ? content->width() - left - rect.width() : left;
            const int available = scroll_->viewport()->width() - leading;
            const int limit = rect.width() > available ? qMax(minimumSize().width(), available) : QWIDGETSIZE_MAX;
            if (limit_ != limit) {
                limit_ = limit;
                // Invalidate cached height-for-width after this layout pass.
                QTimer::singleShot(0, this, [this] { widget()->updateGeometry(); });
            }
            if (rect.width() > limit_) {
                bounds.setWidth(limit_);
                if (rtl) bounds.moveRight(rect.right());
            }
        }
        QWidgetItem::setGeometry(bounds);
    }

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        // The viewport may change size while the table keeps the page width fixed.
        if (event->type() == QEvent::Resize) widget()->updateGeometry();
        return false;
    }

private:
    QPointer<QScrollArea> scroll_;
    int limit_ = QWIDGETSIZE_MAX;
};

struct Grid {
    DocumentPage *owner;
    QGridLayout *layout;
    int row = 0;
    int captionWidth = 0;

    Grid(DocumentPage *page, QWidget *parent) : owner(page), layout(new QGridLayout(parent))
    {
        layout->setColumnStretch(1, 1);
    }

    void add(QWidget *widget, int column, int span)
    {
        if (auto *label = qobject_cast<QLabel *>(widget); label && label->wordWrap())
            layout->addItem(new WrappedLabelItem(label), row++, column, 1, span);
        else
            layout->addWidget(widget, row++, column, 1, span);
    }

    void span(QWidget *widget) { add(widget, 0, 2); }

    void pair(const QString &caption, QWidget *widget, const QString &hint = {}, const Action &action = {})
    {
        auto *label = new QLabel(layout->parentWidget());
        label->setTextFormat(Qt::PlainText);
        label->setText(caption);
        label->setToolTip(hint);
        QWidget *heading = label;
        if (action.id != ActionId::None) {
            heading = new QWidget(layout->parentWidget());
            auto *line = new QHBoxLayout(heading);
            line->setContentsMargins(0, 0, 0, 0);
            line->addWidget(label);
            auto *button = new QPushButton(action.caption, heading);
            button->setAutoDefault(false);
            button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            button->setToolTip(propertyToolTip(action.hint));
            button->setEnabled(action.enabled);
            line->addWidget(button);
            // Dispatch after the input event. A rebuild destroys this button,
            // invalidating any action queued for the previous snapshot.
            QObject::connect(button, &QPushButton::clicked, owner,
                [page = owner, id = action.id, guard = QPointer<QPushButton>(button)] {
                    QTimer::singleShot(0, page, [page, id, guard] {
                        if (guard && guard->isEnabled()) emit page->actionRequested(id);
                    });
                });
        }
        captionWidth = qMax(captionWidth, heading->sizeHint().width());
        layout->addWidget(heading, row, 0, Qt::AlignLeading | Qt::AlignTop);
        add(widget, 1, 1);
    }

    void render(const Content &content)
    {
        auto *parent = layout->parentWidget();
        for (const auto &item : content.items) {
            if (const auto *field = std::get_if<Field>(&item)) {
                if (field->action.id == ActionId::CopyValue) {
                    const auto &action = field->action;
                    auto *button = new QPushButton(action.caption, parent);
                    button->setAccessibleName(action.accessibleName);
                    button->setEnabled(action.enabled);
                    button->setAutoDefault(false);
                    button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
                    button->setToolTip(propertyToolTip(action.hint));
                    QObject::connect(button, &QPushButton::clicked, button, [text = field->value] {
                        QApplication::clipboard()->setText(text);
                    });
                    pair(field->caption, button, propertyToolTip(field->source));
                    continue;
                }
                auto *value = propertyValueLabel(field->value, parent);
                if (isPureHexValue(field->value))
                    value->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
                value->setFocusPolicy(Qt::StrongFocus);
                value->setToolTip(propertyToolTip(field->source));
                if (field->caption.isEmpty()) span(value);
                else {
                    if (field->action.id != ActionId::None) value->setAlignment(Qt::AlignLeading | Qt::AlignVCenter);
                    pair(field->caption, value, value->toolTip(), field->action);
                }
                continue;
            }
            const auto &table = std::get<Table>(item);
            if (!table.title.isEmpty()) span(plainLabel(table.title, parent));
            auto *view = makeTable(table, parent);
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
        for (const auto &record : section.records) addChoice(combo, record.title, record.id);
        setChoice(combo, qMax(0, combo->findData(previous)));
        pair(section.selectorLabel, combo);
        auto *body = new QVBoxLayout;
        layout->addLayout(body, row++, 0, 1, 2);
        // Only the selected record owns widgets. The captured vector shares its data.
        const auto show = [page = owner, body, records = section.records](int index) {
            if (auto *old = body->takeAt(0)) {
                delete old->widget();
                delete old;
            }
            if (index < 0 || index >= records.size()) return;
            auto *pane = new QWidget(body->parentWidget());
            Grid(page, pane).render(records.at(index).body);
            body->addWidget(pane);
        };
        QObject::connect(combo, &QComboBox::currentIndexChanged, combo, show);
        show(combo->currentIndex());
    }
};

void renderBody(DocumentPage *owner, QVBoxLayout *groups, const Body &body, const QStringList &selected = {},
                QVector<QGridLayout *> *renderedForms = nullptr)
{
    QVector<QGridLayout *> forms;
    int width = 0, selector = 0;
    for (const auto &section : body.sections) {
        auto *box = new QGroupBox(QString(section.title).replace("&", "&&"), groups->parentWidget());
        if (!section.hint.isEmpty()) box->setToolTip(propertyToolTip(section.hint));
        Grid grid(owner, box);
        grid.render(section);
        for (const auto &group : section.subgroups) {
            auto *nested = new QGroupBox(QString(group.title).replace("&", "&&"), box);
            Grid child(owner, nested);
            child.render(group);
            width = qMax(width, child.captionWidth);
            forms.append(child.layout);
            grid.span(nested);
        }
        if (!section.records.isEmpty()) grid.selector(section, selected.value(selector++));
        if (!section.footer.isEmpty()) {
            auto *footer = plainLabel(section.footer, box);
            footer->setToolTip(propertyToolTip(section.footerHint));
            grid.span(footer);
        }
        width = qMax(width, grid.captionWidth);
        forms.append(grid.layout);
        groups->addWidget(box);
    }
    for (auto *form : forms) form->setColumnMinimumWidth(0, width);
    if (renderedForms) *renderedForms = std::move(forms);
    groups->addStretch();
}
}

DocumentPage::DocumentPage(QTabWidget *tabs)
    : QWidget(tabs), tabs_(tabs), widgets_(setupPropertyPage(this))
{
}

QString DocumentPage::copyText() const
{
    return document_.text(advanced_ && advanced_->isChecked());
}

void DocumentPage::alignCaptions(const QVector<DocumentPage *> &pages)
{
    int width = 0;
    for (const auto *page : pages)
        for (const auto *form : page->forms_) width = qMax(width, form->columnMinimumWidth(0));
    for (const auto *page : pages)
        for (auto *form : page->forms_) form->setColumnMinimumWidth(0, width);
}

void DocumentPage::clear()
{
    clearContents();
    displayHeader(document_);
}

void DocumentPage::clearContents()
{
    forms_.clear();
    rows_ = nullptr;
    inlineDetails_ = nullptr;
    picker_ = nullptr;
    advanced_ = nullptr;
    editor_ = nullptr;
    source_ = nullptr;
    delete selector_;
    selector_ = nullptr;
    delete copySelected_;
    copySelected_ = nullptr;
    delete details_;
    details_ = nullptr;
    selected_ = -1;
    emptyLayout(widgets_.groups);
    document_ = {};
}

void DocumentPage::displayHeader(const DeviceReport::Document &document)
{
    const bool visible = !document.notice.isEmpty();
    const QString hint = propertyToolTip(document.hint);
    const int index = tabs_->indexOf(this);
    if (index >= 0) tabs_->setTabToolTip(index, hint);
    widgets_.notice->setText(visible ? QStringLiteral("ℹ️ ") + document.notice : QString());
    widgets_.notice->setToolTip(visible ? hint : QString());
    widgets_.notice->setVisible(visible);

    // The page already supplies the top inset when groups start the report.
    const bool groupsFirst = document.mode == DeviceReport::Document::Mode::Report && !visible;
    widgets_.groups->setContentsMargins(-1, groupsFirst ? 0 : -1, -1, -1);
}

void DocumentPage::display(DeviceReport::Document document)
{
    using Mode = DeviceReport::Document::Mode;
    const bool values = document.mode == Mode::Values;
    displayHeader(document);
    widgets_.scroll->setVisible(!values);
    if (values) {
        displayValues(std::move(document));
        return;
    }
    if (document.mode == Mode::Rows) {
        displayRows(std::move(document));
        return;
    }
    const QString previous = selected_ >= 0 ? document_.entries.at(selected_).id : QString();
    QStringList selected;
    for (auto *combo : findChildren<QComboBox *>()) selected.append(combo->currentData().toString());
    clearContents();
    document_ = std::move(document);
    const auto &doc = std::as_const(document_);
    if (doc.mode == DeviceReport::Document::Mode::Report) {
        renderBody(this, widgets_.groups, doc, selected, &forms_);
        return;
    }

    copySelected_ = new QPushButton(doc.copySelected, this);
    widgets_.actions->insertWidget(0, copySelected_);
    connect(copySelected_, &QPushButton::clicked, this, [this] {
        if (selected_ >= 0) QApplication::clipboard()->setText(document_.entries.at(selected_).copyText);
    });
    int retained = -1, preferred = -1;
    for (int i = 0; i < doc.entries.size(); ++i) {
        const auto &id = doc.entries.at(i).id;
        if (!previous.isEmpty() && id == previous) retained = i;
        if (!doc.preferredId.isEmpty() && id == doc.preferredId) preferred = i;
    }
    const int initial = retained >= 0 ? retained : qMax(0, preferred);
    if (doc.mode == DeviceReport::Document::Mode::Summary) {
        Table table(doc.summaryHeaders);
        table.selectRows = true;
        for (const auto &entry : doc.entries) table.rows.append(Row{entry.cells, entry.hint, {}});
        auto *view = makeTable(table, widgets_.groups->parentWidget());
        view->setSelectionMode(QAbstractItemView::SingleSelection);
        widgets_.groups->addWidget(view);
        widgets_.groups->addStretch();
        view->fitContents();
        details_ = new QPushButton(doc.detailsAction, this);
        widgets_.actions->insertWidget(0, details_);
        if (!doc.entries.isEmpty()) view->setCurrentCell(initial, 0);
        connect(view, &QTableWidget::currentCellChanged, this, [this](int row) { select(row); });
        connect(view, &QTableWidget::cellDoubleClicked, this, [this] { showDetails(); });
        connect(details_, &QPushButton::clicked, this, &DocumentPage::showDetails);
        select(view->currentRow());
    } else {
        selector_ = new QWidget(this);
        auto *layout = new QHBoxLayout(selector_);
        layout->setContentsMargins(0, 0, 0, 0);
        auto *label = new QLabel(doc.selectorLabel, selector_);
        auto *combo = new QComboBox(selector_);
        label->setBuddy(combo);
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(24);
        layout->addWidget(label);
        layout->addWidget(combo, 1);
        widgets_.layout->insertWidget(1, selector_);
        for (const auto &entry : doc.entries) addChoice(combo, entry.title, entry.id, entry.hint);
        setChoice(combo, initial);
        connect(combo, &QComboBox::currentIndexChanged, this, &DocumentPage::select);
        select(combo->currentIndex());
    }
}

void DocumentPage::select(int index)
{
    selected_ = index >= 0 && index < document_.entries.size() ? index : -1;
    copySelected_->setEnabled(selected_ >= 0);
    if (details_) {
        details_->setEnabled(selected_ >= 0);
        return;
    }
    emptyLayout(widgets_.groups);
    if (selected_ >= 0) renderBody(this, widgets_.groups, document_.entries.at(selected_));
    else {
        widgets_.groups->addWidget(plainLabel(document_.emptyText, widgets_.groups->parentWidget()));
        widgets_.groups->addStretch();
    }
}

void DocumentPage::showDetails()
{
    if (selected_ < 0) return;
    const auto &entry = document_.entries.at(selected_);
    auto *dialog = new QDialog(this);
    dialog->setWindowFlag(Qt::WindowMaximizeButtonHint);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(document_.detailsTitle);
    applySessionDialogSize(dialog, QStringLiteral("report_details"), 0.42, 0.55, {760, 560}, {960, 760});
    auto *layout = new QVBoxLayout(dialog);
    auto *scroll = new QScrollArea(dialog);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *page = new QWidget(scroll);
    renderBody(this, new QVBoxLayout(page), entry);
    setReportScrollContent(scroll, page);
    layout->addWidget(scroll, 1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *copy = buttons->addButton(document_.detailsCopy, QDialogButtonBox::ActionRole);
    // Reloading the parent must not change what this open dialog copies.
    connect(copy, &QPushButton::clicked, dialog, [text = entry.copyText] {
        QApplication::clipboard()->setText(text);
    });
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog->open();
}

void DocumentPage::updateDetails()
{
    if (!inlineDetails_ || !rows_) return;
    const int row = rows_->currentRow();
    const QString text = row >= 0 && row < document_.rows.size()
        ? document_.rows.at(row).copyText : QString();
    if (inlineDetails_->toPlainText() != text) inlineDetails_->setPlainText(text);
}

void DocumentPage::displayRows(DeviceReport::Document document)
{
    const bool reuse = rows_ && document_.summaryHeaders == document.summaryHeaders
        && document_.hasRowDetails == document.hasRowDetails;
    if (!reuse) {
        clearContents();
        rows_ = new ReportTable(0, document.summaryHeaders.size(), widgets_.groups->parentWidget());
        rows_->setHorizontalHeaderLabels(document.summaryHeaders);
        rows_->setSelectionBehavior(QAbstractItemView::SelectRows);
        rows_->setSelectionMode(QAbstractItemView::ExtendedSelection);
        widgets_.groups->addWidget(rows_);
        if (document.hasRowDetails) {
            inlineDetails_ = new QPlainTextEdit(widgets_.groups->parentWidget());
            inlineDetails_->setReadOnly(true);
            widgets_.groups->addWidget(inlineDetails_, 1);
            connect(rows_, &QTableWidget::currentCellChanged, this, &DocumentPage::updateDetails);
        } else widgets_.groups->addStretch();

        copySelected_ = new QPushButton(this);
        widgets_.actions->insertWidget(0, copySelected_);
        connect(rows_->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
            if (rows_) copySelected_->setEnabled(rows_->selectionModel()->hasSelection());
        });
        connect(copySelected_, &QPushButton::clicked, this, [this] {
            auto indexes = rows_->selectionModel()->selectedRows();
            std::sort(indexes.begin(), indexes.end(), [](const QModelIndex &a, const QModelIndex &b) {
                return a.row() < b.row();
            });
            QStringList lines = document_.copyIntroduction();
            for (const auto &index : std::as_const(indexes))
                lines.append(document_.rows.at(index.row()).clipboardText());
            QApplication::clipboard()->setText(lines.join("\n\n"));
        });
    }
    copySelected_->setText(document.copySelected);

    // A provider may change the scope note without changing any shared rows.
    if (reuse && document_.rows.constData() == document.rows.constData()
        && document_.rows.size() == document.rows.size()) {
        document_ = std::move(document);
        return;
    }

    QSet<QString> selected;
    for (const auto &index : rows_->selectionModel()->selectedRows())
        selected.insert(document_.rows.at(index.row()).id);
    const int current = rows_->currentRow();
    const QString id = current < 0 ? QString() : document_.rows.at(current).id;
    document_ = std::move(document);
    const auto &records = std::as_const(document_).rows;
    const QSignalBlocker blocker(rows_);
    rows_->setRowCount(0);
    Table table(document_.summaryHeaders);
    table.rows = records;
    populateTable(rows_, table);
    int restore = -1;
    QItemSelection selection;
    for (int r = 0; r < records.size(); ++r) {
        const auto &entry = records.at(r);
        if (entry.id == id) restore = r;
        if (selected.contains(entry.id))
            selection.select(rows_->model()->index(r, 0), rows_->model()->index(r, rows_->columnCount() - 1));
    }
    if (!selection.isEmpty()) rows_->selectionModel()->select(selection, QItemSelectionModel::Select);
    if (restore >= 0) rows_->setCurrentCell(restore, 0, QItemSelectionModel::NoUpdate);
    else if (inlineDetails_ && !records.isEmpty()) {
        if (selection.isEmpty()) rows_->setCurrentCell(0, 0);
        else rows_->setCurrentCell(selection.first().top(), 0, QItemSelectionModel::NoUpdate);
    }
    copySelected_->setEnabled(rows_->selectionModel()->hasSelection());
    updateDetails();
    rows_->fitContents();
}

void DocumentPage::displayValues(DeviceReport::Document document)
{
    // Reuse the editor so reloading an unchanged snapshot preserves the cursor,
    // text selection, scroll position and advanced filter.
    const bool picker = !document.selectorLabel.isEmpty();
    if (editor_ && picker == (picker_ != nullptr)) {
        document_ = std::move(document);
        refreshPicker();
        return;
    }
    clearContents();
    document_ = std::move(document);
    selector_ = new QWidget(this);
    auto *layout = new QVBoxLayout(selector_);
    layout->setContentsMargins(0, 0, 0, 0);
    widgets_.layout->insertWidget(1, selector_, 1);
    if (picker) {
        auto *label = new QLabel(document_.selectorLabel, selector_);
        picker_ = new QComboBox(selector_);
        picker_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        picker_->setMinimumContentsLength(24);
        label->setBuddy(picker_);
        layout->addWidget(label);
        layout->addWidget(picker_);
        connect(picker_, &QComboBox::currentIndexChanged, this, &DocumentPage::showValue);
    }
    editor_ = new QPlainTextEdit(selector_);
    editor_->setReadOnly(true);
    layout->addWidget(editor_, 1);
    if (picker) {
        source_ = plainLabel({}, selector_);
        layout->addWidget(source_);
        advanced_ = new QCheckBox(document_.advancedCaption, selector_);
        layout->addWidget(advanced_);
        connect(advanced_, &QCheckBox::toggled, this, &DocumentPage::refreshPicker);
        auto *actions = new QHBoxLayout;
        auto *selection = new QPushButton(document_.copySelected, selector_);
        auto *value = new QPushButton(document_.copyValue, selector_);
        selection->setEnabled(false);
        connect(editor_, &QPlainTextEdit::copyAvailable, selection, &QPushButton::setEnabled);
        connect(selection, &QPushButton::clicked, editor_, &QPlainTextEdit::copy);
        connect(value, &QPushButton::clicked, this, [this] {
            QApplication::clipboard()->setText(editor_->toPlainText());
        });
        for (auto *button : {selection, value}) actions->addWidget(button);
        actions->addStretch();
        layout->addLayout(actions);
    }
    refreshPicker();
}

void DocumentPage::refreshPicker()
{
    if (picker_) {
        const QSignalBlocker blocker(picker_);
        const auto previous = picker_->currentData();
        picker_->clear();
        const auto &values = std::as_const(document_).values;
        for (bool unavailable : {false, true}) {
            bool separator = unavailable && picker_->count() > 0;
            for (int i = 0; i < values.size(); ++i) {
                const auto &value = values.at(i);
                if (value.advanced && !advanced_->isChecked()) continue;
                const bool hasStatus = !value.status.isEmpty();
                if (hasStatus != unavailable) continue;
                if (separator) {
                    picker_->insertSeparator(picker_->count());
                    separator = false;
                }
                const auto label = unavailable ? QCoreApplication::translate("PropertiesDialog", "%1 (%2)").arg(value.label, value.status) : value.label;
                addChoice(picker_, label, value.id);
                picker_->setItemData(picker_->count() - 1, i, Qt::UserRole + 1);
            }
        }
        const int index = previous.isValid() ? picker_->findData(previous) : -1;
        picker_->setCurrentIndex(index < 0 ? 0 : index);
    }
    showValue();
}

void DocumentPage::selectPreferredValue()
{
    if (!picker_ || document_.preferredId.isEmpty()) return;
    const int index = picker_->findData(document_.preferredId);
    if (index >= 0) picker_->setCurrentIndex(index);
}

void DocumentPage::showValue()
{
    int index = 0;
    if (picker_) {
        picker_->setToolTip(picker_->currentData(Qt::ToolTipRole).toString());
        const auto selected = picker_->currentData(Qt::UserRole + 1);
        index = selected.isValid() ? selected.toInt() : -1;
    }
    if (index < 0 || index >= document_.values.size()) {
        editor_->clear();
        if (source_) source_->clear();
        return;
    }
    const auto &value = document_.values.at(index);
    const bool fixed = value.preformatted || isPureHexValue(value.text);
    editor_->setFont(fixed ? QFontDatabase::systemFont(QFontDatabase::FixedFont) : QApplication::font());
    editor_->setLineWrapMode(value.preformatted ? QPlainTextEdit::NoWrap : QPlainTextEdit::WidgetWidth);
    if (editor_->toPlainText() != value.text) editor_->setPlainText(value.text);
    if (source_) source_->setText(value.source);
}
