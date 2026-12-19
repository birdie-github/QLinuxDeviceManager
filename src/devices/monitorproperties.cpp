#include "monitorproperties.h"
#include "directoryscan.h"
#include "displayidentity.h"
#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QThread>
#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#ifdef QLDM_HAVE_DISPLAY_INFO
extern "C" {
#include <libdisplay-info/cta.h>
#include <libdisplay-info/edid.h>
#include <libdisplay-info/info.h>
#if __has_include(<libdisplay-info/cta-vic.h>)
#include <libdisplay-info/cta-vic.h>
#endif
}
#endif

namespace {
struct Report {
    Attribute state;
    QByteArray bytes;
};
Attribute failure(int error)
{
    return {error == EACCES || error == EPERM ? ReadState::PermissionDenied
        : error == ENODEV ? ReadState::Removed
        : error == ENOENT || error == ENODATA ? ReadState::Unavailable : ReadState::Error, {}, error};
}
Attribute available(const QString &text) { return {ReadState::Available, text, 0}; }
Report readReport(int directory, const char *name, int limit)
{
    const int fd = openat(directory, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return {failure(errno), {}};
    Report result;
    char buffer[4096];
    int error = 0;
    while (result.bytes.size() <= limit) {
        if (QThread::currentThread()->isInterruptionRequested()) { error = ECANCELED; break; }
        const int wanted = qMin(static_cast<int>(sizeof(buffer)), limit + 1 - static_cast<int>(result.bytes.size()));
        const ssize_t count = read(fd, buffer, wanted);
        if (count < 0) {
            if (errno == EINTR) continue;
            error = errno;
            break;
        }
        if (count == 0) break;
        result.bytes.append(buffer, static_cast<int>(count));
    }
    close(fd);
    if (!error && result.bytes.size() > limit) error = EOVERFLOW;
    result.state = error ? failure(error) : Attribute {ReadState::Available, {}, 0};
    if (error) result.bytes.clear();
    return result;
}
bool sameReport(const Report &a, const Report &b)
{
    return a.state.state == b.state.state && a.state.error == b.state.error && a.bytes == b.bytes;
}
unsigned byte(const QByteArray &bytes, int index) { return static_cast<unsigned char>(bytes.at(index)); }
bool validCoord(double value) { return std::isfinite(value) && value > 0.0 && value <= 1.0; }

#ifdef QLDM_HAVE_DISPLAY_INFO
bool validLuminance(double value) { return std::isfinite(value) && value > 0.0 && value <= 100000.0; }
Attribute ownedString(char *text)
{
    if (!text) return {};
    const size_t size = strnlen(text, 4097);
    const Attribute result = size > 4096 ? failure(EOVERFLOW)
        : size ? available(QString::fromUtf8(text, static_cast<int>(size))) : Attribute {};
    std::free(text);
    return result;
}

QString ctaAudioCodecName(enum di_cta_audio_format format)
{
    switch (format) {
    case DI_CTA_AUDIO_FORMAT_LPCM: return QStringLiteral("L-PCM");
    case DI_CTA_AUDIO_FORMAT_AC3: return QStringLiteral("AC-3");
    case DI_CTA_AUDIO_FORMAT_MPEG1: return QStringLiteral("MPEG-1");
    case DI_CTA_AUDIO_FORMAT_MP3: return QStringLiteral("MP3");
    case DI_CTA_AUDIO_FORMAT_MPEG2: return QStringLiteral("MPEG-2");
    case DI_CTA_AUDIO_FORMAT_AAC_LC: return QStringLiteral("AAC LC");
    case DI_CTA_AUDIO_FORMAT_DTS: return QStringLiteral("DTS");
    case DI_CTA_AUDIO_FORMAT_ATRAC: return QStringLiteral("ATRAC");
    case DI_CTA_AUDIO_FORMAT_ONE_BIT_AUDIO: return QStringLiteral("One Bit Audio");
    case DI_CTA_AUDIO_FORMAT_ENHANCED_AC3: return QStringLiteral("E-AC-3");
    case DI_CTA_AUDIO_FORMAT_DTS_HD: return QStringLiteral("DTS-HD");
    case DI_CTA_AUDIO_FORMAT_MAT: return QStringLiteral("Dolby MAT");
    case DI_CTA_AUDIO_FORMAT_DST: return QStringLiteral("DST");
    case DI_CTA_AUDIO_FORMAT_WMA_PRO: return QStringLiteral("WMA Pro");
    case DI_CTA_AUDIO_FORMAT_MPEG4_HE_AAC: return QStringLiteral("MPEG-4 HE AAC");
    case DI_CTA_AUDIO_FORMAT_MPEG4_HE_AAC_V2: return QStringLiteral("MPEG-4 HE AAC v2");
    case DI_CTA_AUDIO_FORMAT_MPEG4_AAC_LC: return QStringLiteral("MPEG-4 AAC LC");
    case DI_CTA_AUDIO_FORMAT_DRA: return QStringLiteral("DRA");
    case DI_CTA_AUDIO_FORMAT_MPEG4_HE_AAC_MPEG_SURROUND: return QStringLiteral("MPEG-4 HE AAC + MPEG Surround");
    case DI_CTA_AUDIO_FORMAT_MPEG4_AAC_LC_MPEG_SURROUND: return QStringLiteral("MPEG-4 AAC LC + MPEG Surround");
    case DI_CTA_AUDIO_FORMAT_MPEGH_3D: return QStringLiteral("MPEG-H 3D Audio");
    case DI_CTA_AUDIO_FORMAT_AC4: return QStringLiteral("Dolby AC-4");
    case DI_CTA_AUDIO_FORMAT_LPCM_3D: return QStringLiteral("L-PCM 3D");
    default: return {};
    }
}

void appendUnique(QStringList &list, const QString &value)
{
    if (!value.isEmpty() && !list.contains(value)) list.append(value);
}

#ifdef QLDM_DISPLAY_INFO_0_3
int frlRateGbps(enum di_cta_hdmi_frl rate)
{
    switch (rate) {
    case DI_CTA_HDMI_FRL_3GBPS_3LANES: return 9;
    case DI_CTA_HDMI_FRL_6GBPS_3LANES: return 18;
    case DI_CTA_HDMI_FRL_6GBPS_4LANES: return 24;
    case DI_CTA_HDMI_FRL_8GBPS_4LANES: return 32;
    case DI_CTA_HDMI_FRL_10GBPS_4LANES: return 40;
    case DI_CTA_HDMI_FRL_12GBPS_4LANES: return 48;
    case DI_CTA_HDMI_FRL_UNSUPPORTED:
    default: return 0;
    }
}

void mergeHdmiScds(MonitorHdmiCaps &hdmi, const struct di_cta_hdmi_scds &scds)
{
    hdmi.present = true;
    if (scds.vrr_min_hz > 0) {
        hdmi.vrrMinHz = hdmi.vrrMinHz > 0 ? qMin(hdmi.vrrMinHz, scds.vrr_min_hz) : scds.vrr_min_hz;
        hdmi.vrrMaxHz = qMax(hdmi.vrrMaxHz, scds.vrr_max_hz);
    }
    hdmi.allm = hdmi.allm || scds.supports_allm;
    hdmi.qms = hdmi.qms || scds.supports_qms;
    hdmi.fva = hdmi.fva || scds.supports_fva;
    hdmi.maxFrlGbps = qMax(hdmi.maxFrlGbps, frlRateGbps(scds.max_frl_rate));
    if (scds.max_tmds_char_rate_mhz > 0)
        hdmi.maxTmdsMhz = qMax(hdmi.maxTmdsMhz, scds.max_tmds_char_rate_mhz);
    if (scds.dsc) {
        hdmi.dsc = true;
        hdmi.dsc10bpc = hdmi.dsc10bpc || scds.dsc->supports_10bpc || scds.dsc->supports_all_bpc;
        hdmi.dsc12bpc = hdmi.dsc12bpc || scds.dsc->supports_12bpc || scds.dsc->supports_all_bpc;
    }
}
#endif

void collectCtaCapabilities(MonitorProperties &result, const di_edid *edid,
                            QStringList &encodings, QStringList &colorimetry)
{
    const di_edid_ext *const *exts = di_edid_get_extensions(edid);
    if (!exts) return;
    for (int i = 0; i < 256 && exts[i]; ++i) {
        if (di_edid_ext_get_tag(exts[i]) != DI_EDID_EXT_CEA) continue;
        const di_edid_cta *cta = di_edid_ext_get_cta(exts[i]);
        if (!cta) continue;
        if (const di_edid_cta_flags *flags = di_edid_cta_get_flags(cta)) {
            if (flags->basic_audio) result.audio.basicAudio = true;
            if (flags->ycc444) appendUnique(encodings, QStringLiteral("YCbCr 4:4:4"));
            if (flags->ycc422) appendUnique(encodings, QStringLiteral("YCbCr 4:2:2"));
        }
        const di_cta_data_block *const *blocks = di_edid_cta_get_data_blocks(cta);
        if (!blocks) continue;
        for (int j = 0; j < 256 && blocks[j]; ++j) {
            const di_cta_data_block *block = blocks[j];
            switch (di_cta_data_block_get_tag(block)) {
            case DI_CTA_DATA_BLOCK_COLORIMETRY:
                if (const auto *c = di_cta_data_block_get_colorimetry(block)) {
                    if (c->bt2020_rgb) appendUnique(colorimetry, QStringLiteral("BT.2020 RGB"));
                    if (c->bt2020_ycc) appendUnique(colorimetry, QStringLiteral("BT.2020 YCbCr"));
                    if (c->bt2020_cycc) appendUnique(colorimetry, QStringLiteral("BT.2020 cYCbCr"));
                    if (c->st2113_rgb) appendUnique(colorimetry, QStringLiteral("DCI-P3 (ST 2113)"));
                    if (c->ictcp) appendUnique(colorimetry, QStringLiteral("ICtCp (BT.2100)"));
                    if (c->oprgb) appendUnique(colorimetry, QStringLiteral("opRGB"));
                    if (c->opycc_601) appendUnique(colorimetry, QStringLiteral("opYCC 601"));
                    if (c->sycc_601) appendUnique(colorimetry, QStringLiteral("sYCC 601"));
                    if (c->xvycc_709) appendUnique(colorimetry, QStringLiteral("xvYCC 709"));
                    if (c->xvycc_601) appendUnique(colorimetry, QStringLiteral("xvYCC 601"));
                }
                break;
            case DI_CTA_DATA_BLOCK_HDR_STATIC_METADATA:
                if (const auto *hdr = di_cta_data_block_get_hdr_static_metadata(block)) {
                    result.hdr.hasStaticMetadata = true;
                    if (const auto *eotfs = hdr->eotfs) {
                        result.hdr.sdr = result.hdr.sdr || eotfs->traditional_sdr;
                        result.hdr.traditionalHdr = result.hdr.traditionalHdr || eotfs->traditional_hdr;
                        result.hdr.pq = result.hdr.pq || eotfs->pq;
                        result.hdr.hlg = result.hdr.hlg || eotfs->hlg;
                    }
                    if (validLuminance(hdr->desired_content_max_luminance))
                        result.hdr.maxLuminance = qMax(result.hdr.maxLuminance,
                                                       static_cast<double>(hdr->desired_content_max_luminance));
                    if (validLuminance(hdr->desired_content_max_frame_avg_luminance))
                        result.hdr.maxFrameAvgLuminance = qMax(result.hdr.maxFrameAvgLuminance,
                                                               static_cast<double>(hdr->desired_content_max_frame_avg_luminance));
                    if (validLuminance(hdr->desired_content_min_luminance)) {
                        const double minLum = static_cast<double>(hdr->desired_content_min_luminance);
                        result.hdr.minLuminance = result.hdr.minLuminance > 0
                            ? qMin(result.hdr.minLuminance, minLum) : minLum;
                    }
                }
                break;
            case DI_CTA_DATA_BLOCK_AUDIO: {
#ifdef QLDM_DISPLAY_INFO_0_3
                const auto *audioBlock = di_cta_data_block_get_audio(block);
                const struct di_cta_sad *const *sads = audioBlock ? audioBlock->sads : nullptr;
#else
                const struct di_cta_sad *const *sads = di_cta_data_block_get_sads(block);
#endif
                for (int k = 0; sads && sads[k]; ++k) {
                    if (result.audio.formats.size() >= 64) {
                        result.audio.truncated = true;
                        break;
                    }
                    const struct di_cta_sad *sad = sads[k];
                    const QString codec = ctaAudioCodecName(sad->format);
                    if (codec.isEmpty()) continue;
                    MonitorAudioFormat entry;
                    entry.codec = codec;
                    entry.maxChannels = sad->max_channels > 0 ? sad->max_channels : 0;
                    entry.maxBitrateKbs = sad->max_bitrate_kbs > 0 ? sad->max_bitrate_kbs : 0;
                    if (const auto *rates = sad->supported_sample_rates) {
                        if (rates->has_32_khz) entry.sampleRates.append(QStringLiteral("32"));
                        if (rates->has_44_1_khz) entry.sampleRates.append(QStringLiteral("44.1"));
                        if (rates->has_48_khz) entry.sampleRates.append(QStringLiteral("48"));
                        if (rates->has_88_2_khz) entry.sampleRates.append(QStringLiteral("88.2"));
                        if (rates->has_96_khz) entry.sampleRates.append(QStringLiteral("96"));
                        if (rates->has_176_4_khz) entry.sampleRates.append(QStringLiteral("176.4"));
                        if (rates->has_192_khz) entry.sampleRates.append(QStringLiteral("192"));
                    }
                    if (sad->lpcm) {
                        if (sad->lpcm->has_sample_size_16_bits) entry.bitDepths.append(QStringLiteral("16"));
                        if (sad->lpcm->has_sample_size_20_bits) entry.bitDepths.append(QStringLiteral("20"));
                        if (sad->lpcm->has_sample_size_24_bits) entry.bitDepths.append(QStringLiteral("24"));
                    }
                    if ((sad->enhanced_ac3 && (sad->enhanced_ac3->supports_joint_object_coding
                                               || sad->enhanced_ac3->supports_joint_object_coding_ACMOD28))
                        || (sad->mat && sad->mat->supports_object_audio_and_channel_based))
                        entry.atmos = true;
                    result.audio.formats.append(std::move(entry));
                }
                break;
            }
#ifdef QLDM_DISPLAY_INFO_0_2
            case DI_CTA_DATA_BLOCK_SPEAKER_ALLOC:
                if (const auto *alloc = di_cta_data_block_get_speaker_alloc(block)) {
                    const auto &s = alloc->speakers;
                    if (s.fl_fr) appendUnique(result.audio.speakers, QStringLiteral("FL/FR"));
                    if (s.fc) appendUnique(result.audio.speakers, QStringLiteral("FC"));
                    if (s.lfe1) appendUnique(result.audio.speakers, QStringLiteral("LFE"));
                    if (s.bl_br) appendUnique(result.audio.speakers, QStringLiteral("BL/BR"));
                    if (s.bc) appendUnique(result.audio.speakers, QStringLiteral("BC"));
                    if (s.ls_rs) appendUnique(result.audio.speakers, QStringLiteral("LS/RS"));
                    if (s.sil_sir) appendUnique(result.audio.speakers, QStringLiteral("SiL/SiR"));
                    if (s.flc_frc) appendUnique(result.audio.speakers, QStringLiteral("FLc/FRc"));
                    if (s.flw_frw) appendUnique(result.audio.speakers, QStringLiteral("FLw/FRw"));
                    if (s.lfe2) appendUnique(result.audio.speakers, QStringLiteral("LFE2"));
                    if (s.tpfl_tpfr) appendUnique(result.audio.speakers, QStringLiteral("TpFL/TpFR"));
                    if (s.tpfc) appendUnique(result.audio.speakers, QStringLiteral("TpFC"));
                    if (s.tpc) appendUnique(result.audio.speakers, QStringLiteral("TpC"));
                    if (s.tpbl_tpbr) appendUnique(result.audio.speakers, QStringLiteral("TpBL/TpBR"));
                    if (s.tpbc) appendUnique(result.audio.speakers, QStringLiteral("TpBC"));
                    if (s.tpsil_tpsir) appendUnique(result.audio.speakers, QStringLiteral("TpSiL/TpSiR"));
                    if (s.btfl_btfr) appendUnique(result.audio.speakers, QStringLiteral("BtFL/BtFR"));
                    if (s.btfc) appendUnique(result.audio.speakers, QStringLiteral("BtFC"));
                }
                break;
#endif
#ifdef QLDM_DISPLAY_INFO_0_3
            case DI_CTA_DATA_BLOCK_VENDOR_HDMI_FORUM:
                if (const auto *hf = di_cta_data_block_get_vendor_hdmi_forum(block))
                    mergeHdmiScds(result.hdmi, hf->scds);
                break;
            case DI_CTA_DATA_BLOCK_HDMI_SINK_CAP:
                if (const auto *scdb = di_cta_data_block_get_hdmi_sink_cap(block))
                    mergeHdmiScds(result.hdmi, scdb->scds);
                break;
            case DI_CTA_DATA_BLOCK_VENDOR_HDMI:
                if (const auto *hdmiBlock = di_cta_data_block_get_vendor_hdmi(block)) {
                    if (hdmiBlock->max_tmds_clock > 0) {
                        result.hdmi.present = true;
                        result.hdmi.maxTmdsMhz = qMax(result.hdmi.maxTmdsMhz, hdmiBlock->max_tmds_clock);
                    }
                }
                break;
            case DI_CTA_DATA_BLOCK_HDR10PLUS:
                if (const auto *plus = di_cta_data_block_get_hdr10plus(block)) {
                    result.hdr.hdr10Plus = true;
                    if (plus->peak_lum > 0)
                        result.hdr.hdr10PlusPeakNits = qMax(result.hdr.hdr10PlusPeakNits, plus->peak_lum);
                }
                break;
            case DI_CTA_DATA_BLOCK_DOLBY_VIDEO:
                if (const auto *dv = di_cta_data_block_get_dolby_video(block)) {
                    result.hdr.dolbyVision = true;
                    if (dv->version == DI_CTA_DOLBY_VIDEO_VERSION0) {
                        result.hdr.dolbyVisionVersion = qMax(result.hdr.dolbyVisionVersion, 0);
                    } else if (dv->version == DI_CTA_DOLBY_VIDEO_VERSION1) {
                        result.hdr.dolbyVisionVersion = qMax(result.hdr.dolbyVisionVersion, 1);
                        if (dv->v1 && dv->v1->mode_low_latency) result.hdr.dolbyVisionLowLatency = true;
                    } else if (dv->version == DI_CTA_DOLBY_VIDEO_VERSION2) {
                        result.hdr.dolbyVisionVersion = qMax(result.hdr.dolbyVisionVersion, 2);
                        result.hdr.dolbyVisionLowLatency = true;
                    }
                }
                break;
#endif
            default:
                break;
            }
        }
    }
}
#endif

void collectAdvertisedTimings(MonitorProperties &result, const QByteArray &bytes)
{
    const auto append = [&](const MonitorTiming &timing) {
        // Keep the widget and copied report bounded even with 255 extensions.
        if (result.timings.size() < 256) result.timings.append(timing);
        else result.timingsTruncated = true;
    };
    const auto detail = [&](int offset, MonitorTiming::Origin origin, bool preferred, bool native) {
        const unsigned clock = byte(bytes, offset) | (byte(bytes, offset + 1) << 8);
        if (!clock) return; // Monitor descriptor or padding.
        const auto dimension = [&](int low, int high, bool blanking) {
            const unsigned nibble = byte(bytes, offset + high);
            return byte(bytes, offset + low) | ((blanking ? nibble & 15 : nibble >> 4) << 8);
        };
        const int width = dimension(2, 4, false), lines = dimension(5, 7, false);
        if (!width || !lines) return;
        const int hTotal = width + dimension(3, 4, true);
        const bool interlaced = byte(bytes, offset + 17) & 0x80;
        const double vTotal = lines + dimension(6, 7, true) + (interlaced ? 0.5 : 0);
        append({origin, width, interlaced ? lines * 2 : lines, clock * 10000.0 / (hTotal * vTotal),
                interlaced, preferred, native});
    };
    const auto video = [&](unsigned code, bool only420) {
        const bool native = !only420 && code >= 129 && code <= 192;
        const auto vic = static_cast<std::uint8_t>(native ? code & 127 : code);
        if (!vic || vic == 128 || vic >= 254) return;
        MonitorTiming timing {only420 ? MonitorTiming::Origin::CtaVideo420Only : MonitorTiming::Origin::CtaVideo};
        timing.vic = vic;
        timing.native = native;
#ifdef QLDM_HAVE_DISPLAY_INFO
#if __has_include(<libdisplay-info/cta-vic.h>)
        const auto *format = di_cta_vic_video_format_from_vic({vic});
#else
        const auto *format = di_cta_video_format_from_vic(vic);
#endif
        if (format) {
            timing.width = format->h_active;
            timing.height = format->v_active;
            timing.interlaced = format->interlaced;
            const int hTotal = format->h_active + format->h_front + format->h_sync + format->h_back;
            const double vBlank = format->v_front + format->v_sync + format->v_back;
            const double vTotal = (format->interlaced ? format->v_active / 2.0 + 0.5 : format->v_active) + vBlank;
            timing.refreshHz = format->pixel_clock_hz / (hTotal * vTotal);
        }
#endif
        append(timing);
    };

    for (int offset = 54; offset < 126; offset += 18)
        detail(offset, MonitorTiming::Origin::BaseDetailed,
               offset == 54 && (byte(bytes, 24) & 0x02), false);
    for (int extension = 128; extension < bytes.size(); extension += 128) {
        if (result.timingsTruncated) break;
        if (byte(bytes, extension) != 0x02) continue;
        const int start = byte(bytes, extension + 2);
        if (start < 4 || start > 127) continue;
        const int revision = byte(bytes, extension + 1);
        if (revision >= 3) {
            for (int cursor = 4; cursor < start;) {
                const unsigned header = byte(bytes, extension + cursor++);
                const int end = cursor + (header & 31);
                if (end > start) break;
                if ((header >> 5) == 2) {
                    for (int i = cursor; i < end; ++i) video(byte(bytes, extension + i), false);
                } else if ((header >> 5) == 7 && cursor < end && byte(bytes, extension + cursor) == 0x0e) {
                    for (int i = cursor + 1; i < end; ++i) video(byte(bytes, extension + i), true);
                }
                cursor = end;
            }
        }
        const unsigned nativeCount = revision >= 2 ? byte(bytes, extension + 3) & 15 : 0;
        unsigned detailedIndex = 0;
        for (int offset = start; offset + 18 <= 127; offset += 18) {
            const int descriptor = extension + offset;
            if (!byte(bytes, descriptor) && !byte(bytes, descriptor + 1)) continue;
            detail(descriptor, MonitorTiming::Origin::CtaDetailed, false, detailedIndex++ < nativeCount);
        }
    }
}

void decodeDescriptor(MonitorProperties &result, const QByteArray &bytes, const QString &path)
{
    if (bytes.isEmpty()) { result.descriptor = {}; return; }
    // Reject truncated/corrupt framing before passing a bounded report to the parser.
    if (!DisplayIdentity::validEdid(bytes)) {
        result.descriptor = failure(EPROTO);
        return;
    }
    const QString version = QString::number(byte(bytes, 18)) + '.' + QString::number(byte(bytes, 19));
    result.values.insert("version", available(version));
    result.sources.insert("version", path + "/edid: bytes 18–19");
    if (byte(bytes, 18) != 1 || byte(bytes, 19) > 4) {
        result.descriptor = {ReadState::Unsupported, version, 0};
        return;
    }
    collectAdvertisedTimings(result, bytes);
#ifndef QLDM_HAVE_DISPLAY_INFO
    result.descriptor = {ReadState::Unsupported, {}, 0};
#else
    errno = 0;
    std::unique_ptr<di_info, decltype(&di_info_destroy)> info(
        di_info_parse_edid(bytes.constData(), static_cast<size_t>(bytes.size())), di_info_destroy);
    if (!info) { result.descriptor = failure(errno == ENOMEM ? ENOMEM : EPROTO); return; }
    const di_edid *edid = di_info_get_edid(info.get());
    if (!edid) { result.descriptor = {ReadState::Unsupported, version, 0}; return; }
    result.descriptor = {ReadState::Available, {}, 0};
    const auto put = [&](const QString &key, const Attribute &value, const QString &source) {
        result.values.insert(key, value);
        result.sources.insert(key, path + "/edid: " + source + " (libdisplay-info)");
    };
    const char *warnings = di_info_get_failure_msg(info.get());
    if (warnings) {
        const size_t length = strnlen(warnings, 16385);
        put("warnings", length > 16384 ? failure(EOVERFLOW) : available(QString::fromUtf8(warnings, static_cast<int>(length)).trimmed()),
            "parser conformance diagnostics; decoded values remain reported information");
    }
    put("manufacturer", ownedString(di_info_get_make(info.get())), "reported manufacturer, resolved by the library's PNP database");
    put("model", ownedString(di_info_get_model(info.get())), "product name, or product code if no name was supplied");
    put("serial", ownedString(di_info_get_serial(info.get())), "serial text, or numeric serial if available");
    const di_edid_vendor_product *product = di_edid_get_vendor_product(edid);
    if (product) {
        put("manufacturer_code", available(QString::fromLatin1(product->manufacturer, 3)), "PNP manufacturer code");
        put("product", available(QString("0x%1").arg(product->product, 4, 16, QChar('0'))), "reported product code");
        if (product->manufacture_year > 0) {
            const QString date = product->manufacture_week >= 1 && product->manufacture_week <= 54
                ? QStringLiteral("%1 %2").arg(product->manufacture_year).arg(product->manufacture_week)
                : QString::number(product->manufacture_year);
            put("manufacture_date", available(date), "reported manufacture year and week");
        } else if (product->model_year > 0) {
            put("manufacture_date", available(QStringLiteral("model %1").arg(product->model_year)),
                "reported model year");
        }
    }
    const di_edid_screen_size *size = di_edid_get_screen_size(edid);
    put("size", size && size->width_cm > 0 && size->height_cm > 0
        ? available(QString::number(size->width_cm) + ' ' + QString::number(size->height_cm)) : Attribute {},
        "reported image dimensions in cm; unspecified/aspect-ratio encodings are not physical dimensions");
    const di_edid_video_input_digital *digital = di_edid_get_video_input_digital(edid);
    put("digital", available(digital ? "1" : "0"), "base-block video input type");
    if (digital) {
        put("depth", digital->color_bit_depth > 0 ? available(QString::number(digital->color_bit_depth)) : Attribute {},
            "declared bits per color component, not active link or framebuffer depth");
        // Use stable semantic names, not enum ordinals, in the owned snapshot.
        QString interface;
        switch (digital->interface) {
        case DI_EDID_VIDEO_INPUT_DIGITAL_UNDEFINED: break;
        case DI_EDID_VIDEO_INPUT_DIGITAL_DVI: interface = "DVI"; break;
        case DI_EDID_VIDEO_INPUT_DIGITAL_HDMI_A: interface = "HDMI-A"; break;
        case DI_EDID_VIDEO_INPUT_DIGITAL_HDMI_B: interface = "HDMI-B"; break;
        case DI_EDID_VIDEO_INPUT_DIGITAL_MDDI: interface = "MDDI"; break;
        case DI_EDID_VIDEO_INPUT_DIGITAL_DISPLAYPORT: interface = "DisplayPort"; break;
        }
        put("interface", interface.isEmpty() ? Attribute {} : available(interface), "reported digital input interface");
    }

    QStringList encodings;
    if (const di_edid_color_encoding_formats *formats = di_edid_get_color_encoding_formats(edid)) {
        if (formats->rgb444) appendUnique(encodings, QStringLiteral("RGB 4:4:4"));
        if (formats->ycrcb444) appendUnique(encodings, QStringLiteral("YCbCr 4:4:4"));
        if (formats->ycrcb422) appendUnique(encodings, QStringLiteral("YCbCr 4:2:2"));
    }

    if (const di_edid_dpms *dpms = di_edid_get_dpms(edid)) {
        QStringList modes;
        if (dpms->standby) modes.append(QStringLiteral("Standby"));
        if (dpms->suspend) modes.append(QStringLiteral("Suspend"));
        if (dpms->off) modes.append(QStringLiteral("Active-Off"));
        if (!modes.isEmpty())
            put("dpms_caps", available(modes.join('\n')), "reported EDID Display Power Management Signaling (DPMS) support");
    }

    if (const di_edid_misc_features *misc = di_edid_get_misc_features(edid)) {
        QStringList flags;
        if (misc->srgb_is_primary) flags.append(QStringLiteral("srgb_primary"));
        if (misc->preferred_timing_is_native) flags.append(QStringLiteral("native_preferred"));
        if (misc->continuous_freq) flags.append(QStringLiteral("continuous_freq"));
        if (misc->default_gtf) flags.append(QStringLiteral("default_gtf"));
        if (!flags.isEmpty())
            put("misc_features", available(flags.join('\n')), "reported EDID base-block feature flags");
    }

    if (const di_edid_display_descriptor *const *descriptors = di_edid_get_display_descriptors(edid)) {
        for (int i = 0; i < 64 && descriptors[i]; ++i) {
            if (di_edid_display_descriptor_get_tag(descriptors[i]) != DI_EDID_DISPLAY_DESCRIPTOR_RANGE_LIMITS)
                continue;
            const di_edid_display_range_limits *limits = di_edid_display_descriptor_get_range_limits(descriptors[i]);
            if (!limits) continue;
            if (limits->min_vert_rate_hz > 0 && limits->max_vert_rate_hz >= limits->min_vert_rate_hz)
                put("range_vert", available(QStringLiteral("%1 %2").arg(limits->min_vert_rate_hz).arg(limits->max_vert_rate_hz)),
                    "reported vertical refresh range in Hz from EDID range limits descriptor");
            if (limits->min_horiz_rate_hz > 0 && limits->max_horiz_rate_hz >= limits->min_horiz_rate_hz) {
                const int minKhz = limits->min_horiz_rate_hz / 1000;
                const int maxKhz = limits->max_horiz_rate_hz / 1000;
                if (minKhz > 0 && maxKhz >= minKhz)
                    put("range_horiz", available(QStringLiteral("%1 %2").arg(minKhz).arg(maxKhz)),
                        "reported horizontal scan frequency range in kHz from EDID range limits descriptor");
            }
            if (limits->max_pixel_clock_hz > 0) {
                const double mhz = static_cast<double>(limits->max_pixel_clock_hz) / 1000000.0;
                if (std::isfinite(mhz) && mhz > 0)
                    put("max_pixel_clock", available(QString::number(mhz, 'g', 6)),
                        "reported maximum pixel clock in MHz from EDID range limits descriptor");
            }
            break;
        }
    }

    float gamma = 0.0f;
#ifdef QLDM_DISPLAY_INFO_0_2
    gamma = di_info_get_default_gamma(info.get());
#endif
    if (!(std::isfinite(gamma) && gamma > 0.0f)) gamma = di_edid_get_basic_gamma(edid);
    if (std::isfinite(gamma) && gamma > 0.0f && gamma < 10.0f)
        put("gamma", available(QString::number(static_cast<double>(gamma), 'f', 2)),
            "reported default transfer characteristic exponent (gamma)");

#ifdef QLDM_DISPLAY_INFO_0_2
    if (const di_color_primaries *primaries = di_info_get_default_color_primaries(info.get())) {
        if (primaries->has_primaries
            && validCoord(primaries->primary[0].x) && validCoord(primaries->primary[0].y)
            && validCoord(primaries->primary[1].x) && validCoord(primaries->primary[1].y)
            && validCoord(primaries->primary[2].x) && validCoord(primaries->primary[2].y)) {
            result.chromaticity.hasPrimaries = true;
            result.chromaticity.redX = primaries->primary[0].x;
            result.chromaticity.redY = primaries->primary[0].y;
            result.chromaticity.greenX = primaries->primary[1].x;
            result.chromaticity.greenY = primaries->primary[1].y;
            result.chromaticity.blueX = primaries->primary[2].x;
            result.chromaticity.blueY = primaries->primary[2].y;
        }
        if (primaries->has_default_white_point
            && validCoord(primaries->default_white.x) && validCoord(primaries->default_white.y)) {
            result.chromaticity.hasWhitePoint = true;
            result.chromaticity.whiteX = primaries->default_white.x;
            result.chromaticity.whiteY = primaries->default_white.y;
        }
    }
#endif
    if (!result.chromaticity.hasPrimaries || !result.chromaticity.hasWhitePoint) {
        if (const di_edid_chromaticity_coords *coords = di_edid_get_chromaticity_coords(edid)) {
            if (!result.chromaticity.hasPrimaries
                && validCoord(coords->red_x) && validCoord(coords->red_y)
                && validCoord(coords->green_x) && validCoord(coords->green_y)
                && validCoord(coords->blue_x) && validCoord(coords->blue_y)) {
                result.chromaticity.hasPrimaries = true;
                result.chromaticity.redX = coords->red_x;
                result.chromaticity.redY = coords->red_y;
                result.chromaticity.greenX = coords->green_x;
                result.chromaticity.greenY = coords->green_y;
                result.chromaticity.blueX = coords->blue_x;
                result.chromaticity.blueY = coords->blue_y;
            }
            if (!result.chromaticity.hasWhitePoint
                && validCoord(coords->white_x) && validCoord(coords->white_y)) {
                result.chromaticity.hasWhitePoint = true;
                result.chromaticity.whiteX = coords->white_x;
                result.chromaticity.whiteY = coords->white_y;
            }
        }
    }
    if (result.chromaticity.hasPrimaries || result.chromaticity.hasWhitePoint)
        result.sources.insert("chromaticity", path + "/edid: CIE 1931 chromaticity coordinates (libdisplay-info)");

    QStringList colorimetry;
    collectCtaCapabilities(result, edid, encodings, colorimetry);

#ifdef QLDM_DISPLAY_INFO_0_2
    if (const di_hdr_static_metadata *hdr = di_info_get_hdr_static_metadata(info.get())) {
        if (hdr->pq || hdr->hlg || hdr->traditional_hdr
            || validLuminance(hdr->desired_content_max_luminance)
            || validLuminance(hdr->desired_content_max_frame_avg_luminance)
            || validLuminance(hdr->desired_content_min_luminance)) {
            result.hdr.hasStaticMetadata = true;
            result.hdr.sdr = result.hdr.sdr || hdr->traditional_sdr;
            result.hdr.traditionalHdr = result.hdr.traditionalHdr || hdr->traditional_hdr;
            result.hdr.pq = result.hdr.pq || hdr->pq;
            result.hdr.hlg = result.hdr.hlg || hdr->hlg;
            if (validLuminance(hdr->desired_content_max_luminance))
                result.hdr.maxLuminance = qMax(result.hdr.maxLuminance,
                                               static_cast<double>(hdr->desired_content_max_luminance));
            if (validLuminance(hdr->desired_content_max_frame_avg_luminance))
                result.hdr.maxFrameAvgLuminance = qMax(result.hdr.maxFrameAvgLuminance,
                                                       static_cast<double>(hdr->desired_content_max_frame_avg_luminance));
            if (validLuminance(hdr->desired_content_min_luminance)) {
                const double minLum = static_cast<double>(hdr->desired_content_min_luminance);
                result.hdr.minLuminance = result.hdr.minLuminance > 0
                    ? qMin(result.hdr.minLuminance, minLum) : minLum;
            }
        }
    }
    if (const di_supported_signal_colorimetry *sc = di_info_get_supported_signal_colorimetry(info.get())) {
        if (sc->bt2020_rgb) appendUnique(colorimetry, QStringLiteral("BT.2020 RGB"));
        if (sc->bt2020_ycc) appendUnique(colorimetry, QStringLiteral("BT.2020 YCbCr"));
        if (sc->bt2020_cycc) appendUnique(colorimetry, QStringLiteral("BT.2020 cYCbCr"));
        if (sc->st2113_rgb) appendUnique(colorimetry, QStringLiteral("DCI-P3 (ST 2113)"));
        if (sc->ictcp) appendUnique(colorimetry, QStringLiteral("ICtCp (BT.2100)"));
    }
#endif

    for (const MonitorTiming &timing : result.timings) {
        if (timing.origin == MonitorTiming::Origin::CtaVideo420Only) {
            appendUnique(encodings, QStringLiteral("YCbCr 4:2:0"));
            break;
        }
    }
    if (!encodings.isEmpty())
        put("color_encodings", available(encodings.join('\n')), "reported color pixel encodings from EDID and CTA-861 flags");
    if (!colorimetry.isEmpty())
        put("colorimetry", available(colorimetry.join('\n')), "reported signal colorimetry standards from CTA-861 colorimetry block");
    if (result.hdr.hasStaticMetadata || result.hdr.hdr10Plus || result.hdr.dolbyVision)
        result.sources.insert("hdr", path + "/edid: CTA-861 HDR metadata blocks (libdisplay-info)");
    if (result.hdmi.present)
        result.sources.insert("hdmi", path + "/edid: HDMI / HDMI Forum sink capability block (libdisplay-info)");
    if (result.audio.basicAudio || !result.audio.speakers.isEmpty() || !result.audio.formats.isEmpty())
        result.sources.insert("audio", path + "/edid: CTA-861 audio and speaker allocation blocks (libdisplay-info)");
#endif
}

Attribute modeNames(const Report &report)
{
    if (report.state.state != ReadState::Available) return report.state;
    if (report.bytes.isEmpty()) return {};
    const QList<QByteArray> lines = report.bytes.split('\n');
    if (lines.size() > 2049) return failure(EOVERFLOW);
    QStringList names;
    QSet<QString> seen;
    int count = 0;
    for (const QByteArray &line : lines) {
        if (QThread::currentThread()->isInterruptionRequested()) return failure(ECANCELED);
        if (line.isEmpty()) continue;
        if (++count > 2048) return failure(EOVERFLOW);
        if (line.size() > 128) return failure(EOVERFLOW);
        for (char c : line) if (static_cast<unsigned char>(c) < 32 || static_cast<unsigned char>(c) > 126) return failure(EILSEQ);
        const QString name = QString::fromLatin1(line);
        if (!seen.contains(name)) { seen.insert(name); names.append(name); }
    }
    return names.isEmpty() ? Attribute {} : available(names.join('\n'));
}

void collectConnectorBacklight(MonitorProperties &result, const QString &connectorPath)
{
    const QString canonicalConnector = QFileInfo(connectorPath).canonicalFilePath();
    if (!canonicalConnector.startsWith("/sys/devices/")) return;
    const QString root = QStringLiteral("/sys/class/backlight");
    const DirectoryNames entries = boundedDirectoryNames(root, 64);
    if (entries.error || entries.names.isEmpty()) return;
    for (const QString &name : entries.names) {
        if (QThread::currentThread()->isInterruptionRequested()) return;
        const QString entryPath = root + '/' + name;
        if (QFileInfo(entryPath + "/device").canonicalFilePath() != canonicalConnector) continue;
        const QString canonicalBl = QFileInfo(entryPath).canonicalFilePath();
        if (!canonicalBl.startsWith("/sys/devices/")) continue;
        const int fd = open(QFile::encodeName(canonicalBl).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0) continue;
        const Report maxReport = readReport(fd, "max_brightness", 64);
        Report curReport = readReport(fd, "actual_brightness", 64);
        if (curReport.state.state != ReadState::Available) curReport = readReport(fd, "brightness", 64);
        const Report typeReport = readReport(fd, "type", 64);
        close(fd);
        if (QFileInfo(entryPath + "/device").canonicalFilePath() != canonicalConnector) continue;
        bool maxOk = false, curOk = false;
        const qint64 maxVal = maxReport.state.state == ReadState::Available
            ? QString::fromUtf8(maxReport.bytes).trimmed().toLongLong(&maxOk) : -1;
        const qint64 curVal = curReport.state.state == ReadState::Available
            ? QString::fromUtf8(curReport.bytes).trimmed().toLongLong(&curOk) : -1;
        if (!maxOk || maxVal <= 0 || !curOk || curVal < 0 || curVal > maxVal) continue;
        result.backlight.present = true;
        result.backlight.name = name;
        if (typeReport.state.state == ReadState::Available)
            result.backlight.type = QString::fromUtf8(typeReport.bytes).trimmed();
        result.backlight.brightness = curVal;
        result.backlight.maxBrightness = maxVal;
        result.backlight.source = canonicalBl + "/{actual_brightness,max_brightness,type}";
        return;
    }
}

struct Point2D {
    double x = 0;
    double y = 0;
};

double polygonArea(const std::vector<Point2D> &poly)
{
    if (poly.size() < 3) return 0.0;
    double sum = 0.0;
    for (size_t i = 0; i < poly.size(); ++i) {
        const Point2D &a = poly[i];
        const Point2D &b = poly[(i + 1) % poly.size()];
        sum += a.x * b.y - b.x * a.y;
    }
    return std::abs(sum) * 0.5;
}

double triangleCoveragePercent(const std::array<Point2D, 3> &subject,
                               const std::array<Point2D, 3> &targetCcw)
{
    const double targetArea = polygonArea({targetCcw[0], targetCcw[1], targetCcw[2]});
    if (targetArea <= 1e-12) return 0.0;
    const auto inside = [](const Point2D &p, const Point2D &a, const Point2D &b) {
        return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x) >= 0.0;
    };
    const auto intersect = [](const Point2D &p1, const Point2D &p2, const Point2D &a, const Point2D &b) -> Point2D {
        const double dx1 = p2.x - p1.x, dy1 = p2.y - p1.y;
        const double dx2 = b.x - a.x, dy2 = b.y - a.y;
        const double denom = dx1 * dy2 - dy1 * dx2;
        if (std::abs(denom) < 1e-15) return p1;
        const double t = ((a.x - p1.x) * dy2 - (a.y - p1.y) * dx2) / denom;
        return {p1.x + t * dx1, p1.y + t * dy1};
    };
    std::vector<Point2D> poly {subject[0], subject[1], subject[2]};
    for (size_t i = 0; i < 3 && !poly.empty(); ++i) {
        const Point2D &a = targetCcw[i];
        const Point2D &b = targetCcw[(i + 1) % 3];
        std::vector<Point2D> next;
        Point2D prev = poly.back();
        for (const Point2D &curr : poly) {
            const bool currIn = inside(curr, a, b);
            const bool prevIn = inside(prev, a, b);
            if (currIn) {
                if (!prevIn) next.push_back(intersect(prev, curr, a, b));
                next.push_back(curr);
            } else if (prevIn) {
                next.push_back(intersect(prev, curr, a, b));
            }
            prev = curr;
        }
        poly = std::move(next);
    }
    return std::clamp(100.0 * polygonArea(poly) / targetArea, 0.0, 100.0);
}
} // namespace

