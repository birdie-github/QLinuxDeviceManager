#include "report.h"

PropertyPage systemOperatingSystemPage(const SystemProperties &snapshot)
{
    SystemReport report;
    report.fields({
        {QStringLiteral("Hostname"), systemOsValue(snapshot, QStringLiteral("hostname"), snapshot.values.value(QStringLiteral("hostname")))},
        {QStringLiteral("Distribution"), systemOsValue(snapshot, QStringLiteral("os"), snapshot.values.value(QStringLiteral("os")))},
        {QStringLiteral("Virtualization"), systemOsValue(snapshot, QStringLiteral("virtualization"), snapshot.values.value(QStringLiteral("virtualization")))},
        {QStringLiteral("Uptime"), systemOsValue(snapshot, QStringLiteral("uptime"), snapshot.values.value(QStringLiteral("uptime")))}
    });

    SystemFields kernelFields {
        {QStringLiteral("Kernel"), systemKernelSummary(snapshot)},
        {QStringLiteral("Kernel build"), systemOsValue(snapshot, QStringLiteral("build"), snapshot.values.value(QStringLiteral("build")))},
        {QStringLiteral("Boot and trust"), systemBootTrustSummary(snapshot)}
    };
    const QString clk = systemClocksourceSummary(snapshot);
    if (!clk.isEmpty()) kernelFields.append({QStringLiteral("Clocksource"), clk});
    report.heading(QStringLiteral("Kernel and boot"));
    report.fields(kernelFields);

    report.heading(QStringLiteral("Resizable BAR (GPU)"));
    report.fields({
        {QStringLiteral("Resizable BAR (GPU)"), systemOsValue(snapshot, QStringLiteral("gpu_rebar"), snapshot.values.value(QStringLiteral("gpu_rebar")))}
    });
    return report.take();
}
