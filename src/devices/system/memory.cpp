#include "internal.h"
#include "devices/directoryscan.h"

#include <QRegularExpression>
#include <QStringList>
#include <libudev.h>
#include <cerrno>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>

namespace {
constexpr int maxMemoryDevices = 4096;
constexpr int maxDetailedMemoryDevices = 256;
constexpr int maxMemoryString = 256;
constexpr int maxMemoryBytes = 1024 * 1024;
const char *const memoryArraySuffixes[] = {
    "MAX_CAPACITY", "ERROR_CORRECTION", "LOCATION", "USE"
};
const char *const memorySuffixes[] = {
    "SIZE", "PRESENT", "NON_VOLATILE_SIZE", "VOLATILE_SIZE", "LOCATOR", "BANK_LOCATOR",
    "TYPE", "FORM_FACTOR", "TYPE_DETAIL", "MEMORY_TECHNOLOGY",
    "SPEED_MTS", "CONFIGURED_SPEED_MTS",
    "DATA_WIDTH", "TOTAL_WIDTH", "RANK",
    "CONFIGURED_VOLTAGE", "MINIMUM_VOLTAGE", "MAXIMUM_VOLTAGE",
    "MANUFACTURER", "PART_NUMBER"
};
} // namespace

namespace SystemInternal {
void installedMemory(SystemProperties &result)
{
    const auto failure = [&](const Attribute &status) {
        result.values["physical_memory"] = status;
        result.memoryDevices.status = status;
    };
    std::unique_ptr<udev, decltype(&udev_unref)> context(udev_new(), &udev_unref);
    if (!context) { failure(systemFailure(ENOMEM)); return; }
    errno = 0;
    std::unique_ptr<udev_device, decltype(&udev_device_unref)> device(
        udev_device_new_from_subsystem_sysname(context.get(), "dmi", "id"), &udev_device_unref);
    if (!device) { failure(errno ? systemFailure(errno) : Attribute()); return; }
    QHash<QString, QString> properties;
    int copiedBytes = 0;
    const auto copy = [&](const QString &key, int limit = maxMemoryString) {
        const char *raw = udev_device_get_property_value(device.get(), key.toUtf8().constData());
        if (!raw) return true;
        const size_t length = strnlen(raw, static_cast<size_t>(limit + 1));
        if (length > static_cast<size_t>(limit) || copiedBytes > maxMemoryBytes - static_cast<int>(length)) return false;
        copiedBytes += static_cast<int>(length);
        properties.insert(key, QString::fromUtf8(raw, static_cast<int>(length)));
        return true;
    };
    const QString countKey = "MEMORY_ARRAY_NUM_DEVICES";
    if (!copy(countKey, 64)) { failure(systemFailure(EOVERFLOW)); return; }
    qulonglong count = 0;
    if (!properties.contains(countKey)) return;
    if (!unsignedDecimal(properties.value(countKey), count)) { failure(systemFailure(EINVAL)); return; }
    if (count > maxMemoryDevices) { failure(systemFailure(EOVERFLOW)); return; }
    // Capacity and metadata share one owned udev database snapshot. Optional
    // metadata bounds must not invalidate the existing installed-RAM calculation.
    for (qulonglong index = 0; index < count; ++index) {
        if (QThread::currentThread()->isInterruptionRequested()) { failure(systemFailure(ECANCELED)); return; }
        const QString prefix = QStringLiteral("MEMORY_DEVICE_%1_").arg(index);
        for (const char *suffix : {"SIZE", "PRESENT", "NON_VOLATILE_SIZE"})
            if (!copy(prefix + QLatin1String(suffix), 64)) { failure(systemFailure(EOVERFLOW)); return; }
    }
    result.values["physical_memory"] = parseInstalledMemory(properties);
    for (const char *suffix : memoryArraySuffixes) {
        const QString key = QStringLiteral("MEMORY_ARRAY_") + QLatin1String(suffix);
        if (!properties.contains(key) && !copy(key)) { result.memoryDevices.status = systemFailure(EOVERFLOW); return; }
    }
    if (count > maxDetailedMemoryDevices) { result.memoryDevices.status = systemFailure(EOVERFLOW); return; }
    for (qulonglong index = 0; index < count; ++index) {
        if (QThread::currentThread()->isInterruptionRequested()) { result.memoryDevices.status = systemFailure(ECANCELED); return; }
        const QString prefix = QStringLiteral("MEMORY_DEVICE_%1_").arg(index);
        for (const char *suffix : memorySuffixes) {
            const QString key = prefix + QLatin1String(suffix);
            if (!properties.contains(key) && !copy(key)) { result.memoryDevices.status = systemFailure(EOVERFLOW); return; }
        }
    }
    result.memoryDevices = parseMemoryDevices(properties);
}

void collectMemoryEdac(SystemProperties &result)
{
    MemoryEdacInfo &edac = result.memoryDevices.edac;
    const QString root = QStringLiteral("/sys/devices/system/edac/mc");
    edac.source = root + QStringLiteral("/mc*/{mc_name,dimm*/edac_mode,csrow*/edac_mode}");
    const DirectoryNames controllers = boundedDirectoryNames(root, 64, {QStringLiteral("mc[0-9]*")});
    if (QThread::currentThread()->isInterruptionRequested()) return;
    edac.probed = true;
    if (controllers.error || controllers.names.isEmpty()) return;
    static const QRegularExpression mcRegex(QStringLiteral("^mc[0-9]+$"));
    for (const QString &mc : controllers.names) {
        if (QThread::currentThread()->isInterruptionRequested()) return;
        if (!mcRegex.match(mc).hasMatch()) continue;
        ++edac.controllerCount;
        const QString mcDir = root + '/' + mc;
        const Attribute name = readText(mcDir + QStringLiteral("/mc_name"), 128);
        if (name.state == ReadState::Available && !name.value.isEmpty() && !edac.controllers.contains(name.value))
            edac.controllers.append(name.value);
        for (const QString &pattern : {QStringLiteral("dimm*"), QStringLiteral("csrow*")}) {
            const DirectoryNames entries = boundedDirectoryNames(mcDir, 64, {pattern});
            if (entries.error) continue;
            for (const QString &entry : entries.names) {
                const Attribute mode = readText(mcDir + '/' + entry + QStringLiteral("/edac_mode"), 64);
                if (mode.state == ReadState::Available && !mode.value.isEmpty()
                    && mode.value.compare(QLatin1String("none"), Qt::CaseInsensitive) != 0
                    && !edac.edacModes.contains(mode.value)) {
                    edac.edacModes.append(mode.value);
                }
            }
        }
    }
}
} // namespace SystemInternal

