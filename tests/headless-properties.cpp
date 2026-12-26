#include "collectors/devices/deviceproperties.h"
#include "core/fileread.h"
#include "reports/devices/builders.h"
#include "reports/disclosure.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>
#include <cerrno>
#ifdef QT_DBUS_LIB
#include "collectors/devices/systembusquery.h"
#include <QDBusError>
#endif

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

#ifdef QT_DBUS_LIB
    // Exercise completion races and bus errors without contacting any daemon.
    using SystemBusQuery::replyStatus;
    const auto missing = ReadState::Unavailable;
    check(replyStatus({}, true, missing).error == ECANCELED
              && replyStatus({}, false, missing).error == ETIMEDOUT,
          "Interrupted waits must be distinct from local deadlines");
    for (auto code : {QDBusError::NoReply, QDBusError::Timeout, QDBusError::TimedOut}) {
        const auto reply = QDBusMessage::createError(code, "timeout");
        check(replyStatus(reply, false, missing).error == ETIMEDOUT
                  && replyStatus(reply, true, missing).error == ECANCELED,
              "Cancellation takes precedence over a simultaneous bus timeout");
    }
    const auto absent = QDBusMessage::createError(QDBusError::ServiceUnknown, "offline");
    check(replyStatus(absent, false, missing).state == ReadState::Unavailable
              && replyStatus(absent, false, ReadState::Unsupported).state == ReadState::Unsupported,
          "Missing services retain the collector's fallback");
    const auto denied = QDBusMessage::createError(QDBusError::AccessDenied, "denied");
    check(replyStatus(denied, false, missing).state == ReadState::PermissionDenied,
          "Bus permission failures remain distinct");
    Attribute expired;
    SystemBusQuery::call("org.example.Fixture", "/", "org.example.Fixture", "Read", {}, 0, expired);
    check(expired.error == ETIMEDOUT, "An exhausted budget must skip the call");
#endif

    Device device;
    device.path = root.filePath("removed");
    device.name = QStringLiteral("Synthetic adapter");
    device.sysname = QStringLiteral("0000:03:00.0");
    device.subsystem = QStringLiteral("pci");
    device.category = QStringLiteral("display");
    device.generation = 42;
    const auto removed = collectDeviceProperties(device, CollectionPurpose::Properties);
    check(removed.state == ReadState::Removed && removed.error == ENOENT
          && removed.device.path == device.path && removed.device.generation == device.generation,
          "Missing device lost its identity or removal error");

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
    snapshot.device.path = "/sys/devices/pci0000:00/0000:00:02.0";
    snapshot.values["udev/PCI_ID"] = {ReadState::Available, "8086:1234"};
    snapshot.values["udev/ID_SERIAL_SHORT"] = {ReadState::Available, "private-udev"};
    snapshot.values["sysfs/serial"] = {ReadState::Available, "private-sysfs"};
    snapshot.values["sysfs/uid"] = {ReadState::Available, "private-uid"};
    snapshot.values["module/version"] = {ReadState::Available, "1.2.3.4"};
    {
        auto partial = snapshot;
        partial.request = 17;
        partial.storage.applicable = true;
        partial.audio.applicable = true;
        partial.bluetooth.applicable = true;
        partial.networkState = {ReadState::PermissionDenied, {}, EACCES};
        partial.discardFailedRead();
        check(!partial.gpu.drmNodes.isEmpty() && partial.networkState.error == EACCES,
              "A single unavailable field must not invalidate a verified snapshot");

        partial.state = ReadState::Error;
        partial.error = EAGAIN;
        partial.discardFailedRead();
        check(partial.device.path == snapshot.device.path && partial.device.generation == 42
              && partial.request == 17 && partial.state == ReadState::Error && partial.error == EAGAIN,
              "Late validation failure lost the original device, request or error");
        check(partial.values.isEmpty() && partial.gpu.drmNodes.isEmpty()
              && !partial.storage.applicable && !partial.audio.applicable
              && !partial.bluetooth.applicable && partial.networkState.error == 0,
              "Late validation failure retained partial device data");
    }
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
                if (field->value == snapshot.device.path) found = true;
            }
        }
        check(found && general.text().contains("8086:1234"), "Kernel path and hardware IDs remain visible");
        for (const auto *secret : {"private-udev", "private-sysfs", "private-uid"})
            check(general.text().contains(QLatin1String(secret)) == !redact, "Unique IDs follow redaction");
        check(ReportInternal::disclosed(common.driver, redact).text().contains("1.2.3.4"),
              "Module version survives IPv4 scrubbing");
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
        check(safe.count("Unknown service\t[redacted]") == 2
                  && !safe.contains(local) && !safe.contains(remote),
              "Keep controller and peer service names while redacting both UUIDs");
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
