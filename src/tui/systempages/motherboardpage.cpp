#include "report.h"

PropertyPage systemMotherboardPage(const SystemProperties &snapshot)
{
    SystemReport report;

    SystemFields boardFields;
    boardFields.append({QStringLiteral("System"), systemSystemSummary(snapshot)});
    const QString chassis = systemChassisSummary(snapshot);
    if (!chassis.isEmpty()) boardFields.append({QStringLiteral("Chassis"), chassis});
    boardFields.append({QStringLiteral("Motherboard"), systemBoardSummary(snapshot)});
    boardFields.append({QStringLiteral("BIOS / UEFI"), systemFirmwareSummary(snapshot)});
    const QString fwPlatform = systemFirmwarePlatformSummary(snapshot);
    if (!fwPlatform.isEmpty()) boardFields.append({QStringLiteral("Platform"), fwPlatform});
    report.fields(boardFields);

    SystemFields capFields;
    const QString iommu = systemIommuSummary(snapshot);
    if (!iommu.isEmpty()) capFields.append({QStringLiteral("IOMMU"), iommu});
    const QString sleep = systemSleepStatesSummary(snapshot);
    if (!sleep.isEmpty()) capFields.append({QStringLiteral("Sleep states"), sleep});
    const QString profile = systemPlatformProfileSummary(snapshot);
    if (!profile.isEmpty()) capFields.append({QStringLiteral("Power profile"), profile});
    if (!capFields.isEmpty()) {
        report.heading(QStringLiteral("Platform capabilities"));
        report.fields(capFields);
    }

    report.heading(QStringLiteral("Security and TPM"));
    report.fields({
        {QStringLiteral("TPM (Linux)"), systemMotherboardValue(QStringLiteral("tpm_kernel"), snapshot.values.value(QStringLiteral("tpm_kernel")))},
        {QStringLiteral("TPM (SMBIOS)"), systemMotherboardValue(QStringLiteral("tpm_firmware"), snapshot.values.value(QStringLiteral("tpm_firmware")))}
    });
    const auto &mok = snapshot.mok;
    if (mok.status.state != ReadState::Available || mok.certificates.isEmpty()) {
        report.fields({{systemMokTitle(), systemMokText(snapshot)}});
    } else {
        int index = 0;
        for (const auto &certificate : mok.certificates) {
            const auto formatted = systemCertificateReport(certificate, ++index, mok.certificates.size());
            report.heading(formatted.title);
            report.fields(formatted.fields);
        }
        if (mok.otherSignatures) report.heading(systemMokOmitted(mok.otherSignatures));
    }
    return report.take();
}
