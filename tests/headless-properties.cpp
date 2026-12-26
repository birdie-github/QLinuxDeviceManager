#include "collectors/devices/deviceproperties.h"
#include "core/fileread.h"
#include "reports/devices/builders.h"
#include "reports/disclosure.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

#if defined(QT_WIDGETS_LIB) || defined(QT_GUI_LIB) || defined(QLDM_QUERY_HELPERS) || defined(QLDM_DESKTOP_SESSION)
#error The headless fixture must work without a GUI or private child commands
#endif

int main(int argc, char **argv)
{
    // Fail immediately if a collector ever relaunches this fixture.
    if (argc != 1) return 1;
    QCoreApplication app(argc, argv);
    QTemporaryDir root;
    if (!root.isValid() || !QDir(root.path()).mkpath("drm/card7")) return 1;
    auto directory = PropertyRead::openDirectoryAt(AT_FDCWD, QFile::encodeName(root.path()).constData());
    if (directory.fd < 0) return 1;

    int failures = 0;
    const auto check = [&](bool ok, const char *message) {
        if (!ok) {
            std::fprintf(stderr, "%s\n", message);
            ++failures;
        }
    };

    Device device;
    device.path = root.filePath("removed");
    device.name = QStringLiteral("Synthetic adapter");
    device.sysname = QStringLiteral("0000:03:00.0");
    device.subsystem = QStringLiteral("pci");
    device.category = QStringLiteral("display");
    const auto removed = collectDeviceProperties(device, CollectionPurpose::Properties);
    check(removed.state == ReadState::Removed, "Missing device lost its removal state");

    // Exercise a real family reader on synthetic sysfs without requiring udev
    // to recognize the temporary directory as a live device.
    device.path = root.path();
    DeviceProperties snapshot;
    snapshot.device = device;
    snapshot.state = ReadState::Available;
    snapshot.gpu = collectGpuProperties(directory.fd, device);
    check(snapshot.gpu.helperState.state == ReadState::Unsupported && snapshot.gpu.report.isEmpty(),
          "GPU child should be unsupported");
    check(snapshot.gpu.drmNodes.size() == 1 && snapshot.gpu.drmNodes.first().name == "card7",
          "Passive DRM evidence lost");
    const auto common = DeviceReport::commonReports(snapshot, false);
    check(!common.general.sections.empty() && !common.driver.sections.empty()
              && common.details.mode == DeviceReport::Document::Mode::Values && !common.details.values.isEmpty(),
          "Missing common reports");
    const auto tabs = DeviceReport::tabs(snapshot, QStringLiteral("Unavailable"));
    check(!tabs.isEmpty() && tabs.first().id == "gpu" && !tabs.first().document.sections.empty(),
          "GPU document missing");

    DeviceProperties variable;
    variable.device.subsystem = QStringLiteral("efivarfs");
    variable.efiBytes = QByteArray("raw-private-efi");
    variable.values.insert("efi/hex", {ReadState::Available, {}, 0});
    const auto local = DeviceReport::commonReports(variable, false);
    check(!local.details.values.isEmpty(), "Local EFI fixture has no content");
    for (bool redact : {true, false}) {
        check(ReportInternal::disclosed(local.details, redact).values.isEmpty(),
              "EFI details must remain local even without redaction");
        if (!tabs.isEmpty()) {
            const auto gpu = ReportInternal::disclosed(tabs.first().document, redact);
            check(!gpu.sections.empty(), "Passive GPU status lost");
        }
        const auto general = ReportInternal::disclosed(common.general, redact);
        bool found = false;
        for (const auto &section : general.sections) {
            for (const auto &item : section.items) {
                const auto *field = std::get_if<DeviceReport::Field>(&item);
                if (!field) continue;
                check(field->source.isEmpty() && field->copySource.isEmpty(), "Local provenance escaped");
                if (field->value == device.path) found = true;
            }
        }
        check(found == !redact, "General location privacy");
    }

    {
        DeviceProperties adapter;
        auto &bt = adapter.bluetooth;
        bt.bluezState.state = ReadState::Available;
        // Vendor UUIDs use a predictable fallback without an installed service registry.
        const QString local = "12345678-1234-1234-1234-123456789abc";
        const QString remote = "abcdef01-1234-1234-1234-123456789abc";
        bt.values["UUIDs"] = {ReadState::Available, local};
        BluetoothDeviceProperties peer;
        peer.values["UUIDs"] = {ReadState::Available, remote};
        bt.devices.append(peer);
        const auto page = DeviceReport::bluetooth(adapter);
        const auto full = ReportInternal::disclosed(page, false).text();
        const auto safe = ReportInternal::disclosed(page, true).text();
        check(full.count("Unknown service") == 2 && full.contains(local) && full.contains(remote),
              "Unredacted Bluetooth services lost names or UUIDs");
        check(safe.contains("Unknown service\t[redacted]") && safe.contains("[redacted]\t[redacted]")
                  && safe.count("Unknown service") == 1 && !safe.contains(local) && !safe.contains(remote),
              "Redacted Bluetooth reports should retain only controller service names");
    }

    Device camera;
    camera.path = root.path();
    camera.subsystem = QStringLiteral("video4linux");
    camera.sysname = QStringLiteral("video7");
    const auto video = collectCameraProperties(directory.fd, camera, QStringLiteral("/dev/video7"));
    check(video.applicable && video.state.state == ReadState::Unsupported, "Camera child should be unsupported");

    Device output;
    output.subsystem = QStringLiteral("drm");
    output.sysname = QStringLiteral("card7-DP-1");
    const auto connected = collectDisplayProperties(output, {ReadState::Available, QStringLiteral("connected"), 0});
    const auto disconnected = collectDisplayProperties(output, {ReadState::Available, QStringLiteral("disconnected"), 0});
    check(connected.status.state == ReadState::Unsupported, "Unexpected desktop session query");
    check(disconnected.status.state == ReadState::Available && disconnected.status.value == "disconnected",
          "Kernel disconnect state lost");
    return failures ? 1 : 0;
}