MonitorProperties collectMonitorProperties(int directory, const QString &path)
{
    MonitorProperties result;
    const Report status = readReport(directory, "status", 64);
    if (status.state.state == ReadState::Available && status.bytes.trimmed() == "disconnected") return result;
    result.applicable = true;
    result.sources.insert("descriptor", path + "/edid: cached kernel descriptor; header, length and every block checksum checked. "
        "EDID 1.0–1.4 identity/input fields are decoded with optional libdisplay-info. Overrides, adapters or KVMs may supply this report.");
    result.sources.insert("modes", path + "/modes: cached kernel mode names, with duplicate names combined. "
        "These may include driver additions or restrictions; names do not distinguish refresh rates. Not a guaranteed capability list or active configuration.");
    if (status.state.state != ReadState::Available) {
        result.descriptor = status.state;
        result.sources["descriptor"] = path + "/status: connection status could not be read";
        result.values.insert("modes", status.state);
        return result;
    }
    if (status.bytes.trimmed() != "connected" && status.bytes.trimmed() != "unknown") {
        result.descriptor = failure(EINVAL);
        result.sources["descriptor"] = path + "/status: malformed connection status";
        result.values.insert("modes", result.descriptor);
        return result;
    }
    const Report edid = readReport(directory, "edid", DisplayIdentity::edidLimit);
    const Report modes = readReport(directory, "modes", 65536);
    const Report dpms = readReport(directory, "dpms", 64);
    // A monitor may be replaced without the connector directory changing identity.
    const Report afterEdid = readReport(directory, "edid", DisplayIdentity::edidLimit);
    const Report afterStatus = readReport(directory, "status", 64);
    if (afterStatus.state.state != ReadState::Available
        || (afterEdid.state.state != ReadState::Available && !sameReport(edid, afterEdid))) {
        result.descriptor = afterStatus.state.state != ReadState::Available ? afterStatus.state : afterEdid.state;
        result.values.insert("modes", result.descriptor);
        return result;
    }
    if (!sameReport(status, afterStatus) || !sameReport(edid, afterEdid)) {
        result.descriptor = failure(EAGAIN);
        result.values.insert("modes", result.descriptor);
        return result;
    }
    if (edid.state.state == ReadState::Available) decodeDescriptor(result, edid.bytes, path);
    else result.descriptor = edid.state;
    result.values.insert("modes", modeNames(modes));
    if (dpms.state.state == ReadState::Available) {
        const QString state = QString::fromUtf8(dpms.bytes).trimmed();
        if (!state.isEmpty()) {
            result.values.insert("dpms", available(state));
            result.sources.insert("dpms", path + "/dpms: kernel DRM connector DPMS power state");
        }
    }
    collectConnectorBacklight(result, path);
    return result;
}