Attribute parseInstalledMemory(const QHash<QString, QString> &properties)
{
    using namespace SystemInternal;

    const QString countKey = "MEMORY_ARRAY_NUM_DEVICES";
    if (!properties.contains(countKey)) return {};
    qulonglong count = 0, total = 0;
    if (!unsignedDecimal(properties.value(countKey), count)) return systemFailure(EINVAL);
    if (count > 4096) return systemFailure(EOVERFLOW);
    for (qulonglong slot = 0; slot < count; ++slot) {
        const QString prefix = QStringLiteral("MEMORY_DEVICE_%1_").arg(slot);
        const QString present = properties.value(prefix + "PRESENT");
        const QString size = properties.value(prefix + "SIZE");
        if (present == "0") {
            if (!size.isEmpty() && size != "0") return systemFailure(EINVAL);
            continue; // Explicitly empty slots do not require a capacity.
        }
        if (!present.isEmpty() && present != "1") return systemFailure(EINVAL);
        qulonglong bytes = 0;
        if (size.isEmpty()) return {}; // Unknown slot invalidates the entire total.
        if (!unsignedDecimal(size, bytes)) return systemFailure(EINVAL);
        if (!bytes) return {};
        const QString persistent = properties.value(prefix + "NON_VOLATILE_SIZE");
        qulonglong nonVolatile = 0;
        if (!persistent.isEmpty() && persistent != "Unknown") {
            if (!unsignedDecimal(persistent, nonVolatile)) return systemFailure(EINVAL);
            // SIZE may include persistent capacity; do not call that installed RAM.
            if (nonVolatile) return {ReadState::Unsupported, {}, 0};
        }
        if (total > std::numeric_limits<qulonglong>::max() - bytes) return systemFailure(EOVERFLOW);
        total += bytes;
    }
    return total ? available(QString::number(total)) : Attribute();
}

