#include "builders.h"
#include "reports/valueformat.h"
#include "collectors/devices/display/desktopproperties.h"
#include "collectors/devices/display/monitorproperties.h"

#include <QLocale>
#include <cerrno>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace {
QString formatLuminance(double cdm2)
{
    const QLocale locale;
    if (cdm2 >= 10.0) return locale.toString(std::llround(cdm2));
    if (cdm2 >= 1.0) return locale.toString(cdm2, 'f', 1);
    return locale.toString(cdm2, 'f', 2);
}

QString formatSpeakerLayout(const QStringList &speakers)
{
    if (speakers.isEmpty()) return {};
    int mainChannels = 0;
    int lfeChannels = 0;
    for (const QString &code : speakers) {
        if (code == QLatin1String("LFE") || code == QLatin1String("LFE2")) ++lfeChannels;
        else if (code.contains('/')) mainChannels += 2;
        else ++mainChannels;
    }
    const QString list = speakers.join(QStringLiteral(", "));
    if (mainChannels > 0)
        return QStringLiteral("%1.%2 (%3)").arg(mainChannels).arg(lfeChannels).arg(list);
    return list;
}

QString formatColorimetry(const QString &raw)
{
    const QStringList tokens = raw.split('\n', Qt::SkipEmptyParts);
    QStringList bt2020Variants;
    QStringList other;
    for (const QString &token : tokens) {
        if (token == QLatin1String("BT.2020 RGB")) bt2020Variants.append(QStringLiteral("RGB"));
        else if (token == QLatin1String("BT.2020 YCbCr")) bt2020Variants.append(QStringLiteral("YCbCr"));
        else if (token == QLatin1String("BT.2020 cYCbCr")) bt2020Variants.append(QStringLiteral("cYCbCr"));
        else other.append(token);
    }
    QStringList parts;
    if (!bt2020Variants.isEmpty())
        parts.append(QStringLiteral("BT.2020 (%1)").arg(bt2020Variants.join(QStringLiteral(", "))));
    parts.append(other);
    return parts.join(QStringLiteral(" · "));
}
} // namespace

