#include "powerclockspage.h"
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

SystemPowerClocksPage::SystemPowerClocksPage(QWidget *parent) : QWidget(parent)
{
    const auto page = reportPageLayout(this);
    contents_ = page.contents;
    rebuild();
}

int SystemPowerClocksPage::captionWidthHint() const
{
    int width = 0;
    for (const QString &caption : {tr("Driver"), tr("Policy"), tr("Range"),
                                   tr("Frequencies"), tr("Performance scale"), tr("Core ranking")})
        width = qMax(width, QLabel(caption).sizeHint().width());
    return width;
}

void SystemPowerClocksPage::setCaptionWidth(int width)
{
    captionWidth_ = width;
    rebuild();
}

void SystemPowerClocksPage::setSnapshot(const SystemProperties &snapshot)
{
    snapshot_ = snapshot;
    rebuild();
}

void SystemPowerClocksPage::rebuild()
{
    while (QLayoutItem *item = contents_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    copyText_.clear();

    QStringList copy;
    const auto makeGroup = [&](const QString &title, QVBoxLayout *parent) {
        auto *box = new QGroupBox(title, parent->parentWidget());
        auto *layout = new QVBoxLayout(box);
        parent->addWidget(box);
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
    const CpuPowerInfo &power = snapshot_.cpuPower;

    // Frequency scaling (P-states): common Driver + one nested QGroupBox per distinct core group.
    auto *scalingLayout = makeGroup(tr("Frequency scaling (P-states)"), contents_);
    if (!collected) {
        auto *form = makeForm(scalingLayout);
        addField(form, tr("Driver"), tr("Not collected"));
    } else if (power.frequencyGroups.isEmpty()) {
        auto *form = makeForm(scalingLayout);
        addField(form, tr("Driver"), tr("Unavailable"), power.scalingSource);
    } else {
        auto *driverForm = makeForm(scalingLayout);
        addField(driverForm, tr("Driver"),
                 power.scalingDriver.isEmpty() ? tr("Unavailable") : power.scalingDriver,
                 power.scalingSource);

        const Attribute sockets = snapshot_.values.value("sockets");
        const bool showPackage = sockets.state != ReadState::Available || sockets.value.toUInt() != 1;
        const int totalGroups = power.frequencyGroups.size();
        for (const CpuFrequencyGroup &group : power.frequencyGroups) {
            const QString groupTitle = systemFrequencyGroupTitle(group, totalGroups, showPackage);
            auto *groupLayout = makeGroup(groupTitle, scalingLayout);
            auto *groupForm = makeForm(groupLayout);

            const QString policy = systemFrequencyGroupPolicy(group);
            if (!policy.isEmpty()) {
                QStringList policySources {power.scalingSource};
                if (!group.availableGovernors.isEmpty()) {
                    policySources.prepend(tr("Available governors: %1")
                        .arg(group.availableGovernors.join(QStringLiteral(", "))));
                }
                addField(groupForm, tr("Policy"), policy, combineSources(policySources));
            }

            const QString range = systemFrequencyGroupRange(group);
            if (!range.isEmpty()) {
                QStringList rangeSources;
                const QString details = systemFrequencyGroupRangeDetails(group);
                if (!details.isEmpty()) rangeSources.append(details + QLatin1Char('\n'));
                rangeSources.append(tr("Kernel-reported frequency limits (hardware min–max, base, and active scaling policy)."));
                rangeSources.append(power.scalingSource);
                addField(groupForm, tr("Range"), range, combineSources(rangeSources));
            }
        }
    }

    // ACPI CPPC (only shown when exposed by kernel)
    if (collected && power.cppc.present) {
        auto *cppcLayout = makeGroup(tr("ACPI CPPC"), contents_);
        auto *cppcForm = makeForm(cppcLayout);
        const QString freqs = systemCppcFrequencies(power.cppc);
        if (!freqs.isEmpty())
            addField(cppcForm, tr("Frequencies"), freqs, power.cppc.source);
        const QString scale = systemCppcPerfScale(power.cppc);
        if (!scale.isEmpty())
            addField(cppcForm, tr("Performance scale"), scale,
                     combineSources({tr("Abstract ACPI Collaborative Processor Performance Control (CPPC) scale reported by firmware."),
                                     power.cppc.source}));
        const QString ranking = systemCppcRanking(power.cppc);
        if (!ranking.isEmpty())
            addField(cppcForm, tr("Core ranking"), ranking,
                     combineSources({tr("Online CPUs grouped by descending CPPC highest_perf (preferred cores appear first)."),
                                     power.cppc.source}));
    }

    // Idle states (C-states)
    if (collected && power.idle.present) {
        auto *idleLayout = makeGroup(tr("Idle states (C-states)"), contents_);
        if (!power.idle.driver.isEmpty()) {
            auto *idleForm = makeForm(idleLayout);
            addField(idleForm, tr("Driver"), power.idle.driver, power.idle.source);
        }
        const auto table = systemIdleTable(power.idle);
        if (!table.rows.isEmpty()) {
            auto *view = new ReportTable(table.rows.size(), table.headers.size(), idleLayout->parentWidget());
            view->setHorizontalHeaderLabels(table.headers);
            copy.append(table.headers.join('\t'));
            for (int row = 0; row < table.rows.size(); ++row) {
                const QStringList &cells = table.rows.at(row);
                for (int col = 0; col < cells.size(); ++col)
                    view->setItem(row, col, new QTableWidgetItem(cells.at(col)));
                copy.append(cells.join('\t'));
            }
            view->setToolTip(propertyToolTip(power.idle.source));
            view->fitContents();
            idleLayout->addWidget(view);
        }
    }

    contents_->addStretch();
    copyText_ = copy.join('\n');
}

QString SystemPowerClocksPage::copyText() const
{
    return copyText_;
}
