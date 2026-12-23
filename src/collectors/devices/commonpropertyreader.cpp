#include "commonpropertyreader.h"
#include "devicematch.h"
#include "core/propertyreadhelpers.h"
#include "collectors/inventory/acpivendors.h"
#include "collectors/devices/power/powerfields.h"
#include <libudev.h>
#ifdef QLDM_HAVE_KMOD
#include <libkmod.h>
#endif
#include <QDir>
#include <QFileInfo>
#include <QThread>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <unistd.h>

namespace PropertyRead {
Attribute boundedText(const char *value)
{
    if (!value) return {};
    const size_t length = strnlen(value, attributeLimit + 1);
    return length > attributeLimit ? failure(EOVERFLOW)
        : available(QString::fromUtf8(value, static_cast<int>(length)));
}
void sysfs(CommonProperties &result, int fd, const char *key)
{
    const QString name = QLatin1String(key);
    put(result, "sysfs/" + name, readText(fd, key), result.device.path + '/' + name);
}
}
using namespace PropertyRead;

namespace {
void moduleMetadata(CommonProperties &result, int driverFd)
{
    Attribute owner = linkName(driverFd, "module");
    put(result, "module/name", owner, result.values.value("driver/path").value + "/module");
    const QStringList fields {"filename", "version", "description", "author", "license", "firmware"};
    for (const QString &key : fields)
        put(result, "module/" + key, {}, QStringLiteral("installed module metadata"));
    put(result, "module/type", {}, QStringLiteral("kernel module initstate"));
    put(result, "module/runtime_version", {}, QStringLiteral("kernel module version"));
    if (owner.state != ReadState::Available || owner.value.isEmpty()) return;
    Descriptor moduleFd(openat(driverFd, "module", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (moduleFd.fd >= 0) {
        put(result, "module/runtime_version", readText(moduleFd.fd, "version"),
            QStringLiteral("/sys/module/%1/version").arg(owner.value));
        const Attribute state = readText(moduleFd.fd, "initstate");
        put(result, "module/type", state.state == ReadState::Available ? Attribute() : state,
            QStringLiteral("/sys/module/%1/initstate").arg(owner.value));
        if (state.state == ReadState::Available
            && (state.value == "live" || state.value == "coming" || state.value == "going"))
            put(result, "module/type", available("modular"), QStringLiteral("/sys/module/%1/initstate").arg(owner.value));
    } else {
        const Attribute error = failure(errno);
        put(result, "module/runtime_version", error, QStringLiteral("kernel module version"));
        put(result, "module/type", error, QStringLiteral("kernel module initstate"));
    }
#ifdef QLDM_HAVE_KMOD
    const char *const noConfiguration[] = {nullptr};
    std::unique_ptr<kmod_ctx, decltype(&kmod_unref)> context(kmod_new(nullptr, noConfiguration), &kmod_unref);
    kmod_module *raw = nullptr;
    const QByteArray name = owner.value.toUtf8();
    const int status = context ? kmod_module_new_from_name_lookup(context.get(), name.constData(), &raw) : -ENOMEM;
    std::unique_ptr<kmod_module, decltype(&kmod_module_unref)> module(raw, &kmod_module_unref);
    if (status < 0 || !module) {
        if (status < 0)
            for (const QString &key : fields) result.values["module/" + key] = failure(-status);
        return;
    }
    const Attribute filename = boundedText(kmod_module_get_path(module.get()));
    put(result, "module/filename", filename, QStringLiteral("libkmod: running-kernel installed module index"));
    kmod_list *info = nullptr;
    const int count = kmod_module_get_info(module.get(), &info);
    if (count < 0) {
        for (const QString &key : fields)
            if (key != "filename") result.values["module/" + key] = failure(-count);
    } else {
        kmod_list *entry = nullptr;
        int examined = 0;
        kmod_list_foreach(entry, info) {
            if (QThread::currentThread()->isInterruptionRequested()) break;
            if (++examined > 4096) {
                for (const QString &key : fields)
                    if (key != "filename") result.values["module/" + key] = failure(EOVERFLOW);
                break;
            }
            const Attribute keyText = boundedText(kmod_module_info_get_key(entry));
            const QString key = keyText.value;
            if (keyText.state != ReadState::Available || key == "filename" || !fields.contains(key)) continue;
            Attribute value = boundedText(kmod_module_info_get_value(entry));
            const Attribute previous = result.values.value("module/" + key);
            if (previous.state == ReadState::Error) continue;
            if (value.state == ReadState::Available && previous.state == ReadState::Available) {
                value.value = previous.value + '\n' + value.value;
                if (value.value.toUtf8().size() > attributeLimit) value = failure(EOVERFLOW);
            }
            put(result, "module/" + key, value,
                filename.state == ReadState::Available ? filename.value + ": .modinfo/" + key
                                                       : QStringLiteral("libkmod: installed metadata/%1").arg(key));
        }
    }
    kmod_module_info_free_list(info);
#else
    for (const QString &key : fields) result.values["module/" + key].state = ReadState::Unsupported;
#endif
}
}

void collectCommonDeviceProperties(CommonProperties &result, const CollectDeviceDetails &details)
{
    const Device &d = result.device;
    if (DeviceMatch::efi(d)) {
        result.state = ReadState::NotApplicable;
        return;
    }
    const QByteArray path = d.path.toUtf8();
    auto deviceFd = openDirectoryAt(AT_FDCWD, path.constData());
    if (deviceFd.fd < 0) {
        result.error = errno;
        result.state = errno == ENOENT || errno == ENODEV ? ReadState::Removed : failure(errno).state;
        return;
    }
    struct stat before {};
    if (fstat(deviceFd.fd, &before) != 0) {
        result.error = errno; result.state = ReadState::Error; return;
    }
    const QString identity = inodeIdentity(before);
    if (!d.incarnation.startsWith(identity + ':')) { result.state = ReadState::Removed; return; }
    result.state = ReadState::Available;
    {
        std::unique_ptr<udev, decltype(&udev_unref)> context(udev_new(), &udev_unref);
        std::unique_ptr<udev_device, decltype(&udev_device_unref)> raw(
            context ? udev_device_new_from_syspath(context.get(), path.constData()) : nullptr, &udev_device_unref);
        if (!raw) {
            result.state = ReadState::Error;
            result.error = context ? EIO : ENOMEM;
            return;
        }
        const QString stamp = boundedText(udev_device_get_property_value(raw.get(), "USEC_INITIALIZED")).value;
        if (identity + ':' + stamp != d.incarnation) { result.state = ReadState::Removed; return; }
        // Selected udev metadata only; no unbounded property dump.
        for (const char *key : {"ID_VENDOR_FROM_DATABASE", "ID_VENDOR", "ID_MODEL_FROM_DATABASE", "ID_MODEL",
                "ID_BUS", "ID_PATH", "ID_PATH_TAG", "ID_SERIAL", "ID_SERIAL_SHORT", "ID_REVISION",
                "ID_VENDOR_ID", "ID_MODEL_ID", "PCI_ID", "PCI_SUBSYS_ID", "PCI_CLASS", "PCI_SLOT_NAME",
                "PRODUCT", "PHYS", "MODALIAS", "DEVNAME", "DEVTYPE", "DRIVER", "ID_NET_DRIVER",
                "ID_USB_DRIVER", "ID_FIRMWARE_FROM_DATABASE"}) {
            const Attribute value = boundedText(udev_device_get_property_value(raw.get(), key));
            if (value.state != ReadState::Unavailable)
                put(result, QStringLiteral("udev/") + QLatin1String(key), value, QStringLiteral("udev: %1 on %2").arg(QLatin1String(key), d.path));
        }
        const Attribute alias = result.values.value("udev/MODALIAS");
        if (alias.state == ReadState::Available) {
            const AcpiVendor vendor = acpiVendor(d.subsystem, alias.value);
            if (!vendor.name.isEmpty())
                put(result, "acpi/vendor", {ReadState::Available, vendor.name, 0}, vendor.source);
        }
        const Attribute driverLink = linkTarget(deviceFd.fd, "driver");
        Attribute driverPath = driverLink;
        if (driverPath.state == ReadState::Available)
            driverPath.value = QDir::cleanPath(driverPath.value.startsWith('/') ? driverPath.value : d.path + '/' + driverPath.value);
        put(result, "driver/path", driverPath, d.path + "/driver");
        Attribute binding = driverLink;
        if (binding.state == ReadState::Available) binding.value = QFileInfo(binding.value).fileName();
        else if (binding.state == ReadState::Unavailable && binding.error == ENOENT) binding = available(QString());
        put(result, "driver/name", binding, d.path + "/driver");
        if (driverLink.state == ReadState::Available) {
            // Follow this one documented kernel link, never a guessed parent driver.
            Descriptor driverFd(openat(deviceFd.fd, "driver", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
            if (driverFd.fd >= 0) {
                put(result, "driver/bus", linkName(deviceFd.fd, "subsystem"), d.path + "/subsystem");
                moduleMetadata(result, driverFd.fd);
            } else put(result, "module/name", failure(errno), driverPath.value + "/module");
        }
        QStringList attributes;
        if (d.subsystem == "pci") attributes = {"vendor", "device", "subsystem_vendor", "subsystem_device", "class", "revision", "power_state", "dma_mask_bits", "consistent_dma_mask_bits", "numa_node", "ari_enabled", "modalias"};
        else if (d.subsystem == "usb") attributes = {"idVendor", "idProduct", "bcdDevice", "manufacturer", "product", "serial", "authorized", "busnum", "devnum", "version", "speed", "modalias"};
        else if (d.subsystem == "input") attributes = {"name", "phys", "uniq", "modalias"};
        else if (d.subsystem == "nvme") attributes = {"model", "serial", "firmware_rev", "state"};
        else if (DeviceMatch::power(d)) {
            attributes.append(QLatin1String(PowerFields::type));
            for (const auto *key : PowerFields::identity) attributes.append(QLatin1String(key));
        } else if (d.subsystem == "net") attributes = {"address", "addr_assign_type", "type", "mtu", "ifindex", "operstate", "flags"};
        else if (DeviceMatch::connector(d)) attributes = {"status", "enabled"};
        else if (d.subsystem == "hdaudio") attributes = {"vendor_name", "chip_name", "vendor_id", "subsystem_id", "revision_id"};
        else if (d.subsystem == "acpi") attributes = {"hid", "uid", "path", "modalias"};
        else if (d.subsystem == "pnp" || d.subsystem == "platform" || d.subsystem == "hid") attributes = {"modalias"};
        else if (d.subsystem == "video4linux") attributes = {"name", "index"};
        else if (d.subsystem == "sound" && d.sysname.startsWith("card")) attributes = {"id"};
        for (const QString &key : attributes) {
            if (QThread::currentThread()->isInterruptionRequested()) break;
            const QByteArray name = key.toLatin1();
            sysfs(result, deviceFd.fd, name.constData());
        }
        if (details && !QThread::currentThread()->isInterruptionRequested())
            details(deviceFd.fd, boundedText(udev_device_get_devnode(raw.get())).value);
        // Binding can change during a read even if the device instance remains.
        const Attribute afterLink = linkTarget(deviceFd.fd, "driver");
        if (afterLink.state != driverLink.state || afterLink.value != driverLink.value || afterLink.error != driverLink.error) {
            result.state = ReadState::Error;
            result.error = EAGAIN;
        }
    }
    struct stat after {};
    if (lstat(path.constData(), &after) != 0) {
        result.error = errno;
        result.state = errno == ENOENT || errno == ENODEV ? ReadState::Removed : failure(errno).state;
    } else if (inodeIdentity(after) != identity) result.state = ReadState::Removed;
    if (QThread::currentThread()->isInterruptionRequested()) { result.state = ReadState::Error; result.error = ECANCELED; }
    if (result.state != ReadState::Available) {
        result.values.clear();
        result.sources.clear();
    }
}

Attribute checkDeviceIdentity(const Device &device)
{
    const QByteArray path = device.path.toUtf8();
    struct stat info {};
    if (lstat(path.constData(), &info) != 0) {
        const int code = errno;
        if (code == ENOENT || code == ENODEV) return {ReadState::Removed, {}, code};
        return failure(code);
    }
    const QString identity = inodeIdentity(info);
    if (DeviceMatch::efi(device)) {
        if (identity != device.incarnation) return failure(ENODEV);
        if (!S_ISREG(info.st_mode) || !(info.st_mode & S_IROTH)) return failure(EACCES);
    } else {
        if (!device.incarnation.startsWith(identity + ':')) return failure(ENODEV);
        std::unique_ptr<udev, decltype(&udev_unref)> context(udev_new(), &udev_unref);
        if (!context) return failure(ENOMEM);
        std::unique_ptr<udev_device, decltype(&udev_device_unref)> raw(
            udev_device_new_from_syspath(context.get(), path.constData()), &udev_device_unref);
        if (!raw) return failure(EIO);
        const QString stamp = boundedText(udev_device_get_property_value(raw.get(), "USEC_INITIALIZED")).value;
        if (identity + ':' + stamp != device.incarnation) return failure(ENODEV);
    }
    return available(QString());
}
