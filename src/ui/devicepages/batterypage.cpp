#include "batterypage.h"
#include "powersupplypresentation.h"
#include "propertypage.h"
#include "propertyreport.h"

#include <QApplication>
#include <QClipboard>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

BatteryPage::BatteryPage(QWidget *parent) : QWidget(parent)
{
    const auto widgets = setupPropertyPage(this,
        tr("ℹ️ Battery snapshot for this device"),
        tr("Readings are reported by the kernel and battery firmware. Capacity retention is an estimate from "
           "compatible full/design values, not a complete health assessment. Energy and charge units remain separate. "
           "Reload properties to refresh; no background monitoring or battery settings are changed."),
        tr("Copy Battery properties"));
    notice_ = widgets.notice;
    copyButton_ = widgets.copyButton;
    groups_ = widgets.groups;
    connect(widgets.copyButton, &QPushButton::clicked, this, [this] {
        QApplication::clipboard()->setText(copyText_);
    });
}

void BatteryPage::clear()
{
    while (QLayoutItem *item = groups_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    copyText_.clear();
}

void BatteryPage::setSnapshot(const BatteryProperties &data, const QString &devicePath,
                              bool batteryKind)
{
    clear();
    const PowerSupplyPresentation presentation = powerSupplyPresentation(data, devicePath, batteryKind);
    if (notice_ && copyButton_) {
        notice_->setText(presentation.notice);
        notice_->setToolTip(presentation.noticeTooltip);
        copyButton_->setText(presentation.copyButtonText);
    }

    QStringList copy;
    PropertyReport fieldsReport(groups_, copy);
    for (const PowerSupplyDisplayGroup &section : presentation.groups) {
        auto *form = fieldsReport.group(section.title);
        for (const PowerSupplyDisplayField &entry : section.fields)
            fieldsReport.field(form, entry.caption, entry.value, entry.source);
    }
    fieldsReport.alignCaptions();
    groups_->addStretch();
    copyText_ = copy.join(QLatin1Char('\n'));
}
