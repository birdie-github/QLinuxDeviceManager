#include "dmipage.h"
#include "commonproperties.h"
#include "propertypage.h"
#include "propertyreport.h"
#include "reporttable.h"
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QVBoxLayout>

SystemDmiPage::SystemDmiPage(QWidget *parent) : QWidget(parent)
{
    const auto page = reportPageLayout(this);
    contents_ = page.contents;
    rebuild();
}

int SystemDmiPage::captionWidthHint() const
{
    int width = 0;
    for (const QString &caption : {tr("Status"), tr("Details")})
        width = qMax(width, QLabel(caption).sizeHint().width());
    return width;
}

void SystemDmiPage::setCaptionWidth(int width)
{
    captionWidth_ = width;
    rebuild();
}

void SystemDmiPage::setSnapshot(const SystemProperties &snapshot)
{
    snapshot_ = snapshot;
    rebuild();
}

void SystemDmiPage::rebuild()
{
    while (QLayoutItem *item = contents_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    copyText_.clear();

    QStringList copy;
    const auto makeGroup = [&](const QString &title) {
        auto *box = new QGroupBox(title, contents_->parentWidget());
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
        copy.append(caption + QStringLiteral(": ") + text);
    };

    const bool collected = !snapshot_.values.isEmpty() || !snapshot_.dmi.source.isEmpty();
    const SmbiosTable &dmi = snapshot_.dmi;

    if (!collected) {
        auto *layout = makeGroup(tr("SMBIOS / DMI table"));
        auto *form = makeForm(layout);
        addField(form, tr("Status"), tr("Not collected"));
    } else if (dmi.status.state != ReadState::Available) {
        auto *layout = makeGroup(tr("SMBIOS / DMI table"));
        auto *form = makeForm(layout);
        const QString statusText = administrativeReadValue(dmi.status);
        addField(form, tr("Status"), statusText, dmi.source);
        const QString hint = administrativeReadHint(dmi.status);
        if (!hint.isEmpty())
            addField(form, tr("Details"), hint, dmi.source);
    } else if (dmi.records.isEmpty()) {
        auto *layout = makeGroup(tr("SMBIOS / DMI table"));
        auto *form = makeForm(layout);
        addField(form, tr("Status"), tr("No SMBIOS structures decoded"), dmi.source);
    } else {
        const QLocale locale;
        QString title = dmi.version.isEmpty()
            ? tr("SMBIOS / DMI structures (%1 entries · %2 bytes)")
                  .arg(locale.toString(dmi.records.size()), locale.toString(dmi.rawBytes))
            : tr("SMBIOS %1 — %2 structures (%3 bytes)")
                  .arg(dmi.version, locale.toString(dmi.records.size()), locale.toString(dmi.rawBytes));
        auto *layout = makeGroup(title);

        const QStringList headers {tr("Type"), tr("Handle"), tr("Details")};
        auto *table = new ReportTable(static_cast<int>(dmi.records.size()), 3, layout->parentWidget());
        table->horizontalHeader()->setStretchLastSection(true);
        table->setHorizontalHeaderLabels(headers);
        table->setSelectionBehavior(QAbstractItemView::SelectItems);
        layout->addWidget(table);
        copy.append(headers.join(QLatin1Char('\t')));

        for (qsizetype row = 0; row < dmi.records.size(); ++row) {
            const SmbiosRecord &rec = dmi.records.at(row);
            const QString typeCol = QStringLiteral("%1 — %2").arg(rec.type).arg(rec.typeName);
            const QString handleCol = QStringLiteral("0x%1").arg(rec.handle, 4, 16, QLatin1Char('0'));
            const QString detailsCol = rec.summary;

            QStringList tipLines;
            tipLines.append(tr("SMBIOS Type %1 (%2) · Handle %3 · %4 bytes")
                                .arg(rec.type).arg(rec.typeName, handleCol).arg(rec.formattedLength));
            if (!rec.details.isEmpty())
                tipLines.append(rec.details);
            tipLines.append(dmi.source);
            const QString tooltip = propertyToolTip(tipLines.join(QLatin1Char('\n')));

            const QStringList cols {typeCol, handleCol, detailsCol};
            for (int col = 0; col < 3; ++col) {
                auto *item = new QTableWidgetItem(cols.at(col));
                item->setToolTip(tooltip);
                item->setTextAlignment(Qt::AlignLeading | Qt::AlignTop);
                table->setItem(static_cast<int>(row), col, item);
            }
            QString copyDetails = detailsCol;
            copyDetails.replace(QLatin1Char('\n'), QStringLiteral("\n\t\t"));
            copy.append(QStringList{typeCol, handleCol, copyDetails}.join(QLatin1Char('\t')));
        }
        table->fitContents();
    }

    contents_->addStretch();
    copyText_ = copy.join(QLatin1Char('\n'));
}

QString SystemDmiPage::copyText() const
{
    return copyText_;
}
