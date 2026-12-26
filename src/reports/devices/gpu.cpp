#include "builders.h"
#include "reports/valueformat.h"
#include "collectors/devices/graphics/gpuproperties.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QLocale>
#include <cerrno>

namespace {
QStringList stringList(const QJsonObject &obj, const QString &key)
{
    QStringList out;
    for (const QJsonValue &v : obj.value(key).toArray()) {
        const QString s = v.toString();
        if (!s.isEmpty()) out.append(s);
    }
    return out;
}

// VkResult values are part of the Vulkan ABI. Reports also build without Vulkan headers.
constexpr int incompatibleDriver = -9;
QString vulkanResultText(int result)
{
    const char *name = nullptr;
    switch (result) {
    case 5: name = "VK_INCOMPLETE"; break;
    case -1: name = "VK_ERROR_OUT_OF_HOST_MEMORY"; break;
    case -2: name = "VK_ERROR_OUT_OF_DEVICE_MEMORY"; break;
    case -3: name = "VK_ERROR_INITIALIZATION_FAILED"; break;
    case -4: name = "VK_ERROR_DEVICE_LOST"; break;
    case -6: name = "VK_ERROR_LAYER_NOT_PRESENT"; break;
    case -7: name = "VK_ERROR_EXTENSION_NOT_PRESENT"; break;
    case -8: name = "VK_ERROR_FEATURE_NOT_PRESENT"; break;
    case incompatibleDriver: name = "VK_ERROR_INCOMPATIBLE_DRIVER"; break;
    case -10: name = "VK_ERROR_TOO_MANY_OBJECTS"; break;
    case -13: name = "VK_ERROR_UNKNOWN"; break;
    default: return QStringLiteral("VkResult %1").arg(result);
    }
    return QStringLiteral("%1 (%2)").arg(QLatin1String(name)).arg(result);
}

QString vulkanFailureText(const QString &status, int result)
{
    using DeviceReport::DeviceText;
    if (status == "not_built") return DeviceText::tr("Built without Vulkan headers");
    if (status == "no_library") return DeviceText::tr("Vulkan loader unavailable (libvulkan.so.1)");
    if (status == "unsupported") return DeviceText::tr("Vulkan loader version 1.1 or newer required");
    if (status == "missing_entry_points") return DeviceText::tr("Required Vulkan functions are unavailable");
    if (status == "no_devices") return DeviceText::tr("Vulkan reported no physical devices");
    if (status == "no_match") return DeviceText::tr("No Vulkan driver matched this PCI device");
    if (status == "extension_limit") return DeviceText::tr("Vulkan extension count exceeded the query limit");

    QString reason;
    if (status == "version_failed") reason = DeviceText::tr("Vulkan loader version query failed");
    else if (status == "devices_failed") reason = DeviceText::tr("Vulkan device enumeration failed");
    else if (status == "extensions_failed") reason = DeviceText::tr("Vulkan extension enumeration failed during PCI matching");
    else if (status == "init_failed")
        reason = result == incompatibleDriver ? DeviceText::tr("No compatible Vulkan driver available")
                                             : DeviceText::tr("Vulkan initialization failed");
    else return DeviceText::tr("Unavailable");
    return result ? DeviceText::tr("%1 — %2").arg(reason, vulkanResultText(result)) : reason;
}
} // namespace

