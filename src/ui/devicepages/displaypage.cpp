#include "displaypage.h"
#include "displayproperties.h"
#include "monitorproperties.h"
#include "propertypage.h"
#include "propertyreport.h"
#include "propertytext.h"
#include "reporttable.h"

#include <QApplication>
#include <QClipboard>
#include <QLocale>
#include <QPushButton>
#include <QVBoxLayout>
#include <cerrno>
#include <cmath>

namespace {
QString combineSources(const QStringList &sources)
{
    QStringList nonEmpty;
    for (const QString &source : sources)
        if (!source.trimmed().isEmpty() && !nonEmpty.contains(source)) nonEmpty.append(source);
    return nonEmpty.join('\n');
}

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

DisplayPage::DisplayPage(QWidget *parent) : QWidget(parent)
{
    const auto widgets = setupPropertyPage(this,
        tr("ℹ️ Monitor hardware and display configuration snapshot"),
        tr("Monitor information is reported by this connector’s cached EDID and kernel mode list; "
        "it does not guarantee capabilities. Active settings are shown separately below. Resolution and refresh rate describe the configured physical mode. "
        "Desktop color depth is not the panel or link depth. Scale excludes Qt application scaling. "
        "Wayland scale derived from logical size may include rounding; integer scale is a fallback. "
        "Reload properties to refresh. Unmatched or ambiguous connector names remain unavailable."),
        tr("Copy display properties"));
    groups_ = widgets.groups;
    connect(widgets.copyButton, &QPushButton::clicked, this, [this] {
        QApplication::clipboard()->setText(copyText_);
    });
}

void DisplayPage::clear()
{
    while (QLayoutItem *item = groups_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    copyText_.clear();
}

void DisplayPage::setSnapshot(const DisplayProperties &data, const MonitorProperties &monitor,
                              const QString &devicePath)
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

    if (monitor.applicable) {
        const auto hardwareValue = [&](const QString &key) { return propertyReadValue(monitor.values.value(key)); };
        const auto hardwareField = [&](QGridLayout *form, const QString &caption, const QString &key) {
            field(form, caption, hardwareValue(key), monitor.sources.value(key));
        };
        auto *identity = group(tr("Monitor hardware (reported)"));
        QString descriptorStatus;
        if (monitor.descriptor.state == ReadState::Available) {
            descriptorStatus = monitor.values.contains("warnings") ? tr("Decoded with conformance warnings") : tr("Decoded by libdisplay-info");
        } else if (monitor.descriptor.state == ReadState::Unsupported && monitor.descriptor.value.isEmpty()) {
            descriptorStatus = tr("EDID decoding unavailable: build with libdisplay-info support");
        } else if (monitor.descriptor.state == ReadState::Unsupported) {
            descriptorStatus = tr("Unsupported EDID version: %1").arg(monitor.descriptor.value);
        } else if (monitor.descriptor.state == ReadState::Error && monitor.descriptor.error == EPROTO) {
            descriptorStatus = tr("Malformed EDID (invalid header, length, checksum or parser rejection)");
        } else if (monitor.descriptor.state == ReadState::Error && monitor.descriptor.error == EAGAIN) {
            descriptorStatus = tr("Monitor report changed during collection; reload properties");
        } else descriptorStatus = propertyReadValue(monitor.descriptor);
        const Attribute edidVersion = monitor.values.value("version");
        if (edidVersion.state == ReadState::Available && monitor.descriptor.state != ReadState::Unsupported)
            descriptorStatus += tr(" (EDID %1)").arg(edidVersion.value);
        field(identity, tr("Descriptor"), descriptorStatus,
              combineSources({monitor.sources.value("descriptor"), monitor.sources.value("version")}));

        const auto addConnectorState = [&](QGridLayout *target) {
            QStringList connectorParts;
            QStringList connectorSources;
            const Attribute dpmsState = monitor.values.value("dpms");
            if (dpmsState.state == ReadState::Available) {
                connectorParts.append(tr("DPMS %1").arg(dpmsState.value));
                connectorSources.append(monitor.sources.value("dpms"));
            }
            if (monitor.backlight.present && monitor.backlight.maxBrightness > 0) {
                const double pct = 100.0 * static_cast<double>(monitor.backlight.brightness)
                    / static_cast<double>(monitor.backlight.maxBrightness);
                QString blText = tr("Backlight %1% (%2 / %3")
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
                field(target, tr("Connector state"), connectorParts.join(QStringLiteral(" · ")),
                      combineSources(connectorSources));
            }
        };

        if (monitor.descriptor.state == ReadState::Available) {
            const Attribute make = monitor.values.value("manufacturer");
            const Attribute makeCode = monitor.values.value("manufacturer_code");
            QString makeText = propertyReadValue(make);
            if (make.state == ReadState::Available && makeCode.state == ReadState::Available
                && make.value.compare(makeCode.value, Qt::CaseInsensitive) != 0)
                makeText = tr("%1 (%2)").arg(make.value, makeCode.value);
            else if (make.state != ReadState::Available && makeCode.state == ReadState::Available)
                makeText = makeCode.value;
            field(identity, tr("Manufacturer"), makeText,
                  combineSources({monitor.sources.value("manufacturer"), monitor.sources.value("manufacturer_code")}));

            const Attribute model = monitor.values.value("model");
            const Attribute product = monitor.values.value("product");
            QString modelText = propertyReadValue(model);
            if (model.state == ReadState::Available && product.state == ReadState::Available
                && !model.value.contains(product.value, Qt::CaseInsensitive))
                modelText = tr("%1 (%2)").arg(model.value, product.value);
            else if (model.state != ReadState::Available && product.state == ReadState::Available)
                modelText = product.value;
            field(identity, tr("Model"), modelText,
                  combineSources({monitor.sources.value("model"), monitor.sources.value("product")}));

            hardwareField(identity, tr("Serial number"), "serial");

            const Attribute manufactured = monitor.values.value("manufacture_date");
            if (manufactured.state == ReadState::Available) {
                const QStringList parts = manufactured.value.split(' ', Qt::SkipEmptyParts);
                QString dateText;
                if (parts.size() == 2 && parts[0] == QLatin1String("model"))
                    dateText = tr("Model year %1").arg(parts[1]);
                else if (parts.size() == 2)
                    dateText = tr("%1 (Week %2)").arg(parts[0], parts[1]);
                else if (parts.size() == 1)
                    dateText = parts[0];
                if (!dateText.isEmpty())
                    field(identity, tr("Manufactured"), dateText, monitor.sources.value("manufacture_date"));
            }

            const Attribute size = monitor.values.value("size");
            QString sizeText = propertyReadValue(size);
            QString sizeSource = monitor.sources.value("size");
            if (size.state == ReadState::Available) {
                const QStringList dimensions = size.value.split(' ', Qt::SkipEmptyParts);
                bool wOk = false, hOk = false;
                const uint widthCm = dimensions.value(0).toUInt(&wOk);
                const uint heightCm = dimensions.value(1).toUInt(&hOk);
                if (wOk && hOk && widthCm && heightCm) {
                    const double diagonalInches = std::hypot(widthCm, heightCm) / 2.54;
                    QStringList extras {tr("%1″").arg(locale.toString(diagonalInches, 'f', 1))};
                    const QString ppi = monitorPixelsPerInch(monitor);
                    if (!ppi.isEmpty()) {
                        extras.append(tr("%1 PPI").arg(locale.toString(ppi.toLongLong())));
                        sizeSource = combineSources({sizeSource,
                            tr("Diagonal and PPI derived from EDID image dimensions and highest kernel-reported resolution")});
                    }
                    sizeText = tr("%1 × %2 cm (%3)").arg(dimensions.value(0), dimensions.value(1),
                                                         extras.join(QStringLiteral(", ")));
                } else {
                    sizeText = tr("%1 × %2 cm").arg(dimensions.value(0), dimensions.value(1));
                }
            }
            field(identity, tr("Display size"), sizeText, sizeSource);
            if (monitor.values.contains("warnings")) hardwareField(identity, tr("Conformance warnings"), "warnings");

            auto *capabilities = group(tr("Monitor input & capabilities (reported)"));
            const Attribute digital = monitor.values.value("digital");
            const Attribute iface = monitor.values.value("interface");
            const Attribute depth = monitor.values.value("depth");
            QString signalText = propertyReadValue(digital);
            if (digital.state == ReadState::Available) {
                QStringList signalParts {digital.value == QLatin1String("1") ? tr("Digital") : tr("Analog")};
                if (digital.value == QLatin1String("1")) {
                    if (iface.state == ReadState::Available && !iface.value.isEmpty())
                        signalParts.append(iface.value);
                    if (depth.state == ReadState::Available && !depth.value.isEmpty())
                        signalParts.append(tr("%1 bpc").arg(depth.value));
                }
                signalText = signalParts.join(QStringLiteral(" · "));
            }
            field(capabilities, tr("Signal"), signalText,
                  combineSources({monitor.sources.value("digital"), monitor.sources.value("interface"),
                                  monitor.sources.value("depth")}));

            const Attribute encodings = monitor.values.value("color_encodings");
            if (encodings.state == ReadState::Available) {
                field(capabilities, tr("Color encodings"),
                      encodings.value.split('\n', Qt::SkipEmptyParts).join(QStringLiteral(", ")),
                      monitor.sources.value("color_encodings"));
            }

            QStringList syncParts;
            const Attribute vert = monitor.values.value("range_vert");
            if (vert.state == ReadState::Available) {
                const QStringList v = vert.value.split(' ', Qt::SkipEmptyParts);
                if (v.size() == 2) syncParts.append(tr("%1–%2 Hz vertical").arg(v[0], v[1]));
            }
            const Attribute horiz = monitor.values.value("range_horiz");
            if (horiz.state == ReadState::Available) {
                const QStringList h = horiz.value.split(' ', Qt::SkipEmptyParts);
                if (h.size() == 2) syncParts.append(tr("%1–%2 kHz horizontal").arg(h[0], h[1]));
            }
            const Attribute maxClock = monitor.values.value("max_pixel_clock");
            if (maxClock.state == ReadState::Available) {
                bool ok = false;
                const double mhz = maxClock.value.toDouble(&ok);
                if (ok && mhz > 0) {
                    const QString formattedClock = std::floor(mhz) == mhz
                        ? locale.toString(std::llround(mhz))
                        : locale.toString(mhz, 'f', 2);
                    syncParts.append(tr("%1 MHz max pixel clock").arg(formattedClock));
                }
            }
            if (!syncParts.isEmpty()) {
                field(capabilities, tr("Sync & clock"), syncParts.join(QStringLiteral(" · ")),
                      combineSources({monitor.sources.value("range_vert"), monitor.sources.value("range_horiz"),
                                      monitor.sources.value("max_pixel_clock")}));
            }

            QStringList featureParts;
            const Attribute dpmsCaps = monitor.values.value("dpms_caps");
            if (dpmsCaps.state == ReadState::Available) {
                const QStringList modes = dpmsCaps.value.split('\n', Qt::SkipEmptyParts);
                if (!modes.isEmpty())
                    featureParts.append(tr("DPMS %1").arg(modes.join(QStringLiteral("/"))));
            }
            const Attribute misc = monitor.values.value("misc_features");
            if (misc.state == ReadState::Available) {
                for (const QString &flag : misc.value.split('\n', Qt::SkipEmptyParts)) {
                    if (flag == QLatin1String("srgb_primary")) featureParts.append(tr("sRGB default"));
                    else if (flag == QLatin1String("native_preferred")) featureParts.append(tr("Native preferred timing"));
                    else if (flag == QLatin1String("continuous_freq")) featureParts.append(tr("Continuous frequency"));
                    else if (flag == QLatin1String("default_gtf")) featureParts.append(tr("Default GTF"));
                }
            }
            if (!featureParts.isEmpty()) {
                field(capabilities, tr("Features"), featureParts.join(QStringLiteral(" · ")),
                      combineSources({monitor.sources.value("dpms_caps"), monitor.sources.value("misc_features")}));
            }

            if (monitor.hdmi.present) {
                QStringList hdmiParts;
                if (monitor.hdmi.vrrMinHz > 0) {
                    hdmiParts.append(monitor.hdmi.vrrMaxHz >= monitor.hdmi.vrrMinHz
                        ? tr("VRR (%1–%2 Hz)").arg(monitor.hdmi.vrrMinHz).arg(monitor.hdmi.vrrMaxHz)
                        : tr("VRR (from %1 Hz)").arg(monitor.hdmi.vrrMinHz));
                }
                if (monitor.hdmi.allm) hdmiParts.append(QStringLiteral("ALLM"));
                if (monitor.hdmi.qms) hdmiParts.append(QStringLiteral("QMS"));
                if (monitor.hdmi.fva) hdmiParts.append(QStringLiteral("FVA"));
                if (monitor.hdmi.maxFrlGbps > 0)
                    hdmiParts.append(tr("FRL %1 Gbps").arg(monitor.hdmi.maxFrlGbps));
                else if (monitor.hdmi.maxTmdsMhz > 0)
                    hdmiParts.append(tr("Max TMDS %1 MHz").arg(monitor.hdmi.maxTmdsMhz));
                if (monitor.hdmi.dsc) {
                    QStringList depths;
                    if (monitor.hdmi.dsc10bpc) depths.append(QStringLiteral("10"));
                    if (monitor.hdmi.dsc12bpc) depths.append(QStringLiteral("12"));
                    hdmiParts.append(depths.isEmpty() ? QStringLiteral("DSC 1.2a")
                        : tr("DSC 1.2a (%1 bpc)").arg(depths.join(QStringLiteral("/"))));
                }
                if (!hdmiParts.isEmpty())
                    field(capabilities, tr("HDMI capabilities"), hdmiParts.join(QStringLiteral(" · ")),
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
                auto *colorGroup = group(tr("Color & HDR (reported)"));
                if (gamma.state == ReadState::Available) {
                    bool ok = false;
                    const double value = gamma.value.toDouble(&ok);
                    field(colorGroup, tr("Gamma"), ok ? locale.toString(value, 'f', 2) : gamma.value,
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
                    field(colorGroup, tr("Chromaticity (CIE 1931)"), coords.join(QStringLiteral(" · ")),
                          monitor.sources.value("chromaticity"));

                    MonitorGamutCoverage gamut;
                    if (monitorGamutCoverage(monitor.chromaticity, gamut)) {
                        const QString gamutText = tr("sRGB %1% · DCI-P3 %2% · Adobe RGB %3% · BT.2020 %4%")
                            .arg(locale.toString(gamut.srgb, 'f', 1),
                                 locale.toString(gamut.dciP3, 'f', 1),
                                 locale.toString(gamut.adobeRgb, 'f', 1),
                                 locale.toString(gamut.bt2020, 'f', 1));
                        field(colorGroup, tr("Estimated gamut"), gamutText,
                              combineSources({monitor.sources.value("chromaticity"),
                                  tr("CIE 1931 xy primary triangle intersection computed from EDID-reported primaries; not a colorimeter measurement.")}));
                    }
                }
                if (colorimetry.state == ReadState::Available) {
                    field(colorGroup, tr("Colorimetry"), formatColorimetry(colorimetry.value),
                          monitor.sources.value("colorimetry"));
                }
                QStringList hdrFormats;
                if (monitor.hdr.pq) hdrFormats.append(QStringLiteral("HDR10 (PQ)"));
                if (monitor.hdr.hlg) hdrFormats.append(QStringLiteral("HLG"));
                if (monitor.hdr.traditionalHdr) hdrFormats.append(tr("Traditional HDR"));
                if (monitor.hdr.hdr10Plus) {
                    hdrFormats.append(monitor.hdr.hdr10PlusPeakNits > 0
                        ? tr("HDR10+ (%1 cd/m²)").arg(locale.toString(monitor.hdr.hdr10PlusPeakNits))
                        : QStringLiteral("HDR10+"));
                }
                if (monitor.hdr.dolbyVision) {
                    QStringList dvMeta;
                    if (monitor.hdr.dolbyVisionVersion >= 0)
                        dvMeta.append(QStringLiteral("v%1").arg(monitor.hdr.dolbyVisionVersion));
                    if (monitor.hdr.dolbyVisionLowLatency) dvMeta.append(tr("Low Latency"));
                    hdrFormats.append(dvMeta.isEmpty() ? QStringLiteral("Dolby Vision")
                        : tr("Dolby Vision (%1)").arg(dvMeta.join(QStringLiteral(", "))));
                }
                QStringList hdrSections;
                hdrSections.append(hdrFormats.isEmpty() ? tr("SDR only (no HDR metadata advertised)")
                                                        : hdrFormats.join(QStringLiteral(", ")));
                if (monitor.hdr.maxLuminance > 0 || monitor.hdr.minLuminance > 0 || monitor.hdr.maxFrameAvgLuminance > 0) {
                    QStringList lumParts;
                    if (monitor.hdr.minLuminance > 0 && monitor.hdr.maxLuminance > 0) {
                        lumParts.append(tr("%1–%2 cd/m²").arg(formatLuminance(monitor.hdr.minLuminance),
                                                               formatLuminance(monitor.hdr.maxLuminance)));
                    } else if (monitor.hdr.maxLuminance > 0) {
                        lumParts.append(tr("peak %1 cd/m²").arg(formatLuminance(monitor.hdr.maxLuminance)));
                    } else if (monitor.hdr.minLuminance > 0) {
                        lumParts.append(tr("min %1 cd/m²").arg(formatLuminance(monitor.hdr.minLuminance)));
                    }
                    if (monitor.hdr.maxFrameAvgLuminance > 0)
                        lumParts.append(tr("%1 cd/m² max frame-avg").arg(formatLuminance(monitor.hdr.maxFrameAvgLuminance)));
                    hdrSections.append(tr("Luminance: %1").arg(lumParts.join(QStringLiteral(", "))));
                }
                field(colorGroup, tr("HDR"), hdrSections.join(QStringLiteral(" · ")),
                      monitor.sources.value("hdr", monitor.sources.value("descriptor")));
            }

            if (monitor.audio.basicAudio || !monitor.audio.speakers.isEmpty() || !monitor.audio.formats.isEmpty()) {
                auto *audioGroup = group(tr("Display audio (reported)"));
                const QString audioSource = monitor.sources.value("audio");
                if (!monitor.audio.speakers.isEmpty())
                    field(audioGroup, tr("Speakers"), formatSpeakerLayout(monitor.audio.speakers), audioSource);
                if (!monitor.audio.formats.isEmpty()) {
                    QStringList lines;
                    for (const MonitorAudioFormat &fmt : monitor.audio.formats) {
                        QString heading = fmt.atmos ? tr("%1 (Atmos)").arg(fmt.codec) : fmt.codec;
                        QStringList details;
                        if (fmt.maxChannels > 0) details.append(tr("up to %1 ch").arg(fmt.maxChannels));
                        if (!fmt.bitDepths.isEmpty())
                            details.append(tr("%1-bit").arg(fmt.bitDepths.join(QStringLiteral("/"))));
                        if (!fmt.sampleRates.isEmpty())
                            details.append(tr("%1 kHz").arg(fmt.sampleRates.join(QStringLiteral(", "))));
                        if (fmt.maxBitrateKbs > 0)
                            details.append(tr("max %1 kb/s").arg(locale.toString(fmt.maxBitrateKbs)));
                        lines.append(details.isEmpty() ? heading
                            : QStringLiteral("%1: %2").arg(heading, details.join(QStringLiteral(" · "))));
                    }
                    if (monitor.audio.truncated)
                        lines.append(tr("Only the first 64 audio descriptors are shown."));
                    field(audioGroup, tr("Formats"), lines.join('\n'), audioSource);
                } else if (monitor.audio.basicAudio) {
                    field(audioGroup, tr("Formats"), tr("Basic Audio (2-channel L-PCM)"), audioSource);
                }
            }
        } else {
            addConnectorState(identity);
        }

        if (!monitor.timings.isEmpty()) {
            auto *advertised = group(tr("EDID advertised timings"));
            const QStringList headers {tr("Resolution"), tr("Refresh"), tr("Origin"), tr("Designation")};
            auto *table = new ReportTable(monitor.timings.size(), headers.size(), advertised->parentWidget());
            table->setHorizontalHeaderLabels(headers);
            copy.append(headers.join('\t'));
            for (int row = 0; row < monitor.timings.size(); ++row) {
                const auto &timing = monitor.timings.at(row);
                QString origin;
                switch (timing.origin) {
                case MonitorTiming::Origin::BaseDetailed: origin = tr("EDID base block"); break;
                case MonitorTiming::Origin::CtaDetailed: origin = tr("CTA detailed timing"); break;
                case MonitorTiming::Origin::CtaVideo: origin = tr("CTA VIC %1").arg(timing.vic); break;
                case MonitorTiming::Origin::CtaVideo420Only: origin = tr("CTA VIC %1 (4:2:0 only)").arg(timing.vic); break;
                }
                const QString resolution = timing.width > 0
                    ? tr("%1 × %2").arg(timing.width).arg(timing.height) + (timing.interlaced ? "i" : "")
                    : tr("Unavailable");
                const QString rate = timing.refreshHz > 0
                    ? tr("%1 Hz").arg(locale.toString(timing.refreshHz, 'f', 2)) : tr("Unavailable");
                const QStringList cells {resolution, rate, origin,
                    timing.preferred ? tr("Preferred") : timing.native ? tr("Native") : QString()};
                for (int column = 0; column < cells.size(); ++column)
                    table->setItem(row, column, new QTableWidgetItem(cells.at(column)));
                copy.append(cells.join('\t'));
            }
            advertised->addWidget(table, advertised->rowCount(), 0, 1, 2);
            field(advertised, tr("Scope"), tr("Detailed timings and CTA video codes from cached EDID. "
                "CTA video code rates are reference rates. Interlaced entries show field rate. "
                "Decoding CTA video codes requires libdisplay-info."));
            if (monitor.timingsTruncated)
                field(advertised, tr("Status"), tr("Only the first 256 advertised timings are shown."));
        }
        auto *reportedModes = group(tr("Kernel-reported modes"));
        hardwareField(reportedModes, tr("Mode names"), "modes");
        field(reportedModes, tr("Scope"), tr("Cached mode names; refresh rates are not exposed here. "
            "The list may include driver additions or restrictions and does not guarantee monitor capabilities."), monitor.sources.value("modes"));
    }
    if (data.status.state == ReadState::Available && data.status.value == "disconnected") {
        auto *session = group(tr("Desktop session"));
        field(session, tr("Configuration"), tr("Disconnected"), data.sources.value("configuration"));
        fieldsReport.alignCaptions();
        groups_->addStretch();
        copyText_ = copy.join('\n');
        return;
    }
    const auto raw = [&](const QString &key) {
        return data.status.state == ReadState::Available ? data.values.value(key) : Attribute {data.status.state, {}, data.status.error};
    };
    const auto formatted = [&](const QString &key) {
        const Attribute value = raw(key);
        if (value.state != ReadState::Available) return propertyReadValue(value);
        if (key == "resolution") return QString(value.value).replace('x', QChar(0x00d7));
        if (key == "depth") return tr("%1 bits per pixel").arg(value.value);
        if (key == "refresh") return tr("%1 Hz").arg(locale.toString(value.value.toDouble(), 'f', 2));
        if (key == "rotation") return value.value == "0" ? tr("0°")
            : tr("%1° counterclockwise").arg(value.value);
        if (key == "reflection") return value.value == "xy" ? tr("X and Y axes") : value.value == "x" ? tr("X axis")
            : value.value == "y" ? tr("Y axis") : value.value == "vertical" ? tr("Vertical axis") : tr("None");
        if (key == "scale") {
            if (value.value == "custom") return tr("Custom transform");
            const QStringList axes = value.value.split(' ');
            const double x = axes.value(0).toDouble(), y = axes.value(1).toDouble();
            QString text = axes.value(0) == axes.value(1) ? tr("%1×").arg(locale.toString(x, 'g', 6))
                : tr("X: %1×, Y: %2×").arg(locale.toString(x, 'g', 6), locale.toString(y, 'g', 6));
            const QString kind = data.values.value("scale_kind").value;
            if (kind == "derived") text += tr(" (derived)");
            if (kind == "integer") text += tr(" (integer buffer scale)");
            return text;
        }
        return value.value;
    };
    auto *session = group(tr("Desktop session"));
    field(session, tr("Backend"), data.backend.isEmpty() ? tr("Unavailable") : data.backend);
    field(session, tr("Output"), data.output.isEmpty() ? tr("Unavailable") : data.output,
        data.sources.value("output", devicePath));
    field(session, tr("Configuration"), data.status.state == ReadState::Available
        ? (data.status.value == "inactive" ? tr("No active mode") : tr("Reported by desktop server"))
        : propertyReadValue(data.status), data.sources.value("configuration", tr("Read-only session query. Unavailable can mean missing runtime libraries, "
            "an output not exposed by this session, or a protocol without usable output names.")));
    auto *mode = group(tr("Active display mode"));
    field(mode, tr("Resolution"), formatted("resolution"), data.sources.value("resolution"));
    field(mode, tr("Desktop color depth"), formatted("depth"), data.sources.value("depth"));
    field(mode, tr("Refresh rate"), formatted("refresh"), data.sources.value("refresh"));
    auto *transform = group(tr("Orientation and scale"));
    field(transform, tr("Rotation"), formatted("rotation"), data.sources.value("rotation"));
    field(transform, tr("Reflection"), formatted("reflection"), data.sources.value("reflection"));
    field(transform, tr("Output scale"), formatted("scale"), data.sources.value("scale"));
    fieldsReport.alignCaptions();
    groups_->addStretch();
    copyText_ = copy.join('\n');
}
