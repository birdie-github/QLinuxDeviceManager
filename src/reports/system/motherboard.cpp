#include "pages.h"
#include "platformformat.h"
#include "reports/valueformat.h"

namespace DeviceReport::System {
static QStringList expansionSlotHeaders()
{
    return {SystemText::tr("Designation"), SystemText::tr("Type"), SystemText::tr("Length"), SystemText::tr("Firmware usage"), SystemText::tr("Width"), SystemText::tr("PCI address")};
}

struct SlotText {
    QString name, type, length, usage, width, address;
};
static SlotText expansionSlotText(const ExpansionSlot &slot)
{
    const QString unknown = SystemText::tr("Unknown");
    QString type = unknown;
    const int laneWidths[] = {1, 2, 4, 8, 16};
    const int pcieTypes[] = {0xa5, 0xab, 0xb1, 0xb8, 0xbe};
    for (int gen = 0; gen < 5; ++gen) {
        const int offset = slot.type - pcieTypes[gen];
        if (offset < 0 || offset > 5) continue;
        type = gen == 0 ? SystemText::tr("PCIe") : SystemText::tr("PCIe Gen %1").arg(gen + 1);
        if (offset) type += ' ' + SystemText::tr("x%1").arg(laneWidths[offset - 1]);
        break;
    }
    switch (slot.type) {
    case 0x06: type = SystemText::tr("PCI"); break;
    case 0x12: type = SystemText::tr("PCI-X"); break;
    case 0x14: type = SystemText::tr("M.2 Socket 1-DP"); break;
    case 0x15: type = SystemText::tr("M.2 Socket 1-SD"); break;
    case 0x16: type = SystemText::tr("M.2 Socket 2"); break;
    case 0x17: type = SystemText::tr("M.2 Socket 3"); break;
    case 0xc4: type = SystemText::tr("PCIe Gen 6 or later"); break;
    default:
        if (type == unknown && slot.type > 2)
            type = SystemText::tr("Type 0x%1").arg(slot.type, 2, 16, QLatin1Char('0'));
        break;
    }
    QString usage = unknown;
    if (slot.usage == 3) usage = SystemText::tr("Available");
    else if (slot.usage == 4) usage = SystemText::tr("In use");
    else if (slot.usage == 5) usage = SystemText::tr("Unavailable");
    QString length = unknown;
    if (slot.length == 3) length = SystemText::tr("Short");
    else if (slot.length == 4) length = SystemText::tr("Long");
    else if (slot.length == 5) length = SystemText::tr("2.5-inch drive");
    else if (slot.length == 6) length = SystemText::tr("3.5-inch drive");

    const auto codedWidth = [&](int code) -> QString {
        const int bits[] = {8, 16, 32, 64, 128};
        const int lanes[] = {1, 2, 4, 8, 12, 16, 32};
        if (code >= 3 && code <= 7) return SystemText::tr("%1 bit").arg(bits[code - 3]);
        if (code >= 8 && code <= 14) return SystemText::tr("x%1").arg(lanes[code - 8]);
        return {};
    };
    QStringList widths;
    const QString physical = codedWidth(slot.physicalWidth);
    const QString reported = codedWidth(slot.reportedWidth);
    if (!physical.isEmpty()) widths.append(SystemText::tr("%1 physical").arg(physical));
    if (!reported.isEmpty()) widths.append(SystemText::tr("%1 reported").arg(reported));
    if (slot.baseLanes) widths.append(SystemText::tr("x%1 base").arg(slot.baseLanes));
    bool validWidth = false;
    const uint current = slot.currentLinkWidth.value.toUInt(&validWidth);
    if (slot.currentLinkWidth.state == ReadState::Available && validWidth && current)
        widths.append(SystemText::tr("x%1 current at address").arg(current));

    QString name = slot.designation;
    if (!slot.kernelName.isEmpty()) {
        const QString kernel = SystemText::tr("Linux slot %1").arg(slot.kernelName);
        name = name.isEmpty() ? kernel : SystemText::tr("%1 (%2)").arg(name, kernel);
    }
    return {name.isEmpty() ? unknown : name, type, length, usage,
        widths.isEmpty() ? unknown : widths.join(", "), slot.address.isEmpty() ? unknown : slot.address};
}

namespace {
QString expansionSlotStatus(const SystemProperties &snapshot)
{
    const auto &firmware = snapshot.expansionSlots.firmwareStatus;
    const auto &kernel = snapshot.expansionSlots.kernelStatus;
    return SystemText::tr("SMBIOS Type 9: %1 · Linux PCI slots: %2")
        .arg(firmware.state == ReadState::Available ? SystemText::tr("Read") : administrativeReadValue(firmware),
             kernel.state == ReadState::Available ? SystemText::tr("Read") : propertyReadValue(kernel));
}
}

static Document boardSummary(const SystemProperties &snapshot, bool collected)
{
    Document doc;

    // System and board
    auto *board = doc.reportGroup(SystemText::tr("System and board"));
    if (!collected) {
        board->field(SystemText::tr("System"), SystemText::tr("Not collected"));
        board->field(SystemText::tr("Motherboard"), SystemText::tr("Not collected"));
    } else {
        QStringList systemSources;
        const QString systemDetails = systemSystemDetails(snapshot);
        if (!systemDetails.isEmpty()) systemSources.append(systemDetails + QLatin1Char('\n'));
        systemSources.append(snapshot.sources.value(QStringLiteral("manufacturer")));
        systemSources.append(snapshot.sources.value(QStringLiteral("model")));
        systemSources.append(snapshot.sources.value(QStringLiteral("product_version")));
        board->reportField(SystemText::tr("System"), systemSystemSummary(snapshot), combineSources(systemSources));

        const QString chassis = systemChassisSummary(snapshot);
        if (!chassis.isEmpty()) {
            board->reportField(SystemText::tr("Chassis"), chassis,
                     snapshot.sources.value(QStringLiteral("chassis_type")));
        }

        board->reportField(SystemText::tr("Motherboard"), systemBoardSummary(snapshot),
                 combineSources({snapshot.sources.value(QStringLiteral("board_vendor")),
                                 snapshot.sources.value(QStringLiteral("board_model")),
                                 snapshot.sources.value(QStringLiteral("board_version"))}));
    }

    // Firmware
    auto *fw = doc.reportGroup(SystemText::tr("Firmware"));
    if (!collected) {
        fw->field(SystemText::tr("BIOS / UEFI"), SystemText::tr("Not collected"));
    } else {
        auto &bios = fw->reportField(SystemText::tr("BIOS / UEFI"), systemFirmwareSummary(snapshot),
                 combineSources({snapshot.sources.value(QStringLiteral("firmware_vendor")),
                                 snapshot.sources.value(QStringLiteral("firmware")),
                                 snapshot.sources.value(QStringLiteral("firmware_release")),
                                 snapshot.sources.value(QStringLiteral("firmware_date"))}));
        bios.versionToken = snapshot.values.value(QStringLiteral("firmware")).value.trimmed();
        if (bios.versionToken.isEmpty())
            bios.versionToken = snapshot.values.value(QStringLiteral("firmware_release")).value.trimmed();
        const QString platform = systemFirmwarePlatformSummary(snapshot);
        if (!platform.isEmpty()) {
            fw->reportField(SystemText::tr("Platform"), platform,
                     combineSources({snapshot.sources.value(QStringLiteral("boot")),
                                     snapshot.sources.value(QStringLiteral("efi_bits")),
                                     snapshot.sources.value(QStringLiteral("ec_firmware_release")),
                                     snapshot.sources.value(QStringLiteral("firmware_rom_bytes"))}));
        }
    }

    // Platform capabilities
    if (collected) {
        const QString iommu = systemIommuSummary(snapshot);
        const QString sleep = systemSleepStatesSummary(snapshot);
        const QString profile = systemPlatformProfileSummary(snapshot);
        if (!iommu.isEmpty() || !sleep.isEmpty() || !profile.isEmpty()) {
            auto *cap = doc.reportGroup(SystemText::tr("Platform capabilities"));
            if (!iommu.isEmpty()) {
                QStringList iommuSources;
                const QString details = systemIommuDetails(snapshot);
                if (!details.isEmpty()) iommuSources.append(details + QLatin1Char('\n'));
                iommuSources.append(snapshot.platform.iommuSource);
                cap->reportField(SystemText::tr("IOMMU"), iommu, combineSources(iommuSources));
            }
            if (!sleep.isEmpty()) {
                QStringList sleepSources;
                const QString details = systemSleepStatesDetails(snapshot);
                if (!details.isEmpty()) sleepSources.append(details + QLatin1Char('\n'));
                sleepSources.append(snapshot.platform.sleepSource);
                cap->reportField(SystemText::tr("Sleep states"), sleep, combineSources(sleepSources));
            }
            if (!profile.isEmpty()) {
                QStringList profileSources;
                const QString details = systemPlatformProfileDetails(snapshot);
                if (!details.isEmpty()) profileSources.append(details + QLatin1Char('\n'));
                profileSources.append(snapshot.platform.platformProfileSource);
                cap->reportField(SystemText::tr("Power profile"), profile, combineSources(profileSources));
            }
        }
    }

    return doc;
}

Table certificateSummary(const MokCertificates &certificates, CertificateFilter visible)
{
    Table table({SystemText::tr("Owner"), SystemText::tr("Issuer"), SystemText::tr("Expires")});
    table.reportTitle = SystemText::tr("MOK certificates");
    if (certificates.status.state != ReadState::Available) return table;
    const auto known = [](const QString &text) { return text.isEmpty() ? SystemText::tr("Unavailable") : text; };
    for (const auto &cert : certificates.certificates) {
        const bool hide = visible && !visible(cert);
        const QString owner = hide ? QStringLiteral("[redacted]")
            : known(cert.subjectDisplay.isEmpty() ? cert.subject : cert.subjectDisplay);
        const QString issuer = hide ? QStringLiteral("[redacted]")
            : known(cert.issuerDisplay.isEmpty() ? cert.issuer : cert.issuerDisplay);
        table.rows.append(Row{{owner, issuer, known(cert.expires)}, {}, {}});
    }
    return table;
}

Document motherboard(const SystemProperties &snapshot)
{
    const bool collected = !snapshot.values.isEmpty();
    auto doc = boardSummary(snapshot, collected);

    // Security and TPM
    auto *sec = doc.reportGroup(SystemText::tr("Security and TPM"));
    if (!collected) {
        sec->field(SystemText::tr("TPM (Linux)"), SystemText::tr("Not collected"));
        sec->field(SystemText::tr("TPM (SMBIOS)"), SystemText::tr("Not collected"));
    } else {
        const Attribute tpmKernel = snapshot.values.value(QStringLiteral("tpm_kernel"));
        sec->reportField(SystemText::tr("TPM (Linux)"),
                 systemMotherboardValue(QStringLiteral("tpm_kernel"), tpmKernel),
                 snapshot.sources.value(QStringLiteral("tpm_kernel")));

        const Attribute tpmFirmware = snapshot.values.value(QStringLiteral("tpm_firmware"));
        QString tpmFwSource = snapshot.sources.value(QStringLiteral("tpm_firmware"));
        if (tpmFirmware.state == ReadState::PermissionDenied)
            tpmFwSource = combineSources({tpmFwSource, administrativeReadHint(tpmFirmware)});
        sec->field(SystemText::tr("TPM (SMBIOS)"),
                 systemMotherboardValue(QStringLiteral("tpm_firmware"), tpmFirmware),
                 tpmFwSource).disclosure = tpmFirmware.state == ReadState::Available && !tpmFirmware.value.isEmpty()
                     ? Disclosure::Include : Disclosure::Local;

        // MOK certificates
        const MokCertificates &mok = snapshot.mok;
        QString scope = snapshot.sources.value(QStringLiteral("mok")) + '\n'
            + SystemText::tr("Exposed runtime MOK certificates. Issuer and expiration are certificate metadata, "
                 "not verification of the signer or proof that this key signed the running kernel. Dates are UTC. "
                 "Firmware db certificates and pending enrollments are not included.");
        if (mok.status.state == ReadState::PermissionDenied)
            scope += '\n' + administrativeReadHint(mok.status);
        if (mok.status.state != ReadState::Available || mok.certificates.isEmpty()) {
            const QString text = systemMokText(snapshot);
            sec->field({}, text, scope).copyText = systemMokTitle() + ": " + text;
        } else {
            int index = 0;
            for (const auto &certificate : mok.certificates) {
                const auto report = systemCertificateReport(certificate, ++index, mok.certificates.size());
                auto &cert = sec->subgroup(report.title);
                const QStringList details {certificate.subject, certificate.issuer, certificate.expires};
                for (int i = 0; i < report.fields.size(); ++i) {
                    const auto &field = report.fields.at(i);
                    const auto detail = details.value(i);
                    const auto hint = detail.isEmpty() ? scope : scope + "\n\n" + detail;
                    cert.field(field.first, field.second, hint).copyText = field.first + ' ' + field.second;
                }
            }
            if (mok.otherSignatures) {
                sec->footer = systemMokOmitted(mok.otherSignatures);
                sec->footerHint = scope;
            }
        }
    }

    // Expansion slots
    auto *expansion = doc.reportGroup(SystemText::tr("Expansion slots"));
    expansion->hint = SystemText::tr(
        "Firmware fields come from SMBIOS Type 9. Linux slot names come from /sys/bus/pci/slots. "
        "The PCI address can identify an upstream bridge. Current width describes the link of the exact firmware address, "
        "which may differ from the link of a downstream card.");
    if (!collected) {
        expansion->field({}, SystemText::tr("Not collected"));
    } else {
        const auto &records = snapshot.expansionSlots.records;
        if (!records.isEmpty()) {
            Table table(expansionSlotHeaders());
            table.reportTitle = expansion->title;
            for (const auto &slot : records) {
                const auto cell = expansionSlotText(slot);
                table.rows.append(Row{{cell.name, cell.type, cell.length, cell.usage, cell.width, cell.address}, {}, {}});
            }
            expansion->table(std::move(table));
        }
        expansion->field({}, expansionSlotStatus(snapshot),
                               administrativeReadHint(snapshot.expansionSlots.firmwareStatus));
    }
    return doc;
}
}