namespace DeviceReport {

Document gpu(const DeviceProperties &snapshot)
{
    Document doc;
    doc.hint = DeviceText::tr("Capabilities are queried read-only in a short-lived helper process matched to this exact PCI GPU "
           "(Vulkan via VK_EXT_pci_bus_info and VA-API via its DRM render node). Reload properties to refresh.");
    const auto &data = snapshot.gpu;
    const auto &devicePath = snapshot.device.path;
    const QLocale locale;

    auto *adapter = doc.reportGroup(DeviceText::tr("Graphics adapter"));
    if (!data.applicable) {
        adapter->reportField(DeviceText::tr("Status"), DeviceText::tr("Unavailable"), devicePath);
        return doc;
    }

    const QString vkSource = data.sources.value(QStringLiteral("vulkan"), devicePath);
    const QString vaSource = data.sources.value(QStringLiteral("vaapi"), devicePath);

    if (data.helperState.state != ReadState::Available) {
        QString statusText = propertyReadValue(data.helperState);
        if (data.helperState.error == ETIMEDOUT) statusText = DeviceText::tr("GPU query timed out");
        else if (data.helperState.error == EAGAIN) statusText = DeviceText::tr("Previous GPU query is still exiting; reload properties");
        adapter->reportField(DeviceText::tr("Query status"), statusText, devicePath);
    }

    const QJsonObject vk = data.report.value(QStringLiteral("vulkan")).toObject();
    const QString vkStatus = vk.value(QStringLiteral("status")).toString();
    const bool vkOk = data.helperState.state == ReadState::Available && vkStatus == QLatin1String("ok");

    if (vkOk) {
        const QString devName = vk.value(QStringLiteral("device_name")).toString();
        const QString devType = formatVulkanDeviceType(vk.value(QStringLiteral("device_type")).toInt());
        adapter->reportField(DeviceText::tr("Device"),
              devName.isEmpty() ? devType : QStringLiteral("%1 · %2").arg(devName, devType),
              vkSource);

        const quint32 apiRaw = static_cast<quint32>(vk.value(QStringLiteral("api_version")).toInteger());
        QString apiText = formatVulkanApiVersion(apiRaw);
        const QString conf = vk.value(QStringLiteral("conformance")).toString();
        if (!conf.isEmpty()) apiText += DeviceText::tr(" · Conformance %1").arg(conf);
        adapter->reportField(DeviceText::tr("Vulkan API"), apiText, vkSource).versionToken = conf;

        const QString drvName = vk.value(QStringLiteral("driver_name")).toString();
        const QString drvInfo = vk.value(QStringLiteral("driver_info")).toString();
        QString drvText;
        if (!drvName.isEmpty() && !drvInfo.isEmpty()) {
            drvText = drvInfo.startsWith(drvName, Qt::CaseInsensitive)
                ? drvInfo : QStringLiteral("%1 · %2").arg(drvName, drvInfo);
        } else if (!drvName.isEmpty()) {
            drvText = drvName;
        } else if (!drvInfo.isEmpty()) {
            drvText = drvInfo;
        }
        if (!drvText.isEmpty()) adapter->reportField(DeviceText::tr("Driver"), drvText, vkSource);
    } else if (data.helperState.state == ReadState::Available) {
        adapter->reportField(DeviceText::tr("Vulkan"),
                             vulkanFailureText(vkStatus, vk.value(QStringLiteral("result")).toInt()), vkSource);
    }

    if (!data.drmNodes.isEmpty()) {
        QStringList nodes;
        for (const GpuDrmNode &node : data.drmNodes) nodes.append(node.devNode);
        adapter->reportField(DeviceText::tr("DRM nodes"), nodes.join(QStringLiteral(", ")),
              data.sources.value(QStringLiteral("drm"), devicePath));
    }

    if (vkOk) {
        // --- Memory and queues ---
        const quint64 devLocal = static_cast<quint64>(vk.value(QStringLiteral("mem_device_local")).toInteger());
        const quint64 devHostVis = static_cast<quint64>(vk.value(QStringLiteral("mem_device_host_visible")).toInteger());
        const quint64 hostOnly = static_cast<quint64>(vk.value(QStringLiteral("mem_host_only")).toInteger());
        const int devType = vk.value(QStringLiteral("device_type")).toInt();
        const QStringList queues = stringList(vk, QStringLiteral("queues"));

        if (devLocal > 0 || hostOnly > 0 || !queues.isEmpty()) {
            auto *memGroup = doc.reportGroup(DeviceText::tr("Memory and queues"));
            if (devLocal > 0 || hostOnly > 0) {
                QStringList memParts;
                if (devLocal > 0) {
                    const bool unified = (devType == 1) || (hostOnly == 0 && devHostVis == devLocal);
                    if (unified) {
                        memParts.append(DeviceText::tr("%1 shared device-local (unified memory)").arg(formatMemorySize(devLocal)));
                    } else if (devHostVis > 0) {
                        if (devHostVis >= devLocal / 2)
                            memParts.append(DeviceText::tr("%1 VRAM (Resizable BAR)").arg(formatMemorySize(devLocal)));
                        else
                            memParts.append(DeviceText::tr("%1 VRAM (%2 host-visible BAR)")
                                                .arg(formatMemorySize(devLocal), formatMemorySize(devHostVis)));
                    } else {
                        memParts.append(DeviceText::tr("%1 VRAM").arg(formatMemorySize(devLocal)));
                    }
                }
                if (hostOnly > 0)
                    memParts.append(DeviceText::tr("%1 host memory").arg(formatMemorySize(hostOnly)));
                memGroup->reportField(DeviceText::tr("Device memory"), memParts.join(QStringLiteral(" · ")), vkSource);
            }
            if (!queues.isEmpty())
                memGroup->reportField(DeviceText::tr("Hardware queues"), queues.join(QStringLiteral(" · ")), vkSource);
        }

        // --- Hardware capabilities ---
        const QStringList rendering = stringList(vk, QStringLiteral("rendering"));
        const QStringList compression = stringList(vk, QStringLiteral("compression"));
        const QStringList precisions = stringList(vk, QStringLiteral("precisions"));
        const quint64 sgSize = static_cast<quint64>(vk.value(QStringLiteral("subgroup_size")).toInteger());
        const quint64 sgMin = static_cast<quint64>(vk.value(QStringLiteral("subgroup_min")).toInteger());
        const quint64 sgMax = static_cast<quint64>(vk.value(QStringLiteral("subgroup_max")).toInteger());
        const bool hasCoop = vk.value(QStringLiteral("coop_matrix")).toBool();
        const QStringList coopTypes = stringList(vk, QStringLiteral("coop_matrix_types"));
        const QStringList vkVidDec = stringList(vk, QStringLiteral("vk_video_decode"));
        const QStringList vkVidEnc = stringList(vk, QStringLiteral("vk_video_encode"));

        if (!rendering.isEmpty() || !compression.isEmpty() || !precisions.isEmpty()
            || sgSize > 0 || hasCoop || !vkVidDec.isEmpty() || !vkVidEnc.isEmpty()) {
            auto *capGroup = doc.reportGroup(DeviceText::tr("Hardware capabilities"));
            if (!rendering.isEmpty())
                capGroup->reportField(DeviceText::tr("Rendering"), rendering.join(QStringLiteral(" · ")), vkSource);
            if (!compression.isEmpty())
                capGroup->reportField(DeviceText::tr("Compression"), compression.join(QStringLiteral(" · ")), vkSource);

            QStringList computeParts;
            if (sgMin > 0 && sgMax > sgMin)
                computeParts.append(DeviceText::tr("Subgroup %1–%2").arg(sgMin).arg(sgMax));
            else if (sgSize > 0)
                computeParts.append(DeviceText::tr("Subgroup %1").arg(sgSize));
            if (!precisions.isEmpty())
                computeParts.append(precisions.join(QStringLiteral(", ")));
            if (hasCoop) {
                computeParts.append(coopTypes.isEmpty()
                                        ? DeviceText::tr("Cooperative Matrix")
                                        : DeviceText::tr("Cooperative Matrix (%1)").arg(coopTypes.join(QStringLiteral(", "))));
            }
            if (!computeParts.isEmpty())
                capGroup->reportField(DeviceText::tr("Compute & AI"), computeParts.join(QStringLiteral(" · ")), vkSource);

            if (!vkVidDec.isEmpty() || !vkVidEnc.isEmpty()) {
                QStringList vidParts;
                if (!vkVidDec.isEmpty()) vidParts.append(DeviceText::tr("Decode: %1").arg(vkVidDec.join(QStringLiteral(", "))));
                if (!vkVidEnc.isEmpty()) vidParts.append(DeviceText::tr("Encode: %1").arg(vkVidEnc.join(QStringLiteral(", "))));
                capGroup->reportField(DeviceText::tr("Vulkan Video"), vidParts.join(QStringLiteral(" · ")), vkSource);
            }
        }
    }

    // --- Video acceleration (VA-API) ---
    const QJsonObject va = data.report.value(QStringLiteral("vaapi")).toObject();
    const QString vaStatus = va.value(QStringLiteral("status")).toString();
    if (data.helperState.state == ReadState::Available && !vaStatus.isEmpty()
        && vaStatus != QLatin1String("unavailable")) {
        auto *vaGroup = doc.reportGroup(DeviceText::tr("Video acceleration (VA-API)"));
        if (vaStatus == QLatin1String("ok")) {
            const QString vaVer = va.value(QStringLiteral("version")).toString();
            const QString vaVendor = va.value(QStringLiteral("vendor")).toString();
            QStringList drvParts;
            if (!vaVer.isEmpty()) drvParts.append(QStringLiteral("VA-API %1").arg(vaVer));
            if (!vaVendor.isEmpty()) drvParts.append(vaVendor);
            if (!drvParts.isEmpty())
                vaGroup->reportField(DeviceText::tr("Driver"), drvParts.join(QStringLiteral(" · ")), vaSource);

            const QStringList dec = stringList(va, QStringLiteral("decode"));
            const QStringList enc = stringList(va, QStringLiteral("encode"));
            if (!dec.isEmpty())
                vaGroup->reportField(DeviceText::tr("Decode"), dec.join(QStringLiteral(" · ")), vaSource);
            if (!enc.isEmpty())
                vaGroup->reportField(DeviceText::tr("Encode"), enc.join(QStringLiteral(" · ")), vaSource);

            QStringList procParts;
            if (va.value(QStringLiteral("vpp")).toBool())
                procParts.append(DeviceText::tr("Video Post-Processing (VPP)"));
            if (va.value(QStringLiteral("protected")).toBool())
                procParts.append(DeviceText::tr("Protected Content"));
            if (!procParts.isEmpty())
                vaGroup->reportField(DeviceText::tr("Features"), procParts.join(QStringLiteral(" · ")), vaSource);
            if (dec.isEmpty() && enc.isEmpty() && procParts.isEmpty())
                vaGroup->reportField(DeviceText::tr("Profiles"), DeviceText::tr("No codec profiles advertised"), vaSource);
        } else {
            QString reason = DeviceText::tr("Unavailable");
            if (vaStatus == QLatin1String("no_library")) reason = DeviceText::tr("libva / libva-drm not installed");
            else if (vaStatus == QLatin1String("permission_denied")) reason = DeviceText::tr("Permission denied opening DRM render node");
            else if (vaStatus == QLatin1String("init_failed")) reason = DeviceText::tr("No VA-API driver initialized for this GPU");
            vaGroup->reportField(DeviceText::tr("Status"), reason, vaSource);
        }
    }

    // --- Vulkan Limits ---
    if (vkOk) {
        auto *limGroup = doc.reportGroup(DeviceText::tr("Limits"));
        const quint64 img2d = static_cast<quint64>(vk.value(QStringLiteral("max_image_2d")).toInteger());
        const quint64 img3d = static_cast<quint64>(vk.value(QStringLiteral("max_image_3d")).toInteger());
        const quint64 fbW = static_cast<quint64>(vk.value(QStringLiteral("max_fb_width")).toInteger());
        const quint64 fbH = static_cast<quint64>(vk.value(QStringLiteral("max_fb_height")).toInteger());
        const quint32 msaaMask = static_cast<quint32>(vk.value(QStringLiteral("msaa_mask")).toInteger());

        QStringList imgParts;
        if (img2d > 0) imgParts.append(DeviceText::tr("%1² (2D)").arg(locale.toString(img2d)));
        if (img3d > 0) imgParts.append(DeviceText::tr("%1³ (3D)").arg(locale.toString(img3d)));
        if (fbW > 0 && fbH > 0) {
            imgParts.append(fbW == fbH
                                ? DeviceText::tr("%1² (framebuffer)").arg(locale.toString(fbW))
                                : DeviceText::tr("%1 × %2 (framebuffer)").arg(locale.toString(fbW), locale.toString(fbH)));
        }
        const QString msaa = formatVulkanMsaa(msaaMask);
        if (!msaa.isEmpty()) imgParts.append(msaa);
        if (!imgParts.isEmpty())
            limGroup->reportField(DeviceText::tr("Images & MSAA"), imgParts.join(QStringLiteral(" · ")), vkSource);

        const quint64 wgInv = static_cast<quint64>(vk.value(QStringLiteral("max_wg_invocations")).toInteger());
        const quint64 wgX = static_cast<quint64>(vk.value(QStringLiteral("max_wg_x")).toInteger());
        const quint64 wgY = static_cast<quint64>(vk.value(QStringLiteral("max_wg_y")).toInteger());
        const quint64 wgZ = static_cast<quint64>(vk.value(QStringLiteral("max_wg_z")).toInteger());
        const quint64 sharedMem = static_cast<quint64>(vk.value(QStringLiteral("max_shared_mem")).toInteger());
        QStringList wgParts;
        if (wgInv > 0) {
            QString s = DeviceText::tr("%1 invocations").arg(locale.toString(wgInv));
            if (wgX > 0 && wgY > 0 && wgZ > 0) {
                s += DeviceText::tr(" (%1 × %2 × %3)").arg(locale.toString(wgX), locale.toString(wgY), locale.toString(wgZ));
            }
            wgParts.append(s);
        }
        if (sharedMem > 0) wgParts.append(DeviceText::tr("%1 shared memory").arg(formatMemorySize(sharedMem)));
        if (!wgParts.isEmpty())
            limGroup->reportField(DeviceText::tr("Compute workgroups"), wgParts.join(QStringLiteral(" · ")), vkSource);

        const quint64 maxBuf = static_cast<quint64>(vk.value(QStringLiteral("max_storage_buf")).toInteger());
        const quint64 maxAlloc = static_cast<quint64>(vk.value(QStringLiteral("max_mem_alloc")).toInteger());
        QStringList bufParts;
        if (maxBuf > 0) bufParts.append(DeviceText::tr("%1 storage buffer").arg(formatMemorySize(maxBuf)));
        if (maxAlloc > 0) bufParts.append(DeviceText::tr("%1 single allocation").arg(formatMemorySize(maxAlloc)));
        if (!bufParts.isEmpty())
            limGroup->reportField(DeviceText::tr("Max buffer / alloc"), bufParts.join(QStringLiteral(" · ")), vkSource);
    }
    return doc;
}
}