FirmwareMemoryInformation parseMemoryDevices(const QHash<QString, QString> &properties)
{
    using namespace SystemInternal;

    FirmwareMemoryInformation result;
    const QString countKey = "MEMORY_ARRAY_NUM_DEVICES";
    if (!properties.contains(countKey)) return result;
    qulonglong count = 0;
    if (!unsignedDecimal(properties.value(countKey), count)) { result.status = systemFailure(EINVAL); return result; }
    if (count > maxDetailedMemoryDevices) { result.status = systemFailure(EOVERFLOW); return result; }
    int bytes = 0;
    const auto numeric = [](const QString &key) {
        return key == "SIZE" || key == "VOLATILE_SIZE" || key == "NON_VOLATILE_SIZE"
            || key == "SPEED_MTS" || key == "CONFIGURED_SPEED_MTS"
            || key == "DATA_WIDTH" || key == "TOTAL_WIDTH" || key == "RANK"
            || key == "CONFIGURED_VOLTAGE" || key == "MINIMUM_VOLTAGE" || key == "MAXIMUM_VOLTAGE";
    };
    const auto zeroMeansUnknown = [](const QString &key) {
        return key == "SPEED_MTS" || key == "CONFIGURED_SPEED_MTS"
            || key == "DATA_WIDTH" || key == "TOTAL_WIDTH" || key == "RANK"
            || key == "CONFIGURED_VOLTAGE" || key == "MINIMUM_VOLTAGE" || key == "MAXIMUM_VOLTAGE";
    };
    const QStringList placeholders = {"unknown", "not specified", "not provided", "none",
        "to be filled by o.e.m.", "default string"};
    for (const char *suffix : memoryArraySuffixes) {
        const QString key = QLatin1String(suffix);
        const QString raw = properties.value(QStringLiteral("MEMORY_ARRAY_") + key);
        const qsizetype byteSize = raw.toUtf8().size();
        if (byteSize > maxMemoryString || bytes > maxMemoryBytes - byteSize) {
            result.devices.clear(); result.array.clear(); result.status = systemFailure(EOVERFLOW); return result;
        }
        bytes += static_cast<int>(byteSize);
        const QString text = raw.trimmed();
        Attribute value;
        if (key == "MAX_CAPACITY") {
            if (!text.isEmpty() && !placeholders.contains(text.toLower())) {
                qulonglong amount = 0;
                if (!unsignedDecimal(text, amount)) value = systemFailure(EINVAL);
                else if (amount) value = available(text);
            }
        } else if (key == "ERROR_CORRECTION") {
            // "None" is a meaningful SMBIOS Type 16 declaration, distinct from "Unknown".
            if (!text.isEmpty() && text.compare(QLatin1String("unknown"), Qt::CaseInsensitive) != 0
                && text.compare(QLatin1String("other"), Qt::CaseInsensitive) != 0) {
                value = available(text);
            }
        } else if (!text.isEmpty() && !placeholders.contains(text.toLower())) {
            value = available(text);
        }
        result.array.insert(key, value);
    }
    for (qulonglong index = 0; index < count; ++index) {
        if (QThread::currentThread()->isInterruptionRequested()) {
            result.devices.clear(); result.status = systemFailure(ECANCELED); return result;
        }
        FirmwareMemoryDevice record;
        record.index = static_cast<int>(index);
        const QString prefix = QStringLiteral("MEMORY_DEVICE_%1_").arg(index);
        for (const char *suffix : memorySuffixes) {
            const QString key = QLatin1String(suffix);
            const QString raw = properties.value(prefix + key);
            const qsizetype byteSize = raw.toUtf8().size();
            if (byteSize > maxMemoryString || bytes > maxMemoryBytes - byteSize) {
                result.devices.clear(); result.status = systemFailure(EOVERFLOW); return result;
            }
            bytes += static_cast<int>(byteSize);
            const QString text = raw.trimmed();
            Attribute value;
            if (!text.isEmpty() && !placeholders.contains(text.toLower())) {
                value = available(text);
                qulonglong amount = 0;
                if (key == "PRESENT") {
                    if (text != "0" && text != "1") value = systemFailure(EINVAL);
                } else if (numeric(key)) {
                    if (!unsignedDecimal(text, amount)) value = systemFailure(EINVAL);
                    else if (!amount && zeroMeansUnknown(key)) value = {};
                }
            }
            record.values.insert(key, value);
        }
        const Attribute present = record.values.value("PRESENT");
        if (present.state == ReadState::Available && present.value == "0") {
            for (const char *suffix : {"SIZE", "VOLATILE_SIZE", "NON_VOLATILE_SIZE"}) {
                Attribute &capacity = record.values[QLatin1String(suffix)];
                if (capacity.state == ReadState::Error
                    || (capacity.state == ReadState::Available && capacity.value.toULongLong() != 0)) {
                    capacity = systemFailure(EINVAL);
                    record.values["PRESENT"] = systemFailure(EINVAL);
                } else capacity = {ReadState::NotApplicable, {}, 0};
            }
        } else {
            // A zero total capacity does not establish an empty device.
            Attribute &capacity = record.values["SIZE"];
            if (capacity.state == ReadState::Available && capacity.value.toULongLong() == 0) capacity = {};
        }
        result.devices.append(std::move(record));
    }
    result.status = available(QString::number(count));
    return result;
}
