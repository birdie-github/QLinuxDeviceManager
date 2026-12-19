#include "motherboardpage.h"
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

SystemMotherboardPage::SystemMotherboardPage(QWidget *parent) : QWidget(parent)
{
    const auto page = reportPageLayout(this);
    contents_ = page.contents;
    rebuild();
}

int SystemMotherboardPage::captionWidthHint() const
{
    int width = 0;
    for (const QString &caption : {tr("System"), tr("Chassis"), tr("Motherboard"),
                                   tr("BIOS / UEFI"), tr("Platform"),
                                   tr("IOMMU"), tr("Sleep states"), tr("Power profile"),
                                   tr("TPM (Linux)"), tr("TPM (SMBIOS)"),
                                   tr("Owner:"), tr("Issuer:"), tr("Expires:")})
        width = qMax(width, QLabel(caption).sizeHint().width());
    return width;
}

void SystemMotherboardPage::setCaptionWidth(int width)
{
    captionWidth_ = width;
    rebuild();
}

void SystemMotherboardPage::setSnapshot(const SystemProperties &snapshot)
{
    snapshot_ = snapshot;
    rebuild();
}

void SystemMotherboardPage::rebuild()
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

    // System and board
    auto *boardLayout = makeGroup(tr("System and board"), contents_);
    auto *boardForm = makeForm(boardLayout);
    if (!collected) {
        addField(boardForm, tr("System"), tr("Not collected"));
        addField(boardForm, tr("Motherboard"), tr("Not collected"));
    } else {
        QStringList systemSources;
        const QString systemDetails = systemSystemDetails(snapshot_);
        if (!systemDetails.isEmpty()) systemSources.append(systemDetails + QLatin1Char('\n'));
        systemSources.append(snapshot_.sources.value(QStringLiteral("manufacturer")));
        systemSources.append(snapshot_.sources.value(QStringLiteral("model")));
        systemSources.append(snapshot_.sources.value(QStringLiteral("product_version")));
        addField(boardForm, tr("System"), systemSystemSummary(snapshot_), combineSources(systemSources));

        const QString chassis = systemChassisSummary(snapshot_);
        if (!chassis.isEmpty()) {
            addField(boardForm, tr("Chassis"), chassis,
                     snapshot_.sources.value(QStringLiteral("chassis_type")));
        }

        addField(boardForm, tr("Motherboard"), systemBoardSummary(snapshot_),
                 combineSources({snapshot_.sources.value(QStringLiteral("board_vendor")),
                                 snapshot_.sources.value(QStringLiteral("board_model")),
                                 snapshot_.sources.value(QStringLiteral("board_version"))}));
    }

    // Firmware
    auto *fwLayout = makeGroup(tr("Firmware"), contents_);
    auto *fwForm = makeForm(fwLayout);
    if (!collected) {
        addField(fwForm, tr("BIOS / UEFI"), tr("Not collected"));
    } else {
        addField(fwForm, tr("BIOS / UEFI"), systemFirmwareSummary(snapshot_),
                 combineSources({snapshot_.sources.value(QStringLiteral("firmware_vendor")),
                                 snapshot_.sources.value(QStringLiteral("firmware")),
                                 snapshot_.sources.value(QStringLiteral("firmware_release")),
                                 snapshot_.sources.value(QStringLiteral("firmware_date"))}));
        const QString platform = systemFirmwarePlatformSummary(snapshot_);
        if (!platform.isEmpty()) {
            addField(fwForm, tr("Platform"), platform,
                     combineSources({snapshot_.sources.value(QStringLiteral("boot")),
                                     snapshot_.sources.value(QStringLiteral("efi_bits")),
                                     snapshot_.sources.value(QStringLiteral("ec_firmware_release")),
                                     snapshot_.sources.value(QStringLiteral("firmware_rom_bytes"))}));
        }
    }

    // Platform capabilities
    if (collected) {
        const QString iommu = systemIommuSummary(snapshot_);
        const QString sleep = systemSleepStatesSummary(snapshot_);
        const QString profile = systemPlatformProfileSummary(snapshot_);
        if (!iommu.isEmpty() || !sleep.isEmpty() || !profile.isEmpty()) {
            auto *capLayout = makeGroup(tr("Platform capabilities"), contents_);
            auto *capForm = makeForm(capLayout);
            if (!iommu.isEmpty()) {
                QStringList iommuSources;
                const QString details = systemIommuDetails(snapshot_);
                if (!details.isEmpty()) iommuSources.append(details + QLatin1Char('\n'));
                iommuSources.append(snapshot_.platform.iommuSource);
                addField(capForm, tr("IOMMU"), iommu, combineSources(iommuSources));
            }
            if (!sleep.isEmpty()) {
                QStringList sleepSources;
                const QString details = systemSleepStatesDetails(snapshot_);
                if (!details.isEmpty()) sleepSources.append(details + QLatin1Char('\n'));
                sleepSources.append(snapshot_.platform.sleepSource);
                addField(capForm, tr("Sleep states"), sleep, combineSources(sleepSources));
            }
            if (!profile.isEmpty()) {
                QStringList profileSources;
                const QString details = systemPlatformProfileDetails(snapshot_);
                if (!details.isEmpty()) profileSources.append(details + QLatin1Char('\n'));
                profileSources.append(snapshot_.platform.platformProfileSource);
                addField(capForm, tr("Power profile"), profile, combineSources(profileSources));
            }
        }
    }

    // Security and TPM
    auto *secLayout = makeGroup(tr("Security and TPM"), contents_);
    auto *secForm = makeForm(secLayout);
    if (!collected) {
        addField(secForm, tr("TPM (Linux)"), tr("Not collected"));
        addField(secForm, tr("TPM (SMBIOS)"), tr("Not collected"));
    } else {
        const Attribute tpmKernel = snapshot_.values.value(QStringLiteral("tpm_kernel"));
        addField(secForm, tr("TPM (Linux)"),
                 systemMotherboardValue(QStringLiteral("tpm_kernel"), tpmKernel),
                 snapshot_.sources.value(QStringLiteral("tpm_kernel")));

        const Attribute tpmFirmware = snapshot_.values.value(QStringLiteral("tpm_firmware"));
        QString tpmFwSource = snapshot_.sources.value(QStringLiteral("tpm_firmware"));
        if (tpmFirmware.state == ReadState::PermissionDenied)
            tpmFwSource = combineSources({tpmFwSource, administrativeReadHint(tpmFirmware)});
        addField(secForm, tr("TPM (SMBIOS)"),
                 systemMotherboardValue(QStringLiteral("tpm_firmware"), tpmFirmware),
                 tpmFwSource);

        // MOK certificates
        const MokCertificates &mok = snapshot_.mok;
        QString scope = snapshot_.sources.value(QStringLiteral("mok")) + '\n'
            + tr("Exposed runtime MOK certificates. Issuer and expiration are certificate metadata, "
                 "not verification of the signer or proof that this key signed the running kernel. Dates are UTC. "
                 "Firmware db certificates and pending enrollments are not included.");
        if (mok.status.state == ReadState::PermissionDenied)
            scope += '\n' + administrativeReadHint(mok.status);
        const auto mokHint = [&scope](const QString &details) {
            return propertyToolTip(details.isEmpty() ? scope : scope + QStringLiteral("\n\n") + details);
        };
        if (mok.status.state != ReadState::Available || mok.certificates.isEmpty()) {
            auto *msg = propertyValueLabel(mokText(), secLayout->parentWidget());
            msg->setToolTip(mokHint({}));
            secLayout->addWidget(msg);
            copy.append(systemMokTitle() + ": " + mokText());
        } else {
            int index = 0;
            for (const MokCertificate &certificate : mok.certificates) {
                const auto report = systemCertificateReport(certificate, ++index, mok.certificates.size());
                auto *certLayout = makeGroup(report.title, secLayout);
                auto *certForm = makeForm(certLayout);
                const QString details[3] {certificate.subject, certificate.issuer, certificate.expires};
                for (int i = 0; i < 3; ++i) {
                    auto *name = new QLabel(report.fields.at(i).first, certForm->parentWidget());
                    name->setTextFormat(Qt::PlainText);
                    auto *value = propertyValueLabel(report.fields.at(i).second, certForm->parentWidget());
                    const QString tip = mokHint(details[i]);
                    name->setToolTip(tip);
                    value->setToolTip(tip);
                    const int row = certForm->rowCount();
                    certForm->addWidget(name, row, 0, Qt::AlignLeading | Qt::AlignTop);
                    certForm->addWidget(value, row, 1);
                    copy.append(report.fields.at(i).first + ' ' + report.fields.at(i).second);
                }
            }
            if (mok.otherSignatures) {
                const QString omitted = systemMokOmitted(mok.otherSignatures);
                auto *msg = propertyValueLabel(omitted, secLayout->parentWidget());
                msg->setToolTip(mokHint({}));
                secLayout->addWidget(msg);
                copy.append(omitted);
            }
        }
    }

    // Expansion slots
    auto *expansionLayout = makeGroup(tr("Expansion slots"), contents_);
    expansionLayout->parentWidget()->setToolTip(propertyToolTip(tr(
        "Firmware fields come from SMBIOS Type 9. Linux slot names come from /sys/bus/pci/slots. "
        "The PCI address can identify an upstream bridge. Current width describes the link of the exact firmware address, "
        "which may differ from the link of a downstream card.")));
    if (!collected) {
        expansionLayout->addWidget(propertyValueLabel(tr("Not collected"), expansionLayout->parentWidget()));
    } else {
        const auto &records = snapshot_.expansionSlots.records;
        if (!records.isEmpty()) {
            const QStringList headers = expansionSlotHeaders();
            auto *table = new ReportTable(records.size(), headers.size(), expansionLayout->parentWidget());
            table->setHorizontalHeaderLabels(headers);
            copy.append(headers.join('\t'));
            for (int row = 0; row < records.size(); ++row) {
                const auto cells = expansionSlotCells(records.at(row));
                for (int column = 0; column < cells.size(); ++column)
                    table->setItem(row, column, new QTableWidgetItem(cells.at(column)));
                copy.append(cells.join('\t'));
            }
            table->fitContents();
            expansionLayout->addWidget(table);
        }
        const QString status = expansionSlotStatus();
        auto *statusLabel = propertyValueLabel(status, expansionLayout->parentWidget());
        statusLabel->setToolTip(propertyToolTip(administrativeReadHint(snapshot_.expansionSlots.firmwareStatus)));
        expansionLayout->addWidget(statusLabel);
        copy.append(status);
    }

    contents_->addStretch();
    copyText_ = copy.join('\n');
}

