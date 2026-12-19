#include "operatingsystempage.h"
#include "propertypage.h"
#include "propertyreport.h"
#include "propertytext.h"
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

SystemOperatingSystemPage::SystemOperatingSystemPage(QWidget *parent) : QWidget(parent)
{
    const auto page = reportPageLayout(this);
    contents_ = page.contents;
    rebuild();
}

int SystemOperatingSystemPage::captionWidthHint() const
{
    int width = 0;
    for (const QString &caption : {tr("Hostname"), tr("Distribution"), tr("Virtualization"), tr("Uptime"),
                                   tr("Kernel"), tr("Kernel build"), tr("Boot and trust"), tr("Clocksource")})
        width = qMax(width, QLabel(caption).sizeHint().width());
    return width;
}

void SystemOperatingSystemPage::setCaptionWidth(int width)
{
    captionWidth_ = width;
    rebuild();
}

void SystemOperatingSystemPage::setSnapshot(const SystemProperties &snapshot)
{
    snapshot_ = snapshot;
    rebuild();
}

void SystemOperatingSystemPage::rebuild()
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

    // System
    auto *sysLayout = makeGroup(tr("System"));
    auto *sysForm = makeForm(sysLayout);
    if (!collected) {
        addField(sysForm, tr("Hostname"), tr("Not collected"));
        addField(sysForm, tr("Distribution"), tr("Not collected"));
    } else {
        addField(sysForm, tr("Hostname"),
                 systemOsValue(snapshot_, QStringLiteral("hostname"), snapshot_.values.value(QStringLiteral("hostname"))),
                 snapshot_.sources.value(QStringLiteral("hostname")));
        addField(sysForm, tr("Distribution"),
                 systemOsValue(snapshot_, QStringLiteral("os"), snapshot_.values.value(QStringLiteral("os"))),
                 snapshot_.sources.value(QStringLiteral("os")));
        addField(sysForm, tr("Virtualization"),
                 systemOsValue(snapshot_, QStringLiteral("virtualization"), snapshot_.values.value(QStringLiteral("virtualization"))),
                 snapshot_.sources.value(QStringLiteral("virtualization")));
        addField(sysForm, tr("Uptime"),
                 systemOsValue(snapshot_, QStringLiteral("uptime"), snapshot_.values.value(QStringLiteral("uptime"))),
                 snapshot_.sources.value(QStringLiteral("uptime")));
    }

    // Kernel and boot
    auto *kernelLayout = makeGroup(tr("Kernel and boot"));
    auto *kernelForm = makeForm(kernelLayout);
    if (!collected) {
        addField(kernelForm, tr("Kernel"), tr("Not collected"));
        addField(kernelForm, tr("Boot and trust"), tr("Not collected"));
    } else {
        addField(kernelForm, tr("Kernel"),
                 systemKernelSummary(snapshot_),
                 combineSources({snapshot_.sources.value(QStringLiteral("kernel")),
                                 snapshot_.sources.value(QStringLiteral("architecture"))}));
        addField(kernelForm, tr("Kernel build"),
                 systemOsValue(snapshot_, QStringLiteral("build"), snapshot_.values.value(QStringLiteral("build"))),
                 snapshot_.sources.value(QStringLiteral("build")));

        QStringList bootSources {
            snapshot_.sources.value(QStringLiteral("boot")),
            snapshot_.sources.value(QStringLiteral("efi_bits")),
            snapshot_.sources.value(QStringLiteral("secure_boot")),
            tr("Firmware SecureBoot state; does not establish shim validation or kernel lockdown policy.")
        };
        const Attribute sb = snapshot_.values.value(QStringLiteral("secure_boot"));
        if (sb.state == ReadState::PermissionDenied)
            bootSources.append(administrativeReadHint(sb));
        if (!snapshot_.platform.lockdownSource.isEmpty())
            bootSources.append(snapshot_.platform.lockdownSource);
        addField(kernelForm, tr("Boot and trust"),
                 systemBootTrustSummary(snapshot_),
                 combineSources(bootSources));

        const QString clk = systemClocksourceSummary(snapshot_);
        if (!clk.isEmpty()) {
            QStringList clkSources;
            const QString details = systemClocksourceDetails(snapshot_);
            if (!details.isEmpty()) clkSources.append(details + QLatin1Char('\n'));
            clkSources.append(snapshot_.platform.clocksourceSource);
            addField(kernelForm, tr("Clocksource"), clk, combineSources(clkSources));
        }
    }

    // Resizable BAR (GPU)
    auto *rebarLayout = makeGroup(tr("Resizable BAR (GPU)"));
    if (!collected) {
        rebarLayout->addWidget(propertyValueLabel(tr("Not collected"), rebarLayout->parentWidget()));
    } else {
        const QString text = systemOsValue(snapshot_, QStringLiteral("gpu_rebar"),
                                           snapshot_.values.value(QStringLiteral("gpu_rebar")));
        const QString source = combineSources({
            snapshot_.sources.value(QStringLiteral("gpu_rebar")),
            tr("GPU capability and current OS resource allocation are separate from the firmware setting. "
               "A small BAR is not proof of disabled ReBAR; a large BAR is not proof of driver use. "
               "No portable BIOS Enabled/Disabled value is inferred. Only sysfs metadata is read; BAR memory is never accessed.")
        });
        auto *value = propertyValueLabel(text, rebarLayout->parentWidget());
        value->setToolTip(propertyToolTip(source));
        rebarLayout->addWidget(value);
        copy.append(text);
    }

    contents_->addStretch();
    copyText_ = copy.join('\n');
}

QString SystemOperatingSystemPage::copyText() const
{
    return copyText_;
}
