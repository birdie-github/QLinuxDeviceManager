#include "collectors/devices/graphics/gpuproperties.h"
#include "reports/valueformat.h"

#include <QCoreApplication>
#include <cstdio>
#include <unistd.h>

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

    // Our own PID can never be our parent, even under a subreaper.
    check(runGpuQueryHelper({}, {}, {}, getpid()) == 1,
          "Reject a mismatched launcher before querying hardware");

    for (const char *path : {"/dev/null", "/dev/dri/card0", "/dev/dri/../null",
                             "/dev/dri/renderD", "/dev/dri/renderD128/extra"})
        check(runGpuQueryHelper({}, QString::fromLatin1(path), {}, getppid()) == 1,
              "Reject non-render paths before loading drivers");

    // 1. Vulkan API version, device type, MSAA, and byte formatting.
    const quint32 vk14305 = (1u << 22) | (4u << 12) | 305u;
    check(formatVulkanApiVersion(vk14305) == QStringLiteral("1.4.305"),
          "Vulkan 1.4.305 version decoded");
    check(formatVulkanDeviceType(1) == QStringLiteral("Integrated GPU"),
          "Integrated GPU device type decoded");
    check(formatVulkanDeviceType(2) == QStringLiteral("Discrete GPU"),
          "Discrete GPU device type decoded");
    check(formatVulkanDeviceType(3) == QStringLiteral("Virtual GPU"),
          "Virtual GPU device type decoded");
    check(formatVulkanMsaa(0x1fu) == QStringLiteral("16× MSAA"),
          "Highest MSAA count decoded from bitmask");
    check(formatVulkanMsaa(0x01u).isEmpty(),
          "1x-only sample mask returns empty MSAA string");
    check(formatMemorySize(65536ULL) == QStringLiteral("64 KiB"),
          "64 KiB shared memory formatted cleanly");
    check(formatMemorySize(256ULL * 1024ULL * 1024ULL) == QStringLiteral("256 MiB"),
          "256 MiB BAR formatted cleanly");
    check(formatMemorySize(24ULL * 1024ULL * 1024ULL * 1024ULL).contains(QStringLiteral("GiB")),
          "24 GiB VRAM formatted in GiB");

    // 2. VA-API profile & entrypoint summarization.
    // Profile constants from <va/va.h>:
    //   H264Main=6, H264High=7, JPEGBaseline=12, HEVCMain=17, HEVCMain10=18,
    //   HEVCMain444_12=28, VP9Profile0=19, VP9Profile2=21, AV1Profile0=32,
    //   VVCMain10=37, VAProfileNone=-1
    // Entrypoints: VLD=1, EncSlice=6, EncPicture=7, EncSliceLP=8, VideoProc=10, Protected=14
    const QVector<QPair<int, QVector<int>>> sample {
        {-1, {10}},
        {6, {1, 6}},
        {7, {1, 8}},
        {12, {1, 7}},
        {17, {1, 6}},
        {18, {1, 8}},
        {28, {1}},
        {19, {1, 8}},
        {21, {1, 8}},
        {32, {1, 8}},
        {37, {1}},
        {35, {14}},
    };
    const GpuVaapiSummary va = summarizeVaapiProfiles(sample);
    check(va.videoProcessing, "VA-API VideoProc entrypoint detected");
    check(va.protectedContent, "VA-API ProtectedContent entrypoint detected");
    check(va.decodeCodecs == QStringList({
              QStringLiteral("AV1 (10-bit)"),
              QStringLiteral("VVC (10-bit)"),
              QStringLiteral("H.265 (HEVC) (12-bit, 4:4:4)"),
              QStringLiteral("H.264"),
              QStringLiteral("VP9 (10-bit)"),
              QStringLiteral("JPEG")}),
          "VA-API decode codecs grouped and summarized with max bit depth / chroma");
    check(va.encodeCodecs == QStringList({
              QStringLiteral("AV1 (10-bit)"),
              QStringLiteral("H.265 (HEVC) (10-bit)"),
              QStringLiteral("H.264"),
              QStringLiteral("VP9 (10-bit)"),
              QStringLiteral("JPEG")}),
          "VA-API encode codecs grouped across EncSlice / EncSliceLP / EncPicture");

    return failures ? 1 : 0;
}
