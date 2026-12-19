#include "processorpage.h"
#include "propertypage.h"
#include "propertyreport.h"
#include "propertytext.h"
#include "reporttable.h"
#include "systemreport.h"
#include <QApplication>
#include <QClipboard>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <algorithm>

namespace {
QString combineSources(const QStringList &sources)
{
    QStringList nonEmpty;
    for (const QString &source : sources)
        if (!source.trimmed().isEmpty() && !nonEmpty.contains(source)) nonEmpty.append(source);
    return nonEmpty.join('\n');
}
} // namespace

SystemProcessorPage::SystemProcessorPage(QWidget *parent) : QWidget(parent)
{
    const auto page = reportPageLayout(this);
    contents_ = page.contents;
    rebuild();
}

int SystemProcessorPage::captionWidthHint() const
{
    int width = 0;
    for (const QString &caption : {tr("Model"), tr("Identification"), tr("Socket"),
                                   tr("Topology"), tr("Addressing"), tr("Features"),
                                   tr("Status"), tr("Not affected")})
        width = qMax(width, QLabel(caption).sizeHint().width());
    return width;
}

void SystemProcessorPage::setCaptionWidth(int width)
{
    captionWidth_ = width;
    rebuild();
}

void SystemProcessorPage::setSnapshot(const SystemProperties &snapshot)
{
    snapshot_ = snapshot;
    rebuild();
}

