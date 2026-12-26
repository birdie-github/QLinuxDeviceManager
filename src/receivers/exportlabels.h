#pragma once

#include <QCoreApplication>
#include <unistd.h>

struct ExportLabels {
    Q_DECLARE_TR_FUNCTIONS(ExportDialog)
public:
    const QString title = tr("Export Report");
    const QString filter = tr("Export filtered device tree (\"%1\")");
    const QString includeGroup = tr("Include");
    const QString system = tr("System Information");
    const QString systemHint = geteuid() == 0
        ? tr("OS, motherboard, processor, power & clocks, RAM, and DMI")
        : tr("OS, motherboard, processor, power & clocks, and RAM");
    const QString tree = tr("Device Tree");
    const QString privacy = tr("Privacy");
    const QString redact = tr("Redact private information");
    const QString format = tr("Format");
    const QString text = tr("Plain text (.txt)");
    const QString html = tr("HTML (.html)");
    const QString htmlHint = tr("Self-contained offline report. Requires JavaScript.");
    const QString details = tr("Include detailed device properties");
    const QString detailsHint = tr("Reads each selected device and adds its property tabs. This takes longer and produces a larger file.");
    const QString icons = tr("Embed device tree icons");
    const QString detailedPrivacy = tr("Masks computer and device names, serials, UUIDs, network/Bluetooth identities, mounts, paths, and private MOK certificates. Raw UEFI values, Events, and active tests are never exported.");
    const QString overviewPrivacy = tr("Masks hostname, serial numbers, UUIDs, MAC addresses, and private MOK certificates");
    const QString cancelling = tr("Cancelling…");
    const QString cancelled = tr("Export cancelled.");
};
