#include "rampage.h"
#include "propertypage.h"
#include "propertyreport.h"
#include "propertytext.h"
#include "reporttable.h"
#include "systemreport.h"
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QVBoxLayout>

namespace {
QString combineSources(const QStringList &sources)
{
    QStringList nonEmpty;
    for (const QString &source : sources)
        if (!source.trimmed().isEmpty() && !nonEmpty.contains(source)) nonEmpty.append(source);
    return nonEmpty.join('\n');
}
} // namespace

SystemRamPage::SystemRamPage(QWidget *parent) : QWidget(parent)
{
    const auto page = reportPageLayout(this);
    contents_ = page.contents;
    rebuild();
}

int SystemRamPage::captionWidthHint() const
{
    int width = 0;
    for (const QString &caption : {tr("Installed"), tr("Usable"), tr("Type"),
                                   tr("Configured"), tr("Array"), tr("ECC")})
        width = qMax(width, QLabel(caption).sizeHint().width());
    return width;
}

void SystemRamPage::setCaptionWidth(int width)
{
    captionWidth_ = width;
    rebuild();
}

void SystemRamPage::setSnapshot(const SystemProperties &snapshot)
{
    snapshot_ = snapshot;
    rebuild();
}

void SystemRamPage::rebuild()
{
    while (QLayoutItem *item = contents_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    copyText_.clear();

    QStringList copy;
    const auto makeGroup = [&](const QString &title) {
        auto *box = new QGroupBox(title, this);
        auto *layout = new QVBoxLayout(box);
        contents_->addWidget(box);
        if (!copy.isEmpty()) copy.append(QString());
        copy.append(title);
        return layout;
    };
    const auto makeForm = [&](QVBoxLayout *parent) {
        auto *widget = new QWidget(parent->parentWidget());
        auto *form = new QGridLayout(widget);
        form->setContentsMargins(0, 0, 0, 0);
        form->setColumnStretch(1, 1);
        if (captionWidth_ > 0) form->setColumnMinimumWidth(0, captionWidth_);
        parent->addWidget(widget);
        return form;
    };
    const auto addField = [&](QGridLayout *form, const QString &caption, const QString &text,
                              const QString &source = QString()) {
        auto *name = new QLabel(caption, form->parentWidget());
        name->setTextFormat(Qt::PlainText);
        auto *value = propertyValueLabel(text, form->parentWidget());
        const QString hint = propertyToolTip(source);
        name->setToolTip(hint);
        value->setToolTip(hint);
        const int row = form->rowCount();
        form->addWidget(name, row, 0, Qt::AlignLeading | Qt::AlignTop);
        form->addWidget(value, row, 1);
        copy.append(caption + ": " + text);
    };

    const bool collected = !snapshot_.values.isEmpty();

    // Memory summary
    auto *summaryLayout = makeGroup(tr("Memory summary"));
    auto *summaryForm = makeForm(summaryLayout);
    if (!collected) {
        addField(summaryForm, tr("Installed"), tr("Not collected"));
        addField(summaryForm, tr("Usable"), tr("Not collected"));
    } else {
        addField(summaryForm, tr("Installed"),
                 systemRamInstalledSummary(snapshot_),
                 combineSources({snapshot_.sources.value(QStringLiteral("physical_memory")),
                                 systemMemoryScope()}));
        addField(summaryForm, tr("Usable"),
                 systemRamSummaryValue(snapshot_, QStringLiteral("memory")),
                 combineSources({snapshot_.sources.value(QStringLiteral("memory")),
                                 tr("System reserved is reported physical RAM minus Linux MemTotal. "
                                    "It includes all memory unavailable to Linux, not just firmware reservations. "
                                    "It is omitted if physical capacity is unavailable or smaller than usable RAM.")}));

        const QString type = systemRamTypeSummary(snapshot_);
        if (!type.isEmpty()) {
            addField(summaryForm, tr("Type"), type,
                     combineSources({snapshot_.sources.value(QStringLiteral("memory_devices")),
                                     systemMemoryScope()}));
        }
        const QString configured = systemRamConfiguredSummary(snapshot_);
        if (!configured.isEmpty()) {
            addField(summaryForm, tr("Configured"), configured,
                     combineSources({tr("Negotiated memory transfer rate and configured voltage reported across populated firmware records."),
                                     snapshot_.sources.value(QStringLiteral("memory_devices")),
                                     systemMemoryScope()}));
        }
        const QString array = systemRamArraySummary(snapshot_);
        if (!array.isEmpty()) {
            addField(summaryForm, tr("Array"), array,
                     combineSources({QStringLiteral("libudev: dmi/id MEMORY_ARRAY_{MAX_CAPACITY,LOCATION}"),
                                     systemMemoryScope()}));
        }
        const QString ecc = systemRamEccSummary(snapshot_);
        if (!ecc.isEmpty()) {
            QStringList eccSources {systemRamEccDetails(snapshot_) + QLatin1Char('\n')};
            eccSources.append(QStringLiteral("libudev: dmi/id MEMORY_ARRAY_ERROR_CORRECTION"));
            if (!snapshot_.memoryDevices.edac.source.isEmpty())
                eccSources.append(snapshot_.memoryDevices.edac.source);
            addField(summaryForm, tr("ECC"), ecc, combineSources(eccSources));
        }
    }

    // Memory devices
    auto *devicesLayout = makeGroup(systemMemoryHeading());
    devicesLayout->parentWidget()->setToolTip(propertyToolTip(combineSources({
        snapshot_.sources.value(QStringLiteral("memory_devices")),
        systemMemoryScope()
    })));
    if (!collected) {
        devicesLayout->addWidget(propertyValueLabel(tr("Not collected"), devicesLayout->parentWidget()));
    } else {
        const auto table = systemMemoryDeviceTable(snapshot_);
        if (table.rows.isEmpty()) {
            auto *msg = propertyValueLabel(table.status, devicesLayout->parentWidget());
            msg->setToolTip(propertyToolTip(combineSources({
                snapshot_.sources.value(QStringLiteral("memory_devices")),
                systemMemoryScope()
            })));
            devicesLayout->addWidget(msg);
            copy.append(table.status);
        } else {
            auto *view = new ReportTable(table.rows.size(), table.headers.size(), devicesLayout->parentWidget());
            view->setHorizontalHeaderLabels(table.headers);
            copy.append(table.headers.join('\t'));
            for (int row = 0; row < table.rows.size(); ++row) {
                const QStringList &cells = table.rows.at(row);
                const QString rowTip = propertyToolTip(table.rowTooltips.value(row));
                for (int col = 0; col < cells.size(); ++col) {
                    auto *item = new QTableWidgetItem(cells.at(col));
                    item->setToolTip(rowTip);
                    view->setItem(row, col, item);
                }
                copy.append(cells.join('\t'));
            }
            view->fitContents();
            devicesLayout->addWidget(view);
        }
    }

    contents_->addStretch();
    copyText_ = copy.join('\n');
}

QString SystemRamPage::copyText() const
{
    return copyText_;
}
