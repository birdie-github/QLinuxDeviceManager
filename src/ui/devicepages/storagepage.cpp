#include "storagepage.h"
#include "propertypage.h"
#include "propertyreport.h"
#include <QApplication>
#include <QClipboard>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

StoragePage::StoragePage(QWidget *parent) : QWidget(parent)
{
    hide();
    auto *storageLayout = new QVBoxLayout(this);
    storageNotice_ = plainLabel(tr("ℹ️ Storage snapshot for this device"), this);
    storageLayout->addWidget(storageNotice_);
    auto *storageScroll = new QScrollArea(this);
    storageScroll->setWidgetResizable(true);
    storageScroll->setFrameShape(QFrame::NoFrame);
    auto *report = new QWidget(storageScroll);
    groups_ = new QVBoxLayout(report);
    setReportScrollContent(storageScroll, report);
    storageLayout->addWidget(storageScroll, 1);
    auto *copyStorage = new QPushButton(tr("Copy storage overview"), this);
    storageLayout->addWidget(copyStorage);
    connect(copyStorage, &QPushButton::clicked, this, [this] {
        QApplication::clipboard()->setText(copyText_);
    });
}

void StoragePage::setSnapshot(const QVector<StorageDisplayGroup> &groups,
                              const QString &scope, const QString &notes)
{
    storageNotice_->setToolTip(propertyToolTip(scope + "\n\n" + notes));
    while (QLayoutItem *item = groups_->takeAt(0)) {
        delete item->widget();
        delete item;
    }

    QVector<QGridLayout *> forms;
    QVector<QLabel *> captions;
    for (const StorageDisplayGroup &section : groups) {
        auto *box = new QGroupBox(section.title, groups_->parentWidget());
        auto *form = new QGridLayout(box);
        form->setColumnStretch(1, 1);
        forms.append(form);
        groups_->addWidget(box);
        int row = 0;
        for (const StorageDisplayField &field : section.fields) {
            auto *caption = new QLabel(field.label, box);
            caption->setTextFormat(Qt::PlainText);
            captions.append(caption);
            auto *value = propertyValueLabel(field.value, box);
            const QString tip = field.tooltip.isEmpty()
                ? field.source
                : field.tooltip + QStringLiteral("\n\n") + field.source;
            const QString hint = propertyToolTip(tip);
            caption->setToolTip(hint);
            value->setToolTip(hint);
            form->addWidget(caption, row, 0, Qt::AlignLeading | Qt::AlignTop);
            form->addWidget(value, row++, 1);
        }
    }
    int captionWidth = 0;
    for (const QLabel *caption : captions) captionWidth = qMax(captionWidth, caption->sizeHint().width());
    for (QGridLayout *form : forms) form->setColumnMinimumWidth(0, captionWidth);
    groups_->addStretch();

    copyText_ = storageGroupsText(groups) + (notes.isEmpty() ? QString() : QStringLiteral("\n\n") + notes);
}