namespace DeviceReport {

Document display(const DeviceProperties &snapshot)
{
    Document doc;
    doc.hint = DeviceText::tr("Monitor information is reported by this connector’s cached EDID and kernel mode list; "
        "it does not guarantee capabilities. Active settings are shown separately when available. Resolution and refresh rate describe the configured physical mode. "
        "Desktop color depth is not the panel or link depth. Scale excludes Qt application scaling. "
        "Wayland scale derived from logical size may include rounding; integer scale is a fallback. "
        "Reload properties to refresh. Unmatched or ambiguous connector names remain unavailable.");
    const auto &data = snapshot.display;
    const auto &monitor = snapshot.monitor;
    const auto &devicePath = snapshot.device.path;
    const QLocale locale;

    if (monitor.applicable) {
        const auto hardwareValue = [&](const QString &key) { return propertyReadValue(monitor.values.value(key)); };
        const auto hardwareField = [&](Section *form, const QString &caption, const QString &key) {
            form->field(caption, hardwareValue(key), monitor.sources.value(key));
        };
        auto *identity = doc.reportGroup(DeviceText::tr("Panel"));
        QString descriptorStatus;
        if (monitor.descriptor.state == ReadState::Available) {
            descriptorStatus = monitor.values.contains("warnings") ? DeviceText::tr("Decoded with conformance warnings") : DeviceText::tr("Decoded by libdisplay-info");
        } else if (monitor.descriptor.state == ReadState::Unsupported && monitor.descriptor.value.isEmpty()) {
            descriptorStatus = DeviceText::tr("EDID decoding unavailable: build with libdisplay-info support");
        } else if (monitor.descriptor.state == ReadState::Unsupported) {
            descriptorStatus = DeviceText::tr("Unsupported EDID version: %1").arg(monitor.descriptor.value);
        } else if (monitor.descriptor.state == ReadState::Error && monitor.descriptor.error == EPROTO) {
            descriptorStatus = DeviceText::tr("Malformed EDID (invalid header, length, checksum or parser rejection)");
        } else if (monitor.descriptor.state == ReadState::Error && monitor.descriptor.error == EAGAIN) {
            descriptorStatus = DeviceText::tr("Monitor report changed during collection; reload properties");
        } else descriptorStatus = propertyReadValue(monitor.descriptor);
        const Attribute edidVersion = monitor.values.value("version");
        if (edidVersion.state == ReadState::Available && monitor.descriptor.state != ReadState::Unsupported)
            descriptorStatus += DeviceText::tr(" (EDID %1)").arg(edidVersion.value);
        identity->reportField(DeviceText::tr("Descriptor"), descriptorStatus,
              combineSources({monitor.sources.value("descriptor"), monitor.sources.value("version")}));

        const auto addConnectorState = [&](Section *target) {
            QStringList connectorParts;
            QStringList connectorSources;
            const Attribute dpmsState = monitor.values.value("dpms");
            if (dpmsState.state == ReadState::Available) {
                connectorParts.append(DeviceText::tr("DPMS %1").arg(dpmsState.value));
                connectorSources.append(monitor.sources.value("dpms"));
            }
            if (monitor.backlight.present && monitor.backlight.maxBrightness > 0) {
                const double pct = 100.0 * static_cast<double>(monitor.backlight.brightness)
                    / static_cast<double>(monitor.backlight.maxBrightness);
                QString blText = DeviceText::tr("Backlight %1% (%2 / %3")
                    .arg(locale.toString(std::llround(pct)),
                         locale.toString(monitor.backlight.brightness),
                         locale.toString(monitor.backlight.maxBrightness));
                if (!monitor.backlight.type.isEmpty())
                    blText += QStringLiteral(", ") + monitor.backlight.type;
                blText += ')';
                connectorParts.append(blText);
                connectorSources.append(monitor.backlight.source);
            }
            if (!connectorParts.isEmpty()) {
                target->reportField(DeviceText::tr("Connector state"), connectorParts.join(QStringLiteral(" · ")),
                      combineSources(connectorSources));
            }
        };

        if (monitor.descriptor.state == ReadState::Available) {
            const Attribute make = monitor.values.value("manufacturer");
            const Attribute makeCode = monitor.values.value("manufacturer_code");
            QString makeText = propertyReadValue(make);
            if (make.state == ReadState::Available && makeCode.state == ReadState::Available
                && make.value.compare(makeCode.value, Qt::CaseInsensitive) != 0)
                makeText = DeviceText::tr("%1 (%2)").arg(make.value, makeCode.value);
            else if (make.state != ReadState::Available && makeCode.state == ReadState::Available)
                makeText = makeCode.value;
            identity->reportField(DeviceText::tr("Manufacturer"), makeText,
                  combineSources({monitor.sources.value("manufacturer"), monitor.sources.value("manufacturer_code")}));

            const Attribute model = monitor.values.value("model");
            const Attribute product = monitor.values.value("product");
            QString modelText = propertyReadValue(model);
            if (model.state == ReadState::Available && product.state == ReadState::Available
                && !model.value.contains(product.value, Qt::CaseInsensitive))
                modelText = DeviceText::tr("%1 (%2)").arg(model.value, product.value);
            else if (model.state != ReadState::Available && product.state == ReadState::Available)
                modelText = product.value;
            identity->reportField(DeviceText::tr("Model"), modelText,
                  combineSources({monitor.sources.value("model"), monitor.sources.value("product")}));

            hardwareField(identity, DeviceText::tr("Serial number"), "serial");

            const Attribute manufactured = monitor.values.value("manufacture_date");
            if (manufactured.state == ReadState::Available) {
                const QStringList parts = manufactured.value.split(' ', Qt::SkipEmptyParts);
                QString dateText;
                if (parts.size() == 2 && parts[0] == QLatin1String("model"))
                    dateText = DeviceText::tr("Model year %1").arg(parts[1]);
                else if (parts.size() == 2)
                    dateText = DeviceText::tr("%1 (Week %2)").arg(parts[0], parts[1]);
                else if (parts.size() == 1)
                    dateText = parts[0];
                if (!dateText.isEmpty())
                    identity->reportField(DeviceText::tr("Manufactured"), dateText, monitor.sources.value("manufacture_date"));
            }

            const Attribute size = monitor.values.value("size");
            QString sizeText = propertyReadValue(size);
            QString sizeSource = monitor.sources.value("size");
            if (const auto geometry = monitorGeometry(monitor)) {
                QStringList extras {DeviceText::tr("%1″").arg(locale.toString(geometry->diagonalInches, 'f', 1))};
                if (geometry->pixelsPerInch) {
                    extras.append(DeviceText::tr("%1 PPI").arg(locale.toString(*geometry->pixelsPerInch)));
                    sizeSource = combineSources({sizeSource,
                        DeviceText::tr("Diagonal and PPI derived from EDID image dimensions and highest kernel-reported resolution")});
                }
                sizeText = DeviceText::tr("%1 × %2 cm (%3)").arg(QString::number(geometry->widthCm), QString::number(geometry->heightCm),
                                                     extras.join(QStringLiteral(", ")));
            }
            identity->reportField(DeviceText::tr("Display size"), sizeText, sizeSource);
            if (monitor.values.contains("warnings")) hardwareField(identity, DeviceText::tr("Conformance warnings"), "warnings");

            auto *capabilities = doc.reportGroup(DeviceText::tr("Input and capabilities"));
            const Attribute digital = monitor.values.value("digital");
            const Attribute iface = monitor.values.value("interface");
            const Attribute depth = monitor.values.value("depth");
            QString signalText = propertyReadValue(digital);
            if (digital.state == ReadState::Available) {
                QStringList signalParts {digital.value == QLatin1String("1") ? DeviceText::tr("Digital") : DeviceText::tr("Analog")};
                if (digital.value == QLatin1String("1")) {
                    if (iface.state == ReadState::Available && !iface.value.isEmpty())
                        signalParts.append(iface.value);
                    if (depth.state == ReadState::Available && !depth.value.isEmpty())
                        signalParts.append(DeviceText::tr("%1 bpc").arg(depth.value));
                }
                signalText = signalParts.join(QStringLiteral(" · "));
            }
            capabilities->reportField(DeviceText::tr("Signal"), signalText,
                  combineSources({monitor.sources.value("digital"), monitor.sources.value("interface"),
                                  monitor.sources.value("depth")}));

            const Attribute encodings = monitor.values.value("color_encodings");
            if (encodings.state == ReadState::Available) {
                capabilities->reportField(DeviceText::tr("Color encodings"),
                      encodings.value.split('\n', Qt::SkipEmptyParts).join(QStringLiteral(", ")),
                      monitor.sources.value("color_encodings"));
            }

            QStringList syncParts;
            const Attribute vert = monitor.values.value("range_vert");
            if (vert.state == ReadState::Available) {
                const QStringList v = vert.value.split(' ', Qt::SkipEmptyParts);
                if (v.size() == 2) syncParts.append(DeviceText::tr("%1–%2 Hz vertical").arg(v[0], v[1]));
            }
            const Attribute horiz = monitor.values.value("range_horiz");
            if (horiz.state == ReadState::Available) {
                const QStringList h = horiz.value.split(' ', Qt::SkipEmptyParts);
                if (h.size() == 2) syncParts.append(DeviceText::tr("%1–%2 kHz horizontal").arg(h[0], h[1]));
            }
            const Attribute maxClock = monitor.values.value("max_pixel_clock");
            if (maxClock.state == ReadState::Available) {
                bool ok = false;
                const double mhz = maxClock.value.toDouble(&ok);
                if (ok && mhz > 0) {
                    const QString formattedClock = std::floor(mhz) == mhz
                        ? locale.toString(std::llround(mhz))
                        : locale.toString(mhz, 'f', 2);
                    syncParts.append(DeviceText::tr("%1 MHz max pixel clock").arg(formattedClock));
                }
            }
            if (!syncParts.isEmpty()) {
                capabilities->reportField(DeviceText::tr("Sync and clock"), syncParts.join(QStringLiteral(" · ")),
                      combineSources({monitor.sources.value("range_vert"), monitor.sources.value("range_horiz"),
                                      monitor.sources.value("max_pixel_clock")}));
            }

            QStringList featureParts;
            const Attribute dpmsCaps = monitor.values.value("dpms_caps");
            if (dpmsCaps.state == ReadState::Available) {
                const QStringList modes = dpmsCaps.value.split('\n', Qt::SkipEmptyParts);
                if (!modes.isEmpty())
                    featureParts.append(DeviceText::tr("DPMS %1").arg(modes.join(QStringLiteral("/"))));
            }
            const Attribute misc = monitor.values.value("misc_features");
            if (misc.state == ReadState::Available) {
                for (const QString &flag : misc.value.split('\n', Qt::SkipEmptyParts)) {
                    if (flag == QLatin1String("srgb_primary")) featureParts.append(DeviceText::tr("sRGB default"));
                    else if (flag == QLatin1String("native_preferred")) featureParts.append(DeviceText::tr("Native preferred timing"));
                    else if (flag == QLatin1String("continuous_freq")) featureParts.append(DeviceText::tr("Continuous frequency"));
                    else if (flag == QLatin1String("default_gtf")) featureParts.append(DeviceText::tr("Default GTF"));
                }
            }
            if (!featureParts.isEmpty()) {
                capabilities->reportField(DeviceText::tr("Features"), featureParts.join(QStringLiteral(" · ")),
                      combineSources({monitor.sources.value("dpms_caps"), monitor.sources.value("misc_features")}));
            }

            if (monitor.hdmi.present) {
                QStringList hdmiParts;
                if (monitor.hdmi.vrrMinHz > 0) {
                    hdmiParts.append(monitor.hdmi.vrrMaxHz >= monitor.hdmi.vrrMinHz
                        ? DeviceText::tr("VRR (%1–%2 Hz)").arg(monitor.hdmi.vrrMinHz).arg(monitor.hdmi.vrrMaxHz)
                        : DeviceText::tr("VRR (from %1 Hz)").arg(monitor.hdmi.vrrMinHz));
                }
                if (monitor.hdmi.allm) hdmiParts.append(QStringLiteral("ALLM"));
                if (monitor.hdmi.qms) hdmiParts.append(QStringLiteral("QMS"));
                if (monitor.hdmi.fva) hdmiParts.append(QStringLiteral("FVA"));
                if (monitor.hdmi.maxFrlGbps > 0)
                    hdmiParts.append(DeviceText::tr("FRL %1 Gbps").arg(monitor.hdmi.maxFrlGbps));
                else if (monitor.hdmi.maxTmdsMhz > 0)
                    hdmiParts.append(DeviceText::tr("Max TMDS %1 MHz").arg(monitor.hdmi.maxTmdsMhz));
                if (monitor.hdmi.dsc) {
                    QStringList depths;
                    if (monitor.hdmi.dsc10bpc) depths.append(QStringLiteral("10"));
                    if (monitor.hdmi.dsc12bpc) depths.append(QStringLiteral("12"));
                    hdmiParts.append(depths.isEmpty() ? QStringLiteral("DSC 1.2a")
                        : DeviceText::tr("DSC 1.2a (%1 bpc)").arg(depths.join(QStringLiteral("/"))));
                }
                if (!hdmiParts.isEmpty())
                    capabilities->reportField(DeviceText::tr("HDMI capabilities"), hdmiParts.join(QStringLiteral(" · ")),
                          monitor.sources.value("hdmi"));
            }

            addConnectorState(capabilities);

            const Attribute gamma = monitor.values.value("gamma");
            const Attribute colorimetry = monitor.values.value("colorimetry");
            const bool hasColorOrHdr = gamma.state == ReadState::Available
                || monitor.chromaticity.hasPrimaries || monitor.chromaticity.hasWhitePoint
                || colorimetry.state == ReadState::Available
                || monitor.hdr.hasStaticMetadata || monitor.hdr.hdr10Plus || monitor.hdr.dolbyVision;
            if (hasColorOrHdr) {
                auto *colorGroup = doc.reportGroup(DeviceText::tr("Color and HDR"));
                if (gamma.state == ReadState::Available) {
                    bool ok = false;
                    const double value = gamma.value.toDouble(&ok);
                    colorGroup->reportField(DeviceText::tr("Gamma"), ok ? locale.toString(value, 'f', 2) : gamma.value,
                          monitor.sources.value("gamma"));
                }
                if (monitor.chromaticity.hasPrimaries || monitor.chromaticity.hasWhitePoint) {
                    QStringList coords;
                    const auto fmt = [&](const QString &label, double x, double y) {
                        return QStringLiteral("%1 (%2, %3)").arg(label, locale.toString(x, 'f', 3),
                                                                 locale.toString(y, 'f', 3));
                    };
                    if (monitor.chromaticity.hasPrimaries) {
                        coords.append(fmt(QStringLiteral("R"), monitor.chromaticity.redX, monitor.chromaticity.redY));
                        coords.append(fmt(QStringLiteral("G"), monitor.chromaticity.greenX, monitor.chromaticity.greenY));
                        coords.append(fmt(QStringLiteral("B"), monitor.chromaticity.blueX, monitor.chromaticity.blueY));
                    }
                    if (monitor.chromaticity.hasWhitePoint)
                        coords.append(fmt(QStringLiteral("W"), monitor.chromaticity.whiteX, monitor.chromaticity.whiteY));
                    colorGroup->reportField(DeviceText::tr("Chromaticity (CIE 1931)"), coords.join(QStringLiteral(" · ")),
                          monitor.sources.value("chromaticity"));

                    MonitorGamutCoverage gamut;
                    if (monitorGamutCoverage(monitor.chromaticity, gamut)) {
                        const QString gamutText = DeviceText::tr("sRGB %1% · DCI-P3 %2% · Adobe RGB %3% · BT.2020 %4%")
                            .arg(locale.toString(gamut.srgb, 'f', 1),
                                 locale.toString(gamut.dciP3, 'f', 1),
                                 locale.toString(gamut.adobeRgb, 'f', 1),
                                 locale.toString(gamut.bt2020, 'f', 1));
                        colorGroup->reportField(DeviceText::tr("Estimated gamut"), gamutText,
                              combineSources({monitor.sources.value("chromaticity"),
                                  DeviceText::tr("CIE 1931 xy primary triangle intersection computed from EDID-reported primaries; not a colorimeter measurement.")}));
                    }
                }
                if (colorimetry.state == ReadState::Available) {
                    colorGroup->reportField(DeviceText::tr("Colorimetry"), formatColorimetry(colorimetry.value),
                          monitor.sources.value("colorimetry"));
                }
                QStringList hdrFormats;
                if (monitor.hdr.pq) hdrFormats.append(QStringLiteral("HDR10 (PQ)"));
                if (monitor.hdr.hlg) hdrFormats.append(QStringLiteral("HLG"));
                if (monitor.hdr.traditionalHdr) hdrFormats.append(DeviceText::tr("Traditional HDR"));
                if (monitor.hdr.hdr10Plus) {
                    hdrFormats.append(monitor.hdr.hdr10PlusPeakNits > 0
                        ? DeviceText::tr("HDR10+ (%1 cd/m²)").arg(locale.toString(monitor.hdr.hdr10PlusPeakNits))
                        : QStringLiteral("HDR10+"));
                }
                if (monitor.hdr.dolbyVision) {
                    QStringList dvMeta;
                    if (monitor.hdr.dolbyVisionVersion >= 0)
                        dvMeta.append(QStringLiteral("v%1").arg(monitor.hdr.dolbyVisionVersion));
                    if (monitor.hdr.dolbyVisionLowLatency) dvMeta.append(DeviceText::tr("Low Latency"));
                    hdrFormats.append(dvMeta.isEmpty() ? QStringLiteral("Dolby Vision")
                        : DeviceText::tr("Dolby Vision (%1)").arg(dvMeta.join(QStringLiteral(", "))));
                }
                QStringList hdrSections;
                hdrSections.append(hdrFormats.isEmpty() ? DeviceText::tr("SDR only (no HDR metadata advertised)")
                                                        : hdrFormats.join(QStringLiteral(", ")));
                if (monitor.hdr.maxLuminance > 0 || monitor.hdr.minLuminance > 0 || monitor.hdr.maxFrameAvgLuminance > 0) {
                    QStringList lumParts;
                    if (monitor.hdr.minLuminance > 0 && monitor.hdr.maxLuminance > 0) {
                        lumParts.append(DeviceText::tr("%1–%2 cd/m²").arg(formatLuminance(monitor.hdr.minLuminance),
                                                               formatLuminance(monitor.hdr.maxLuminance)));
                    } else if (monitor.hdr.maxLuminance > 0) {
                        lumParts.append(DeviceText::tr("peak %1 cd/m²").arg(formatLuminance(monitor.hdr.maxLuminance)));
                    } else if (monitor.hdr.minLuminance > 0) {
                        lumParts.append(DeviceText::tr("min %1 cd/m²").arg(formatLuminance(monitor.hdr.minLuminance)));
                    }
                    if (monitor.hdr.maxFrameAvgLuminance > 0)
                        lumParts.append(DeviceText::tr("%1 cd/m² max frame-avg").arg(formatLuminance(monitor.hdr.maxFrameAvgLuminance)));
                    hdrSections.append(DeviceText::tr("Luminance: %1").arg(lumParts.join(QStringLiteral(", "))));
                }
                colorGroup->reportField(DeviceText::tr("HDR"), hdrSections.join(QStringLiteral(" · ")),
                      monitor.sources.value("hdr", monitor.sources.value("descriptor")));
            }

            if (monitor.audio.basicAudio || !monitor.audio.speakers.isEmpty() || !monitor.audio.formats.isEmpty()) {
                auto *audioGroup = doc.reportGroup(DeviceText::tr("Audio"));
                const QString audioSource = monitor.sources.value("audio");
                if (!monitor.audio.speakers.isEmpty())
                    audioGroup->reportField(DeviceText::tr("Speakers"), formatSpeakerLayout(monitor.audio.speakers), audioSource);
                if (!monitor.audio.formats.isEmpty()) {
                    QStringList lines;
                    for (const MonitorAudioFormat &fmt : monitor.audio.formats) {
                        QString heading = fmt.atmos ? DeviceText::tr("%1 (Atmos)").arg(fmt.codec) : fmt.codec;
                        QStringList details;
                        if (fmt.maxChannels > 0) details.append(DeviceText::tr("up to %1 ch").arg(fmt.maxChannels));
                        if (!fmt.bitDepths.isEmpty())
                            details.append(DeviceText::tr("%1-bit").arg(fmt.bitDepths.join(QStringLiteral("/"))));
                        if (!fmt.sampleRates.isEmpty())
                            details.append(DeviceText::tr("%1 kHz").arg(fmt.sampleRates.join(QStringLiteral(", "))));
                        if (fmt.maxBitrateKbs > 0)
                            details.append(DeviceText::tr("max %1 kb/s").arg(locale.toString(fmt.maxBitrateKbs)));
                        lines.append(details.isEmpty() ? heading
                            : QStringLiteral("%1: %2").arg(heading, details.join(QStringLiteral(" · "))));
                    }
                    if (monitor.audio.truncated)
                        lines.append(DeviceText::tr("Only the first 64 audio descriptors are shown."));
                    audioGroup->reportField(DeviceText::tr("Formats"), lines.join('\n'), audioSource);
                } else if (monitor.audio.basicAudio) {
                    audioGroup->reportField(DeviceText::tr("Formats"), DeviceText::tr("Basic Audio (2-channel L-PCM)"), audioSource);
                }
            }
        } else {
            addConnectorState(identity);
        }

        if (!monitor.timings.isEmpty()) {
            auto *advertised = doc.reportGroup(DeviceText::tr("EDID advertised timings"));
            const QStringList headers {DeviceText::tr("Resolution"), DeviceText::tr("Refresh"), DeviceText::tr("Origin"), DeviceText::tr("Designation")};
            Table timings(headers);
            for (int row = 0; row < monitor.timings.size(); ++row) {
                const auto &timing = monitor.timings.at(row);
                QString origin;
                switch (timing.origin) {
                case MonitorTiming::Origin::BaseDetailed: origin = DeviceText::tr("EDID base block"); break;
                case MonitorTiming::Origin::CtaDetailed: origin = DeviceText::tr("CTA detailed timing"); break;
                case MonitorTiming::Origin::CtaVideo: origin = DeviceText::tr("CTA VIC %1").arg(timing.vic); break;
                case MonitorTiming::Origin::CtaVideo420Only: origin = DeviceText::tr("CTA VIC %1 (4:2:0 only)").arg(timing.vic); break;
                }
                const QString resolution = timing.width > 0
                    ? DeviceText::tr("%1 × %2").arg(timing.width).arg(timing.height) + (timing.interlaced ? "i" : "")
                    : DeviceText::tr("Unavailable");
                const QString rate = timing.refreshHz > 0
                    ? DeviceText::tr("%1 Hz").arg(locale.toString(timing.refreshHz, 'f', 2)) : DeviceText::tr("Unavailable");
                const QStringList cells {resolution, rate, origin,
                    timing.preferred ? DeviceText::tr("Preferred") : timing.native ? DeviceText::tr("Native") : QString()};
                timings.rows.append(Row{cells, {}, {}});
            }
            timings.reportTitle = advertised->title;
            advertised->table(std::move(timings));
            advertised->field(DeviceText::tr("Scope"), DeviceText::tr("Detailed timings and CTA video codes from cached EDID. "
                "CTA video code rates are reference rates. Interlaced entries show field rate. "
                "Decoding CTA video codes requires libdisplay-info."));
            if (monitor.timingsTruncated)
                advertised->reportField(DeviceText::tr("Status"), DeviceText::tr("Only the first 256 advertised timings are shown."));
        }
        auto *reportedModes = doc.reportGroup(DeviceText::tr("Kernel-reported modes"));
        reportedModes->reportField(DeviceText::tr("Mode names"), hardwareValue("modes"), monitor.sources.value("modes"));
        reportedModes->reportField(DeviceText::tr("Scope"), DeviceText::tr("Cached mode names; refresh rates are not exposed here. "
            "The list may include driver additions or restrictions and does not guarantee monitor capabilities."), monitor.sources.value("modes"));
    }
    if (data.status.state == ReadState::NotApplicable) return doc;
    auto *session = doc.reportGroup(DeviceText::tr("Desktop session"));
    if (data.status.state == ReadState::Available && data.status.value == "disconnected") {
        session->reportField(DeviceText::tr("Configuration"), DeviceText::tr("Disconnected"), data.sources.value("configuration"));
        return doc;
    }
    if (!data.backend.isEmpty()) session->reportField(DeviceText::tr("Backend"), data.backend);
    if (data.status.state != ReadState::Available) {
        QString reason = propertyReadValue(data.status);
        if (data.status.state == ReadState::Unsupported && data.backend.isEmpty())
            reason = DeviceText::tr("Desktop session queries are not included in this build.");
        else if (data.status.state == ReadState::Unavailable)
            reason = data.backend.isEmpty() ? DeviceText::tr("No desktop session detected.")
                                            : DeviceText::tr("Desktop configuration unavailable for this connector.");
        session->reportField(DeviceText::tr("Configuration"), reason, data.sources.value("configuration",
            DeviceText::tr("Read-only session query. Unavailable can mean missing runtime libraries, "
                "an output not exposed by this session, or a protocol without usable output names.")));
        return doc;
    }
    if (!data.output.isEmpty())
        session->reportField(DeviceText::tr("Output"), data.output, data.sources.value("output", devicePath));
    const bool inactive = data.status.value == "inactive";
    session->reportField(DeviceText::tr("Configuration"),
        inactive ? DeviceText::tr("No active mode") : DeviceText::tr("Reported by desktop server"),
        data.sources.value("configuration"));
    if (inactive) return doc;

    const auto formatted = [&](const QString &key, const Attribute &value) {
        if (value.state != ReadState::Available) return propertyReadValue(value);
        if (key == "resolution") return QString(value.value).replace('x', QChar(0x00d7));
        if (key == "depth") return DeviceText::tr("%1 bits per pixel").arg(value.value);
        if (key == "refresh") return DeviceText::tr("%1 Hz").arg(locale.toString(value.value.toDouble(), 'f', 2));
        if (key == "rotation") return value.value == "0" ? DeviceText::tr("0°")
            : DeviceText::tr("%1° counterclockwise").arg(value.value);
        if (key == "reflection") return value.value == "xy" ? DeviceText::tr("X and Y axes") : value.value == "x" ? DeviceText::tr("X axis")
            : value.value == "y" ? DeviceText::tr("Y axis") : value.value == "vertical" ? DeviceText::tr("Vertical axis") : DeviceText::tr("None");
        if (key == "scale") {
            if (value.value == "custom") return DeviceText::tr("Custom transform");
            const QStringList axes = value.value.split(' ');
            const double x = axes.value(0).toDouble(), y = axes.value(1).toDouble();
            QString text = axes.value(0) == axes.value(1) ? DeviceText::tr("%1×").arg(locale.toString(x, 'g', 6))
                : DeviceText::tr("X: %1×, Y: %2×").arg(locale.toString(x, 'g', 6), locale.toString(y, 'g', 6));
            const QString kind = data.values.value("scale_kind").value;
            if (kind == "derived") text += DeviceText::tr(" (derived)");
            if (kind == "integer") text += DeviceText::tr(" (integer buffer scale)");
            return text;
        }
        return value.value;
    };
    const auto settings = [&](const QString &title, std::initializer_list<std::pair<QString, QString>> fields) {
        Section *group = nullptr;
        for (const auto &[key, caption] : fields) {
            const Attribute value = data.values.value(key);
            if (value.state == ReadState::Unavailable || value.state == ReadState::Unsupported
                || value.state == ReadState::NotApplicable || (value.state == ReadState::Available && value.value.isEmpty()))
                continue;
            if (!group) group = doc.reportGroup(title);
            group->reportField(caption, formatted(key, value), data.sources.value(key));
        }
    };
    settings(DeviceText::tr("Active display mode"), {
        {"resolution", DeviceText::tr("Resolution")},
        {"depth", DeviceText::tr("Desktop color depth")},
        {"refresh", DeviceText::tr("Refresh rate")}
    });
    settings(DeviceText::tr("Orientation and scale"), {
        {"rotation", DeviceText::tr("Rotation")},
        {"reflection", DeviceText::tr("Reflection")},
        {"scale", DeviceText::tr("Output scale")}
    });
    return doc;
}
}
