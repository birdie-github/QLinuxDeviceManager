#include "gpupage.h"
#include "gpuproperties.h"
#include "propertypage.h"
#include "propertyreport.h"
#include "propertytext.h"

#include <QApplication>
#include <QClipboard>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocale>
#include <QPushButton>
#include <QVBoxLayout>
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
} // namespace

GpuPage::GpuPage(QWidget *parent) : QWidget(parent)
{
    const auto widgets = setupPropertyPage(this,
        tr("ℹ️ GPU hardware capabilities snapshot (Vulkan & VA-API)"),
        tr("Capabilities are queried read-only in a short-lived helper process matched to this exact PCI GPU "
           "(Vulkan via VK_EXT_pci_bus_info and VA-API via its DRM render node). Reload properties to refresh."),
        tr("Copy GPU properties"));
    groups_ = widgets.groups;
    connect(widgets.copyButton, &QPushButton::clicked, this, [this] {
        QApplication::clipboard()->setText(copyText_);
    });
}

void GpuPage::clear()
{
    while (QLayoutItem *item = groups_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    copyText_.clear();
}

void GpuPage::setSnapshot(const GpuProperties &data, const QString &devicePath)
{
    clear();
    QStringList copy;
    PropertyReport fieldsReport(groups_, copy);
    const auto group = [&](const QString &title) { return fieldsReport.group(title); };
    const auto field = [&](QGridLayout *form, const QString &caption, const QString &text,
                           const QString &source = QString()) {
        fieldsReport.field(form, caption, text, source);
    };
    const QLocale locale;

    auto *adapter = group(tr("Graphics adapter"));
    if (!data.applicable) {
        field(adapter, tr("Status"), tr("Unavailable"), devicePath);
        fieldsReport.alignCaptions();
        groups_->addStretch();
        copyText_ = copy.join(QLatin1Char('\n'));
        return;
    }

    const QString vkSource = data.sources.value(QStringLiteral("vulkan"), devicePath);
    const QString vaSource = data.sources.value(QStringLiteral("vaapi"), devicePath);

    if (data.helperState.state != ReadState::Available) {
        QString statusText = propertyReadValue(data.helperState);
        if (data.helperState.error == ETIMEDOUT) statusText = tr("GPU query timed out");
        else if (data.helperState.error == EAGAIN) statusText = tr("Previous GPU query is still exiting; reload properties");
        field(adapter, tr("Query status"), statusText, devicePath);
    }

    const QJsonObject vk = data.report.value(QStringLiteral("vulkan")).toObject();
    const QString vkStatus = vk.value(QStringLiteral("status")).toString();
    const bool vkOk = data.helperState.state == ReadState::Available && vkStatus == QLatin1String("ok");

    if (vkOk) {
        const QString devName = vk.value(QStringLiteral("device_name")).toString();
        const QString devType = formatVulkanDeviceType(vk.value(QStringLiteral("device_type")).toInt());
        field(adapter, tr("Device"),
              devName.isEmpty() ? devType : QStringLiteral("%1 · %2").arg(devName, devType),
              vkSource);

        const quint32 apiRaw = static_cast<quint32>(vk.value(QStringLiteral("api_version")).toInteger());
        QString apiText = formatVulkanApiVersion(apiRaw);
        const QString conf = vk.value(QStringLiteral("conformance")).toString();
        if (!conf.isEmpty()) apiText += tr(" · Conformance %1").arg(conf);
        field(adapter, tr("Vulkan API"), apiText, vkSource);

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
        if (!drvText.isEmpty()) field(adapter, tr("Driver"), drvText, vkSource);
    } else if (data.helperState.state == ReadState::Available) {
        QString reason = tr("Unavailable");
        if (vkStatus == QLatin1String("no_library")) reason = tr("Vulkan loader (libvulkan.so.1) not installed");
        else if (vkStatus == QLatin1String("no_match")) reason = tr("No Vulkan driver matched this PCI device");
        else if (vkStatus == QLatin1String("init_failed")) reason = tr("Vulkan initialization failed");
        else if (vkStatus == QLatin1String("not_built")) reason = tr("Built without Vulkan headers");
        field(adapter, tr("Vulkan"), reason, vkSource);
    }

    if (!data.drmNodes.isEmpty()) {
        QStringList nodes;
        for (const GpuDrmNode &node : data.drmNodes) nodes.append(node.devNode);
        field(adapter, tr("DRM nodes"), nodes.join(QStringLiteral(", ")),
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
            auto *memGroup = group(tr("Memory and queues"));
            if (devLocal > 0 || hostOnly > 0) {
                QStringList memParts;
                if (devLocal > 0) {
                    const bool unified = (devType == 1) || (hostOnly == 0 && devHostVis == devLocal);
                    if (unified) {
                        memParts.append(tr("%1 shared device-local (unified memory)").arg(formatGpuBytes(devLocal)));
                    } else if (devHostVis > 0) {
                        if (devHostVis >= devLocal / 2)
                            memParts.append(tr("%1 VRAM (Resizable BAR)").arg(formatGpuBytes(devLocal)));
                        else
                            memParts.append(tr("%1 VRAM (%2 host-visible BAR)")
                                                .arg(formatGpuBytes(devLocal), formatGpuBytes(devHostVis)));
                    } else {
                        memParts.append(tr("%1 VRAM").arg(formatGpuBytes(devLocal)));
                    }
                }
                if (hostOnly > 0)
                    memParts.append(tr("%1 host memory").arg(formatGpuBytes(hostOnly)));
                field(memGroup, tr("Device memory"), memParts.join(QStringLiteral(" · ")), vkSource);
            }
            if (!queues.isEmpty())
                field(memGroup, tr("Hardware queues"), queues.join(QStringLiteral(" · ")), vkSource);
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
            auto *capGroup = group(tr("Hardware capabilities"));
            if (!rendering.isEmpty())
                field(capGroup, tr("Rendering"), rendering.join(QStringLiteral(" · ")), vkSource);
            if (!compression.isEmpty())
                field(capGroup, tr("Compression"), compression.join(QStringLiteral(" · ")), vkSource);

            QStringList computeParts;
            if (sgMin > 0 && sgMax > sgMin)
                computeParts.append(tr("Subgroup %1–%2").arg(sgMin).arg(sgMax));
            else if (sgSize > 0)
                computeParts.append(tr("Subgroup %1").arg(sgSize));
            if (!precisions.isEmpty())
                computeParts.append(precisions.join(QStringLiteral(", ")));
            if (hasCoop) {
                computeParts.append(coopTypes.isEmpty()
                                        ? tr("Cooperative Matrix")
                                        : tr("Cooperative Matrix (%1)").arg(coopTypes.join(QStringLiteral(", "))));
            }
            if (!computeParts.isEmpty())
                field(capGroup, tr("Compute & AI"), computeParts.join(QStringLiteral(" · ")), vkSource);

            if (!vkVidDec.isEmpty() || !vkVidEnc.isEmpty()) {
                QStringList vidParts;
                if (!vkVidDec.isEmpty()) vidParts.append(tr("Decode: %1").arg(vkVidDec.join(QStringLiteral(", "))));
                if (!vkVidEnc.isEmpty()) vidParts.append(tr("Encode: %1").arg(vkVidEnc.join(QStringLiteral(", "))));
                field(capGroup, tr("Vulkan Video"), vidParts.join(QStringLiteral(" · ")), vkSource);
            }
        }
    }

    // --- Video acceleration (VA-API) ---
    const QJsonObject va = data.report.value(QStringLiteral("vaapi")).toObject();
    const QString vaStatus = va.value(QStringLiteral("status")).toString();
    if (data.helperState.state == ReadState::Available && !vaStatus.isEmpty()
        && vaStatus != QLatin1String("unavailable")) {
        auto *vaGroup = group(tr("Video acceleration (VA-API)"));
        if (vaStatus == QLatin1String("ok")) {
            const QString vaVer = va.value(QStringLiteral("version")).toString();
            const QString vaVendor = va.value(QStringLiteral("vendor")).toString();
            QStringList drvParts;
            if (!vaVer.isEmpty()) drvParts.append(QStringLiteral("VA-API %1").arg(vaVer));
            if (!vaVendor.isEmpty()) drvParts.append(vaVendor);
            if (!drvParts.isEmpty())
                field(vaGroup, tr("Driver"), drvParts.join(QStringLiteral(" · ")), vaSource);

            const QStringList dec = stringList(va, QStringLiteral("decode"));
            const QStringList enc = stringList(va, QStringLiteral("encode"));
            if (!dec.isEmpty())
                field(vaGroup, tr("Decode"), dec.join(QStringLiteral(" · ")), vaSource);
            if (!enc.isEmpty())
                field(vaGroup, tr("Encode"), enc.join(QStringLiteral(" · ")), vaSource);

            QStringList procParts;
            if (va.value(QStringLiteral("vpp")).toBool())
                procParts.append(tr("Video Post-Processing (VPP)"));
            if (va.value(QStringLiteral("protected")).toBool())
                procParts.append(tr("Protected Content"));
            if (!procParts.isEmpty())
                field(vaGroup, tr("Features"), procParts.join(QStringLiteral(" · ")), vaSource);
            if (dec.isEmpty() && enc.isEmpty() && procParts.isEmpty())
                field(vaGroup, tr("Profiles"), tr("No codec profiles advertised"), vaSource);
        } else {
            QString reason = tr("Unavailable");
            if (vaStatus == QLatin1String("no_library")) reason = tr("libva / libva-drm not installed");
            else if (vaStatus == QLatin1String("permission_denied")) reason = tr("Permission denied opening DRM render node");
            else if (vaStatus == QLatin1String("init_failed")) reason = tr("No VA-API driver initialized for this GPU");
            field(vaGroup, tr("Status"), reason, vaSource);
        }
    }

    // --- Vulkan Limits ---
    if (vkOk) {
        auto *limGroup = group(tr("Limits"));
        const quint64 img2d = static_cast<quint64>(vk.value(QStringLiteral("max_image_2d")).toInteger());
        const quint64 img3d = static_cast<quint64>(vk.value(QStringLiteral("max_image_3d")).toInteger());
        const quint64 fbW = static_cast<quint64>(vk.value(QStringLiteral("max_fb_width")).toInteger());
        const quint64 fbH = static_cast<quint64>(vk.value(QStringLiteral("max_fb_height")).toInteger());
        const quint32 msaaMask = static_cast<quint32>(vk.value(QStringLiteral("msaa_mask")).toInteger());

        QStringList imgParts;
        if (img2d > 0) imgParts.append(tr("%1² (2D)").arg(locale.toString(img2d)));
        if (img3d > 0) imgParts.append(tr("%1³ (3D)").arg(locale.toString(img3d)));
        if (fbW > 0 && fbH > 0) {
            imgParts.append(fbW == fbH
                                ? tr("%1² (framebuffer)").arg(locale.toString(fbW))
                                : tr("%1 × %2 (framebuffer)").arg(locale.toString(fbW), locale.toString(fbH)));
        }
        const QString msaa = formatVulkanMsaa(msaaMask);
        if (!msaa.isEmpty()) imgParts.append(msaa);
        if (!imgParts.isEmpty())
            field(limGroup, tr("Images & MSAA"), imgParts.join(QStringLiteral(" · ")), vkSource);

        const quint64 wgInv = static_cast<quint64>(vk.value(QStringLiteral("max_wg_invocations")).toInteger());
        const quint64 wgX = static_cast<quint64>(vk.value(QStringLiteral("max_wg_x")).toInteger());
        const quint64 wgY = static_cast<quint64>(vk.value(QStringLiteral("max_wg_y")).toInteger());
        const quint64 wgZ = static_cast<quint64>(vk.value(QStringLiteral("max_wg_z")).toInteger());
        const quint64 sharedMem = static_cast<quint64>(vk.value(QStringLiteral("max_shared_mem")).toInteger());
        QStringList wgParts;
        if (wgInv > 0) {
            QString s = tr("%1 invocations").arg(locale.toString(wgInv));
            if (wgX > 0 && wgY > 0 && wgZ > 0) {
                s += tr(" (%1 × %2 × %3)").arg(locale.toString(wgX), locale.toString(wgY), locale.toString(wgZ));
            }
            wgParts.append(s);
        }
        if (sharedMem > 0) wgParts.append(tr("%1 shared memory").arg(formatGpuBytes(sharedMem)));
        if (!wgParts.isEmpty())
            field(limGroup, tr("Compute workgroups"), wgParts.join(QStringLiteral(" · ")), vkSource);

        const quint64 maxBuf = static_cast<quint64>(vk.value(QStringLiteral("max_storage_buf")).toInteger());
        const quint64 maxAlloc = static_cast<quint64>(vk.value(QStringLiteral("max_mem_alloc")).toInteger());
        QStringList bufParts;
        if (maxBuf > 0) bufParts.append(tr("%1 storage buffer").arg(formatGpuBytes(maxBuf)));
        if (maxAlloc > 0) bufParts.append(tr("%1 single allocation").arg(formatGpuBytes(maxAlloc)));
        if (!bufParts.isEmpty())
            field(limGroup, tr("Max buffer / alloc"), bufParts.join(QStringLiteral(" · ")), vkSource);
    }

    fieldsReport.alignCaptions();
    groups_->addStretch();
    copyText_ = copy.join(QLatin1Char('\n'));
}