QString monitorPixelsPerInch(const MonitorProperties &monitor)
{
    const Attribute size = monitor.values.value("size");
    const Attribute modes = monitor.values.value("modes");
    if (!monitor.applicable || monitor.descriptor.state != ReadState::Available
        || size.state != ReadState::Available || modes.state != ReadState::Available) return {};
    const QStringList dimensions = size.value.split(' ', Qt::SkipEmptyParts);
    if (dimensions.size() != 2) return {};
    bool validWidth = false, validHeight = false;
    const uint widthCm = dimensions[0].toUInt(&validWidth);
    const uint heightCm = dimensions[1].toUInt(&validHeight);
    if (!validWidth || !validHeight || !widthCm || !heightCm) return {};
    static const QRegularExpression resolution(QStringLiteral("^([1-9][0-9]*)x([1-9][0-9]*)(?:i)?$"));
    quint64 largestArea = 0;
    uint largestWidth = 0, largestHeight = 0;
    for (const QString &mode : modes.value.split('\n', Qt::SkipEmptyParts)) {
        const auto match = resolution.match(mode.trimmed());
        if (!match.hasMatch()) continue;
        const uint width = match.captured(1).toUInt(&validWidth);
        const uint height = match.captured(2).toUInt(&validHeight);
        if (!validWidth || !validHeight) continue;
        const quint64 area = static_cast<quint64>(width) * height;
        if (area > largestArea || (area == largestArea && width > largestWidth)) {
            largestArea = area;
            largestWidth = width;
            largestHeight = height;
        }
    }
    if (!largestArea) return {};
    // EDID dimensions are centimetres; one inch is exactly 2.54 cm.
    const double ppi = std::hypot(largestWidth, largestHeight) * 2.54 / std::hypot(widthCm, heightCm);
    return QString::number(std::llround(ppi));
}

