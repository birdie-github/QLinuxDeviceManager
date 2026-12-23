#pragma once

#include "core/attribute.h"
#include <QHash>
#include <QStringList>
#include <QVector>
#include <optional>

struct MonitorTiming {
    enum class Origin { BaseDetailed, CtaDetailed, CtaVideo, CtaVideo420Only };
    Origin origin;
    int width = 0;
    int height = 0;
    double refreshHz = 0; // Field rate for interlaced video.
    bool interlaced = false;
    bool preferred = false;
    bool native = false;
    int vic = 0;
};

struct MonitorChromaticity {
    bool hasPrimaries = false;
    bool hasWhitePoint = false;
    double redX = 0, redY = 0;
    double greenX = 0, greenY = 0;
    double blueX = 0, blueY = 0;
    double whiteX = 0, whiteY = 0;
};

struct MonitorGamutCoverage {
    double srgb = 0;
    double dciP3 = 0;
    double adobeRgb = 0;
    double bt2020 = 0;
};

struct MonitorAudioFormat {
    QString codec;
    int maxChannels = 0;
    QStringList sampleRates; // kHz strings, e.g. "44.1", "48", "192".
    QStringList bitDepths;   // L-PCM sample sizes in bits, e.g. "16", "20", "24".
    int maxBitrateKbs = 0;
    bool atmos = false;
};

struct MonitorAudio {
    bool basicAudio = false;
    QStringList speakers; // Canonical CTA-861 speaker labels.
    QVector<MonitorAudioFormat> formats;
    bool truncated = false;
};

struct MonitorHdr {
    bool hasStaticMetadata = false;
    bool sdr = false;
    bool traditionalHdr = false;
    bool pq = false;
    bool hlg = false;
    bool hdr10Plus = false;
    int hdr10PlusPeakNits = 0;
    bool dolbyVision = false;
    int dolbyVisionVersion = -1;
    bool dolbyVisionLowLatency = false;
    double maxLuminance = 0;
    double maxFrameAvgLuminance = 0;
    double minLuminance = 0;
};

struct MonitorHdmiCaps {
    bool present = false;
    int vrrMinHz = 0;
    int vrrMaxHz = 0;
    bool allm = false;
    bool qms = false;
    bool fva = false;
    int maxFrlGbps = 0;
    int maxTmdsMhz = 0;
    bool dsc = false;
    bool dsc10bpc = false;
    bool dsc12bpc = false;
};

struct MonitorBacklight {
    bool present = false;
    QString name;
    QString type;
    qint64 brightness = -1;
    qint64 maxBrightness = -1;
    QString source;
};

// Cached hardware reports from this DRM connector, separate from session settings.
struct MonitorProperties {
    bool applicable = false;
    Attribute descriptor;
    QVector<MonitorTiming> timings;
    bool timingsTruncated = false;
    MonitorChromaticity chromaticity;
    MonitorHdr hdr;
    MonitorHdmiCaps hdmi;
    MonitorAudio audio;
    MonitorBacklight backlight;
    QHash<QString, Attribute> values;
    QHash<QString, QString> sources;
};

// Explicit Properties snapshots only. The caller owns the selected connector fd.
MonitorProperties collectMonitorProperties(int directory, const QString &path);
struct MonitorGeometry {
    uint widthCm, heightCm;
    double diagonalInches;
    std::optional<qint64> pixelsPerInch;
};
// Physical size survives missing modes. PPI uses the mode with the most pixels.
std::optional<MonitorGeometry> monitorGeometry(const MonitorProperties &monitor);
// CIE 1931 xy triangle intersection coverage (0..100%) from reported primaries.
// Returns false when primaries are absent or degenerate.
bool monitorGamutCoverage(const MonitorChromaticity &chromaticity, MonitorGamutCoverage &coverage);