QStringList SystemMotherboardPage::expansionSlotHeaders() const
{
    return {tr("Designation"), tr("Type"), tr("Length"), tr("Firmware usage"), tr("Width"), tr("PCI address")};
}

QStringList SystemMotherboardPage::expansionSlotCells(const ExpansionSlot &slot) const
{
    const QString unknown = tr("Unknown");
    QString type = unknown;
    const int laneWidths[] = {1, 2, 4, 8, 16};
    const int pcieTypes[] = {0xa5, 0xab, 0xb1, 0xb8, 0xbe};
    for (int gen = 0; gen < 5; ++gen) {
        const int offset = slot.type - pcieTypes[gen];
        if (offset < 0 || offset > 5) continue;
        type = gen == 0 ? tr("PCIe") : tr("PCIe Gen %1").arg(gen + 1);
        if (offset) type += ' ' + tr("x%1").arg(laneWidths[offset - 1]);
        break;
    }
    switch (slot.type) {
    case 0x06: type = tr("PCI"); break;
    case 0x12: type = tr("PCI-X"); break;
    case 0x14: type = tr("M.2 Socket 1-DP"); break;
    case 0x15: type = tr("M.2 Socket 1-SD"); break;
    case 0x16: type = tr("M.2 Socket 2"); break;
    case 0x17: type = tr("M.2 Socket 3"); break;
    case 0xc4: type = tr("PCIe Gen 6 or later"); break;
    default:
        if (type == unknown && slot.type > 2)
            type = tr("Type 0x%1").arg(slot.type, 2, 16, QLatin1Char('0'));
        break;
    }
    QString usage = unknown;
    if (slot.usage == 3) usage = tr("Available");
    else if (slot.usage == 4) usage = tr("In use");
    else if (slot.usage == 5) usage = tr("Unavailable");
    QString length = unknown;
    if (slot.length == 3) length = tr("Short");
    else if (slot.length == 4) length = tr("Long");
    else if (slot.length == 5) length = tr("2.5-inch drive");
    else if (slot.length == 6) length = tr("3.5-inch drive");

    const auto codedWidth = [&](int code) -> QString {
        const int bits[] = {8, 16, 32, 64, 128};
        const int lanes[] = {1, 2, 4, 8, 12, 16, 32};
        if (code >= 3 && code <= 7) return tr("%1 bit").arg(bits[code - 3]);
        if (code >= 8 && code <= 14) return tr("x%1").arg(lanes[code - 8]);
        return {};
    };
    QStringList widths;
    const QString physical = codedWidth(slot.physicalWidth);
    const QString reported = codedWidth(slot.reportedWidth);
    if (!physical.isEmpty()) widths.append(tr("%1 physical").arg(physical));
    if (!reported.isEmpty()) widths.append(tr("%1 reported").arg(reported));
    if (slot.baseLanes) widths.append(tr("x%1 base").arg(slot.baseLanes));
    bool validWidth = false;
    const uint current = slot.currentLinkWidth.value.toUInt(&validWidth);
    if (slot.currentLinkWidth.state == ReadState::Available && validWidth && current)
        widths.append(tr("x%1 current at address").arg(current));

    QString name = slot.designation;
    if (!slot.kernelName.isEmpty()) {
        const QString kernel = tr("Linux slot %1").arg(slot.kernelName);
        name = name.isEmpty() ? kernel : tr("%1 (%2)").arg(name, kernel);
    }
    return {name.isEmpty() ? unknown : name, type, length, usage,
        widths.isEmpty() ? unknown : widths.join(", "), slot.address.isEmpty() ? unknown : slot.address};
}

QString SystemMotherboardPage::expansionSlotStatus() const
{
    const auto &firmware = snapshot_.expansionSlots.firmwareStatus;
    const auto &kernel = snapshot_.expansionSlots.kernelStatus;
    return tr("SMBIOS Type 9: %1 · Linux PCI slots: %2")
        .arg(firmware.state == ReadState::Available ? tr("Read") : administrativeReadValue(firmware),
             kernel.state == ReadState::Available ? tr("Read") : propertyReadValue(kernel));
}

QString SystemMotherboardPage::copyText() const
{
    return copyText_;
}

QString SystemMotherboardPage::mokText() const
{
    return systemMokText(snapshot_);
}