bool monitorGamutCoverage(const MonitorChromaticity &chromaticity, MonitorGamutCoverage &coverage)
{
    if (!chromaticity.hasPrimaries
        || !validCoord(chromaticity.redX) || !validCoord(chromaticity.redY)
        || !validCoord(chromaticity.greenX) || !validCoord(chromaticity.greenY)
        || !validCoord(chromaticity.blueX) || !validCoord(chromaticity.blueY))
        return false;
    const std::array<Point2D, 3> monitor {{
        {chromaticity.redX, chromaticity.redY},
        {chromaticity.greenX, chromaticity.greenY},
        {chromaticity.blueX, chromaticity.blueY}
    }};
    if (polygonArea({monitor[0], monitor[1], monitor[2]}) <= 1e-6) return false;
    // Standard CIE 1931 xy primaries in counterclockwise (R, G, B) order.
    constexpr std::array<Point2D, 3> srgb {{{0.64, 0.33}, {0.30, 0.60}, {0.15, 0.06}}};
    constexpr std::array<Point2D, 3> dciP3 {{{0.68, 0.32}, {0.265, 0.69}, {0.15, 0.06}}};
    constexpr std::array<Point2D, 3> adobeRgb {{{0.64, 0.33}, {0.21, 0.71}, {0.15, 0.06}}};
    constexpr std::array<Point2D, 3> bt2020 {{{0.708, 0.292}, {0.170, 0.797}, {0.131, 0.046}}};
    coverage.srgb = triangleCoveragePercent(monitor, srgb);
    coverage.dciP3 = triangleCoveragePercent(monitor, dciP3);
    coverage.adobeRgb = triangleCoveragePercent(monitor, adobeRgb);
    coverage.bt2020 = triangleCoveragePercent(monitor, bt2020);
    return true;
}
