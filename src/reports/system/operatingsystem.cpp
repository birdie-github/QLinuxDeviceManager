#include "pages.h"
#include "platformformat.h"
#include "reports/valueformat.h"

namespace DeviceReport::System {
Document operatingSystem(const SystemProperties &snapshot)
{
    Document doc;
    const bool collected = !snapshot.values.isEmpty();

    // System
    auto *sys = doc.reportGroup(SystemText::tr("System"));
    if (!collected) {
        sys->field(SystemText::tr("Hostname"), SystemText::tr("Not collected"));
        sys->field(SystemText::tr("Distribution"), SystemText::tr("Not collected"));
    } else {
        sys->field(SystemText::tr("Hostname"),
                 systemOsValue(snapshot, QStringLiteral("hostname"), snapshot.values.value(QStringLiteral("hostname"))),
                 snapshot.sources.value(QStringLiteral("hostname"))).disclosure = Disclosure::Private;
        sys->reportField(SystemText::tr("Distribution"),
                 systemOsValue(snapshot, QStringLiteral("os"), snapshot.values.value(QStringLiteral("os"))),
                 snapshot.sources.value(QStringLiteral("os")));
        sys->reportField(SystemText::tr("Virtualization"),
                 systemOsValue(snapshot, QStringLiteral("virtualization"), snapshot.values.value(QStringLiteral("virtualization"))),
                 snapshot.sources.value(QStringLiteral("virtualization")));
        sys->reportField(SystemText::tr("Uptime"),
                 systemOsValue(snapshot, QStringLiteral("uptime"), snapshot.values.value(QStringLiteral("uptime"))),
                 snapshot.sources.value(QStringLiteral("uptime")));
    }

    // Kernel and boot
    auto *kernel = doc.reportGroup(SystemText::tr("Kernel and boot"));
    if (!collected) {
        kernel->field(SystemText::tr("Kernel"), SystemText::tr("Not collected"));
        kernel->field(SystemText::tr("Boot and trust"), SystemText::tr("Not collected"));
    } else {
        auto &release = kernel->reportField(SystemText::tr("Kernel"),
                 systemKernelSummary(snapshot),
                 combineSources({snapshot.sources.value(QStringLiteral("kernel")),
                                 snapshot.sources.value(QStringLiteral("architecture"))}));
        release.versionToken = snapshot.values.value(QStringLiteral("kernel")).value.section('-', 0, 0);
        kernel->field(SystemText::tr("Kernel build"),
                 systemOsValue(snapshot, QStringLiteral("build"), snapshot.values.value(QStringLiteral("build"))),
                 snapshot.sources.value(QStringLiteral("build")));

        QStringList bootSources {
            snapshot.sources.value(QStringLiteral("boot")),
            snapshot.sources.value(QStringLiteral("efi_bits")),
            snapshot.sources.value(QStringLiteral("secure_boot")),
            SystemText::tr("Firmware SecureBoot state; does not establish shim validation or kernel lockdown policy.")
        };
        const Attribute sb = snapshot.values.value(QStringLiteral("secure_boot"));
        if (sb.state == ReadState::PermissionDenied)
            bootSources.append(administrativeReadHint(sb));
        if (!snapshot.platform.lockdownSource.isEmpty())
            bootSources.append(snapshot.platform.lockdownSource);
        kernel->reportField(SystemText::tr("Boot and trust"),
                 systemBootTrustSummary(snapshot),
                 combineSources(bootSources));

        const QString clk = systemClocksourceSummary(snapshot);
        if (!clk.isEmpty()) {
            QStringList clkSources;
            const QString details = systemClocksourceDetails(snapshot);
            if (!details.isEmpty()) clkSources.append(details + QLatin1Char('\n'));
            clkSources.append(snapshot.platform.clocksourceSource);
            kernel->reportField(SystemText::tr("Clocksource"), clk, combineSources(clkSources));
        }
    }

    // Resizable BAR (GPU)
    auto *rebar = doc.reportGroup(SystemText::tr("Resizable BAR (GPU)"));
    if (!collected) {
        rebar->field({}, SystemText::tr("Not collected"));
    } else {
        const QString text = systemOsValue(snapshot, QStringLiteral("gpu_rebar"),
                                           snapshot.values.value(QStringLiteral("gpu_rebar")));
        const QString source = combineSources({
            snapshot.sources.value(QStringLiteral("gpu_rebar")),
            SystemText::tr("GPU capability and current OS resource allocation are separate from the firmware setting. "
               "A small BAR is not proof of disabled ReBAR; a large BAR is not proof of driver use. "
               "No portable BIOS Enabled/Disabled value is inferred. Only sysfs metadata is read; BAR memory is never accessed.")
        });
        rebar->field({}, text, source).disclosure = snapshot.gpuRebarStatus.state == ReadState::Available && !snapshot.gpuRebar.isEmpty()
            ? Disclosure::Include : Disclosure::Local;
    }
    return doc;
}
}
