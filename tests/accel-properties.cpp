#include "collectors/devices/graphics/accelproperties.h"
#include "reports/valueformat.h"
#include "collectors/inventory/device.h"
#include "collectors/inventory/devicepresentation.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QLocale>
#include <QTemporaryDir>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>

namespace {
bool writeTextFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size();
}
} // namespace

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

    // 1. Pure formatting / parsing helpers.
    using Kind = DrmNodeInfo::Kind;
    check(DrmNodeInfo::acceptsName("card0", Kind::Graphics)
              && DrmNodeInfo::acceptsName("renderD128", Kind::Graphics)
              && !DrmNodeInfo::acceptsName("card0-HDMI-A-1", Kind::Graphics)
              && !DrmNodeInfo::acceptsName("renderD", Kind::Graphics)
              && !DrmNodeInfo::acceptsName("accel0", Kind::Graphics),
          "Graphics discovery accepts only numbered card and render nodes");
    check(DrmNodeInfo::acceptsName("accel10", Kind::Compute)
              && !DrmNodeInfo::acceptsName("accel", Kind::Compute)
              && !DrmNodeInfo::acceptsName("accel0x", Kind::Compute)
              && !DrmNodeInfo::acceptsName("card0", Kind::Compute),
          "Compute discovery accepts only numbered accelerator nodes");

    check(formatIvpuApiVersion((3ULL << 16) | 27ULL) == QStringLiteral("3.27"),
          "formatIvpuApiVersion decodes major.minor");
    check(formatAccelPowerMode(0) == QStringLiteral("Default"), "Power mode 0 decoded");
    check(formatAccelPowerMode(4) == QStringLiteral("Turbo"), "Power mode 4 decoded");
    check(formatAccelPowerMode(99).isEmpty(), "Unknown power mode returns empty");
    check(formatAccelBusyTime(0) == QStringLiteral("0 ms"), "Zero busy time formatted");
    check(formatMemorySize(68714496ULL) == QLocale().toString(65.53, 'f', 2) + " MiB",
          "Allocated memory formatted in MiB");

    // 2. Classification and refinePresentation promotion.
    Device intelPci;
    intelPci.path = QStringLiteral("/sys/devices/pci0000:00/0000:00:0b.0");
    intelPci.subsystem = QStringLiteral("pci");
    intelPci.sysname = QStringLiteral("0000:00:0b.0");
    intelPci.properties.insert(QStringLiteral("PCI_CLASS"), QStringLiteral("120000"));
    classify(intelPci);
    check(intelPci.category == QStringLiteral("accel") && !intelPci.hidden,
          "PCI base class 0x12 classified as accel");

    // AMD XDNA uses PCI class 0x1180 (Signal Processing), promoted when owning accel0.
    Device amdPci;
    amdPci.path = QStringLiteral("/sys/devices/pci0000:00/0000:00:08.2/0000:c5:00.1");
    amdPci.subsystem = QStringLiteral("pci");
    amdPci.sysname = QStringLiteral("0000:c5:00.1");
    amdPci.properties.insert(QStringLiteral("PCI_CLASS"), QStringLiteral("118000"));
    classify(amdPci);
    check(amdPci.category == QStringLiteral("system"),
          "PCI 0x1180 starts as system before presentation pass");

    Device amdAccel;
    amdAccel.path = amdPci.path + QStringLiteral("/accel/accel0");
    amdAccel.parentPath = amdPci.path;
    amdAccel.subsystem = QStringLiteral("accel");
    amdAccel.sysname = QStringLiteral("accel0");
    classify(amdAccel);
    check(amdAccel.category == QStringLiteral("accel") && !amdAccel.hidden,
          "accel0 classified as accel");

    QVector<Device> devices {amdPci, amdAccel};
    refinePresentation(devices);
    check(devices[0].category == QStringLiteral("accel") && !devices[0].hidden,
          "Parent PCI device with accel0 child promoted to accel category");
    check(devices[1].hidden && devices[1].representedByPath == amdPci.path,
          "accel0 child hidden in normal view and linked to PCI parent");

    // 3. Synthetic sysfs collection (Intel NPU layout).
    QTemporaryDir temp;
    check(temp.isValid(), "Temporary directory created");
    if (temp.isValid()) {
        const int nodeFd = open(QFile::encodeName(temp.path()).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        check(nodeFd >= 0, "Opened synthetic DRM node");
        if (nodeFd >= 0) {
            const auto readNode = [&](const QString &name, DrmNodeInfo::Kind kind) {
                return DrmNodeInfo::read(nodeFd, name, temp.path(), kind);
            };
            check(readNode("renderD128", DrmNodeInfo::Kind::Graphics).devNode == "/dev/dri/renderD128",
                  "Missing uevent uses the graphics fallback");
            const QString event = temp.path() + QStringLiteral("/uevent");
            check(writeTextFile(event, "DEVNAME=../other\n")
                      && readNode("accel0", DrmNodeInfo::Kind::Compute).devNode == "/dev/accel/accel0",
                  "Invalid DEVNAME uses the compute fallback");
            check(writeTextFile(event, "MAJOR=226\nDEVNAME=dri/custom\n")
                      && readNode("card0", DrmNodeInfo::Kind::Graphics).devNode == "/dev/dri/custom",
                  "Relative DEVNAME takes precedence over the fallback");

            QDir parent(temp.path());
            for (const auto *path : {"drm/card10", "drm/card2", "drm/card2-HDMI-A-1", "drm/renderD128",
                                     "drm/accel0", "accel/card0", "accel/accel10", "accel/accel2"})
                check(parent.mkpath(QString::fromLatin1(path)), "Create synthetic node directory");
            const auto graphics = DrmNodeInfo::collectChildren(nodeFd, temp.path(), Kind::Graphics);
            check(graphics.size() == 3 && graphics[0].name == "card2" && graphics[1].name == "card10"
                      && graphics[2].sysPath == temp.path() + "/drm/renderD128",
                  "Graphics scan orders cards naturally and excludes connectors and compute nodes");
            const auto compute = DrmNodeInfo::collectChildren(nodeFd, temp.path(), Kind::Compute);
            check(compute.size() == 2 && compute[0].name == "accel2" && compute[1].name == "accel10",
                  "Compute scan orders accelerators naturally and excludes graphics nodes");
            for (int i = 0; i < 14; ++i)
                check(parent.mkpath(QStringLiteral("accel/other%1").arg(i)), "Create extra directory");
            check(DrmNodeInfo::collectChildren(nodeFd, temp.path(), Kind::Compute).isEmpty(),
                  "Over-limit directories reject the whole scan before filtering");
            close(nodeFd);
        }

        const QString root = temp.path() + QStringLiteral("/0000:00:0b.0");
        QDir().mkpath(root + QStringLiteral("/accel/accel0"));
        QDir().mkpath(root + QStringLiteral("/freq"));
        QDir().mkpath(root + QStringLiteral("/power"));

        writeTextFile(root + QStringLiteral("/accel/accel0/dev"), "261:0\n");
        writeTextFile(root + QStringLiteral("/accel/accel0/uevent"),
                      "MAJOR=261\nMINOR=0\nDEVNAME=accel/accel0\nDEVTYPE=accel_minor\n");
        writeTextFile(root + QStringLiteral("/power_state"), "D3hot\n");
        writeTextFile(root + QStringLiteral("/power/runtime_status"), "suspended\n");
        writeTextFile(root + QStringLiteral("/power/control"), "auto\n");
        writeTextFile(root + QStringLiteral("/sched_mode"), "HW\n");
        writeTextFile(root + QStringLiteral("/freq/current_freq"), "0\n");
        writeTextFile(root + QStringLiteral("/freq/hw_min_freq"), "650\n");
        writeTextFile(root + QStringLiteral("/freq/hw_efficient_freq"), "950\n");
        writeTextFile(root + QStringLiteral("/freq/hw_max_freq"), "2050\n");
        writeTextFile(root + QStringLiteral("/freq/set_min_freq"), "650\n");
        writeTextFile(root + QStringLiteral("/freq/set_max_freq"), "2050\n");
        writeTextFile(root + QStringLiteral("/npu_memory_utilization"), "68714496\n");
        writeTextFile(root + QStringLiteral("/npu_busy_time_us"), "0\n");

        writeTextFile(root + QStringLiteral("/npu_current_frequency_mhz"), "810\n");
        writeTextFile(root + QStringLiteral("/fw_version"), "\n");
        check(symlink("../../iommu_groups/17", QFile::encodeName(root + "/iommu_group").constData()) == 0,
              "Created synthetic IOMMU group link");

        Device d;
        d.path = root;
        d.subsystem = QStringLiteral("pci");
        d.sysname = QStringLiteral("0000:00:0b.0");
        d.category = QStringLiteral("accel");
        d.driver = QStringLiteral("intel_vpu");

        const int fd = open(QFile::encodeName(root).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        check(fd >= 0, "Opened synthetic NPU sysfs directory");
        if (fd >= 0) {
            const AccelProperties props = collectAccelProperties(fd, d);
            check(writeTextFile(root + "/accel/accel0/dev", "261:+0") &&
                  collectAccelProperties(fd, d).ioctl.status.error == EPROTO,
                  "Malformed device identity prevents the accelerator query");
            close(fd);
            check(props.applicable, "collectAccelProperties marks accel device applicable");
            check(props.nodes.size() == 1 && props.nodes[0].name == QStringLiteral("accel0")
                      && props.nodes[0].devNode == QStringLiteral("/dev/accel/accel0")
                      && props.nodes[0].devNumber == QStringLiteral("261:0"),
                  "Collected accel0 node metadata");
            check(props.sysfs.value(QStringLiteral("power_state")).value == QStringLiteral("D3hot"),
                  "Collected power_state");
            check(props.sysfs.value(QStringLiteral("sched_mode")).value == QStringLiteral("HW"),
                  "Collected sched_mode");
            check(props.sysfs.value(QStringLiteral("freq/hw_max")).value == QStringLiteral("2050")
                      && props.sysfs.value(QStringLiteral("freq/hw_efficient")).value == QStringLiteral("950"),
                  "Collected NPU frequency table");
            check(props.sysfs.value(QStringLiteral("npu_memory_utilization")).value == QStringLiteral("68714496"),
                  "Collected NPU memory utilization");
            check(props.sysfs.value("iommu_group").value == "17"
                      && props.sources.value("iommu_group") == root + "/iommu_group",
                  "Keep the link basename and the original sysfs source");
            check(props.sysfs.value("npu_current_freq").value == "810"
                      && props.sources.value("npu_current_freq") == root + "/npu_current_frequency_mhz"
                      && props.sources.value("runtime_status") == root + "/power/runtime_status",
                  "Aliases preserve the exact source paths");
            check(props.sysfs.value("freq/current").value == "0"
                      && props.sources.value("freq/current") == root + "/freq/current_freq",
                  "A zero reading is valid in a nested frequency directory");
            check(!props.sysfs.contains("fw_version") && !props.sources.contains("fw_version")
                      && !props.sysfs.contains("vbnv") && !props.sources.contains("vbnv"),
                  "Empty and absent optional attributes leave no orphan sources");
        }
    }

    return failures ? 1 : 0;
}
