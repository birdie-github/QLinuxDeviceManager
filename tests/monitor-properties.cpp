#include "collectors/devices/display/monitorproperties.h"
#include <QCoreApplication>
#include <cmath>
#include <cstdio>

namespace {
bool near(double actual, double expected, double tolerance = 0.05)
{
    return std::isfinite(actual) && std::abs(actual - expected) <= tolerance;
}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    int failures = 0;
    const auto check = [&](bool ok, const char *message) {
        if (!ok) {
            std::fprintf(stderr, "FAIL: %s\n", message);
            ++failures;
        }
    };

    // Exact sRGB primaries cover 100% of sRGB and a known subset of wider spaces.
    MonitorChromaticity srgb;
    srgb.hasPrimaries = true;
    srgb.redX = 0.64; srgb.redY = 0.33;
    srgb.greenX = 0.30; srgb.greenY = 0.60;
    srgb.blueX = 0.15; srgb.blueY = 0.06;
    MonitorGamutCoverage cov;
    check(monitorGamutCoverage(srgb, cov), "Valid sRGB primaries yield gamut coverage");
    check(near(cov.srgb, 100.0, 0.01), "Exact sRGB primaries report 100% sRGB coverage");
    check(cov.dciP3 > 70.0 && cov.dciP3 < 80.0, "sRGB primaries cover ~74% of DCI-P3");
    check(cov.bt2020 > 50.0 && cov.bt2020 < 60.0, "sRGB primaries cover ~53% of BT.2020");

    // ViewSonic VX2253 CIE 1931 primaries: verify exact polygon intersection.
    MonitorChromaticity viewsonic;
    viewsonic.hasPrimaries = true;
    viewsonic.redX = 0.6416; viewsonic.redY = 0.3447;
    viewsonic.greenX = 0.3203; viewsonic.greenY = 0.5898;
    viewsonic.blueX = 0.1592; viewsonic.blueY = 0.0771;
    check(monitorGamutCoverage(viewsonic, cov), "ViewSonic primaries yield gamut coverage");
    check(near(cov.srgb, 88.07), "ViewSonic sRGB coverage matches CIE 1931 triangle intersection");
    check(near(cov.dciP3, 67.18), "ViewSonic DCI-P3 coverage matches CIE 1931 triangle intersection");
    check(near(cov.adobeRgb, 66.90), "ViewSonic Adobe RGB coverage matches CIE 1931 triangle intersection");
    check(near(cov.bt2020, 48.20), "ViewSonic BT.2020 coverage matches CIE 1931 triangle intersection");

    // Degenerate / missing primaries must be rejected.
    MonitorChromaticity empty;
    check(!monitorGamutCoverage(empty, cov), "Missing primaries do not produce gamut coverage");
    MonitorChromaticity collinear;
    collinear.hasPrimaries = true;
    collinear.redX = 0.1; collinear.redY = 0.1;
    collinear.greenX = 0.2; collinear.greenY = 0.2;
    collinear.blueX = 0.3; collinear.blueY = 0.3;
    check(!monitorGamutCoverage(collinear, cov), "Collinear primaries are rejected");

    // PPI calculation sanity check (48 x 27 cm at 1920x1080 -> 102 PPI).
    MonitorProperties monitor;
    monitor.applicable = true;
    monitor.descriptor = {ReadState::Available, {}, 0};
    monitor.values.insert("size", {ReadState::Available, QStringLiteral("48 27"), 0});
    monitor.values.insert("modes", {ReadState::Available, QStringLiteral("1280x720\n1920x1080"), 0});
    const auto geometry = monitorGeometry(monitor);
    check(geometry && geometry->pixelsPerInch == 102 && geometry->diagonalInches > 21.6
          && geometry->diagonalInches < 21.7, "48x27 cm at 1920x1080 computes 102 PPI");
    monitor.values["modes"].state = ReadState::PermissionDenied;
    const auto physical = monitorGeometry(monitor);
    check(physical && !physical->pixelsPerInch, "Physical size survives unavailable modes");
    monitor.values["size"].value = "0 27";
    check(!monitorGeometry(monitor), "Zero physical width cannot establish a diagonal");

    return failures ? 1 : 0;
}