void SystemProcessorPage::rebuild()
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

    // Identification
    auto *idLayout = makeGroup(tr("Identification"));
    auto *idForm = makeForm(idLayout);
    if (!collected) {
        addField(idForm, tr("Model"), tr("Not collected"));
    } else {
        const Attribute model = snapshot_.values.value("cpu");
        addField(idForm, tr("Model"), systemProcessorValue(snapshot_, QStringLiteral("cpu"), model),
                 snapshot_.sources.value("cpu"));

        const QString idSource = combineSources({
            snapshot_.sources.value("cpu_vendor"), snapshot_.sources.value("cpu_family"),
            snapshot_.sources.value("cpu_model_id"), snapshot_.sources.value("cpu_stepping"),
            snapshot_.sources.value("cpu_microcode")
        });
        addField(idForm, tr("Identification"), systemProcessorIdentitySummary(snapshot_), idSource);

        const QString socketText = systemProcessorSocketSummary(snapshot_);
        if (!socketText.isEmpty()) {
            QString socketSource = snapshot_.cpuSockets.source;
            if (snapshot_.cpuSockets.status.state == ReadState::PermissionDenied)
                socketSource = combineSources({socketSource, administrativeReadHint(snapshot_.cpuSockets.status)});
            addField(idForm, tr("Socket"), socketText, socketSource);
        }

        const QString topoSource = combineSources({
            snapshot_.sources.value("cores"),
            snapshot_.sources.value("smt"),
            tr("Present and online counts are combined when equal; otherwise both are shown.")
        });
        addField(idForm, tr("Topology"), systemProcessorTopologySummary(snapshot_), topoSource);

        const QString addrText = systemProcessorAddressingSummary(snapshot_);
        if (!addrText.isEmpty()) {
            addField(idForm, tr("Addressing"), addrText,
                     combineSources({snapshot_.sources.value("cpu_address_sizes"),
                                     snapshot_.sources.value("cpu_clflush")}));
        }

        const Attribute features = snapshot_.values.value("instruction_sets");
        const QString featuresText = systemProcessorValue(snapshot_, QStringLiteral("instruction_sets"), features);
        auto *featuresLabel = new QLabel(tr("Features"), idForm->parentWidget());
        featuresLabel->setTextFormat(Qt::PlainText);
        auto *copyBtn = new QPushButton(tr("Copy"), idForm->parentWidget());
        copyBtn->setAccessibleName(tr("Copy instruction sets and CPU features"));
        copyBtn->setEnabled(features.state == ReadState::Available && !features.value.isEmpty());
        const QString featureTip = propertyToolTip(combineSources({
            snapshot_.sources.value("instruction_sets"),
            tr("Kernel-exposed instruction-set and CPU-feature flags from /proc/cpuinfo.")
        }));
        featuresLabel->setToolTip(featureTip);
        copyBtn->setToolTip(features.state == ReadState::Available
            ? tr("Copy kernel-reported instruction sets and CPU features to the clipboard.")
            : propertyReadValue(features));
        connect(copyBtn, &QPushButton::clicked, this, [featuresText] {
            QApplication::clipboard()->setText(featuresText);
        });
        const int row = idForm->rowCount();
        idForm->addWidget(featuresLabel, row, 0, Qt::AlignLeading | Qt::AlignVCenter);
        idForm->addWidget(copyBtn, row, 1, Qt::AlignLeading);
        copy.append(tr("Features") + ": " + featuresText);
    }

    // Core groups & Cache hierarchy tables
    const auto addProcessorTable = [&](const QString &key, const QString &title, const QString &extraNote) {
        auto *layout = makeGroup(title);
        auto *view = new ReportTable(layout->parentWidget());
        view->setSelectionBehavior(QAbstractItemView::SelectItems);
        if (!collected) {
            view->setColumnCount(1);
            view->setRowCount(1);
            view->horizontalHeader()->setVisible(false);
            view->setItem(0, 0, new QTableWidgetItem(tr("Not collected")));
        } else {
            const auto table = systemProcessorTable(snapshot_, key, true);
            const bool hasRows = !table.rows.isEmpty();
            SystemProcessorTable detailed;
            if (key == QLatin1String("cache_topology") && hasRows)
                detailed = systemProcessorTable(snapshot_, key, false);
            view->setColumnCount(hasRows ? table.headers.size() : 1);
            view->setRowCount(hasRows ? table.rows.size() : 1);
            view->horizontalHeader()->setVisible(hasRows);
            if (hasRows) {
                view->setHorizontalHeaderLabels(table.headers);
                copy.append(table.headers.join('\t'));
            }
            for (int row = 0; row < view->rowCount(); ++row) {
                const QStringList cells = hasRows ? table.rows.at(row) : QStringList{table.status};
                for (int col = 0; col < cells.size(); ++col) {
                    auto *item = new QTableWidgetItem(cells.at(col));
                    if (!detailed.rows.isEmpty() && col == 2)
                        item->setToolTip(detailed.rows.at(row).at(col));
                    view->setItem(row, col, item);
                }
                copy.append(hasRows ? (detailed.rows.isEmpty() ? cells.join('\t') : detailed.rows.at(row).join('\t'))
                                    : table.status);
            }
            view->setToolTip(propertyToolTip(combineSources({snapshot_.sources.value(key), extraNote})));
        }
        view->fitContents();
        layout->addWidget(view);
    };

    addProcessorTable(QStringLiteral("core_groups"), tr("Core groups (online CPUs)"),
                      tr("Maximum frequencies are kernel-reported limits, not live clocks. Core and thread counts include online CPUs only."));
    addProcessorTable(QStringLiteral("cache_topology"), tr("Cache hierarchy (online CPUs)"), {});

    // NUMA topology (only shown on multi-node systems)
    const QString numaText = systemNumaSummary(snapshot_);
    if (!numaText.isEmpty()) {
        auto *numaLayout = makeGroup(tr("NUMA topology"));
        auto *numaForm = makeForm(numaLayout);
        addField(numaForm, tr("Nodes"), numaText, snapshot_.sources.value("numa"));
    }

    // Hardware vulnerability mitigations (compact: Vulnerable & Mitigated in table, Not affected on one line)
    if (collected && !snapshot_.cpuVulnerabilities.entries.isEmpty()) {
        int vulnCount = 0, mitigatedCount = 0, notAffectedCount = 0;
        QVector<const CpuVulnerability *> active;
        QStringList notAffected;
        for (const CpuVulnerability &entry : snapshot_.cpuVulnerabilities.entries) {
            switch (entry.state) {
            case CpuVulnerability::State::Vulnerable:
                ++vulnCount;
                active.append(&entry);
                break;
            case CpuVulnerability::State::Mitigated:
                ++mitigatedCount;
                active.append(&entry);
                break;
            case CpuVulnerability::State::NotAffected:
                ++notAffectedCount;
                notAffected.append(systemVulnerabilityName(entry.id));
                break;
            case CpuVulnerability::State::Unknown:
                active.append(&entry);
                break;
            }
        }
        std::stable_sort(active.begin(), active.end(), [](const CpuVulnerability *a, const CpuVulnerability *b) {
            const auto rank = [](CpuVulnerability::State s) {
                return s == CpuVulnerability::State::Vulnerable ? 0
                    : s == CpuVulnerability::State::Unknown ? 1 : 2;
            };
            return rank(a->state) < rank(b->state);
        });

        auto *mitLayout = makeGroup(tr("Hardware vulnerability mitigations"));
        auto *mitForm = makeForm(mitLayout);
        const QString summary = tr("%1 mitigated · %2 not affected · %3 vulnerable")
            .arg(mitigatedCount).arg(notAffectedCount).arg(vulnCount);
        addField(mitForm, tr("Status"), summary, snapshot_.cpuVulnerabilities.source);

        if (!active.isEmpty()) {
            auto *table = new ReportTable(active.size(), 2, mitLayout->parentWidget());
            const QStringList headers {tr("Vulnerability"), tr("Kernel status")};
            table->setHorizontalHeaderLabels(headers);
            copy.append(headers.join('\t'));
            for (int row = 0; row < active.size(); ++row) {
                const CpuVulnerability *entry = active.at(row);
                const QString name = systemVulnerabilityName(entry->id);
                table->setItem(row, 0, new QTableWidgetItem(name));
                table->setItem(row, 1, new QTableWidgetItem(entry->status));
                copy.append(name + '\t' + entry->status);
            }
            table->setToolTip(propertyToolTip(snapshot_.cpuVulnerabilities.source));
            table->fitContents();
            mitLayout->addWidget(table);
        }

        if (!notAffected.isEmpty()) {
            auto *naForm = makeForm(mitLayout);
            addField(naForm, tr("Not affected"), notAffected.join(QStringLiteral(", ")),
                     snapshot_.cpuVulnerabilities.source);
        }
    }

    contents_->addStretch();
    copyText_ = copy.join('\n');
}

QString SystemProcessorPage::copyText() const
{
    return copyText_;
}
