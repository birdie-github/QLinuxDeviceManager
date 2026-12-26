#include "collectors/devices/cameraproperties.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocale>
#include <cstdio>
#include <unistd.h>
#include <linux/videodev2.h>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QLocale::setDefault(QLocale::c());
    int failures = 0;
    const auto check = [&](bool ok, const char *message) {
        if (!ok) {
            std::fprintf(stderr, "FAIL: %s\n", message);
            ++failures;
        }
    };

    // Our own PID can never be our parent, even under a subreaper.
    check(runCameraQueryHelper(-1, {}, {}, getpid()) == 1,
          "Reject a mismatched launcher before querying hardware");

    // 1. V4L2 capability flag decoding.
    {
        const quint32 caps = V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_META_CAPTURE
            | V4L2_CAP_EXT_PIX_FORMAT | V4L2_CAP_STREAMING | V4L2_CAP_TOUCH | V4L2_CAP_DEVICE_CAPS;
        const QStringList decoded = formatV4l2Capabilities(caps);
        check(decoded == QStringList({QStringLiteral("Video Capture"),
                                      QStringLiteral("Metadata Capture"),
                                      QStringLiteral("Touch"),
                                      QStringLiteral("Extended Pixel Format"),
                                      QStringLiteral("Streaming")}),
              "V4L2 capability flags decoded in order without V4L2_CAP_DEVICE_CAPS");
        check(formatV4l2Capabilities(0).isEmpty(), "Zero capability mask yields empty list");
    }

    // 2. Driver version formatting.
    {
        check(formatV4l2Version((6U << 16) | (14U << 8) | 3U) == QStringLiteral("6.14.3"),
              "Kernel driver version decoded");
        check(formatV4l2Version(0).isEmpty(), "Zero driver version yields empty string");
    }

    // 3. Control categorization.
    {
        check(cameraControlCategory(V4L2_CID_FOCUS_AUTO) == QStringLiteral("optics"),
              "Autofocus categorized under optics");
        check(cameraControlCategory(V4L2_CID_ZOOM_ABSOLUTE) == QStringLiteral("optics"),
              "Zoom categorized under optics");
        check(cameraControlCategory(V4L2_CID_PAN_ABSOLUTE) == QStringLiteral("optics"),
              "Pan categorized under optics");
        check(cameraControlCategory(V4L2_CID_EXPOSURE_AUTO) == QStringLiteral("exposure"),
              "Auto Exposure categorized under exposure");
        check(cameraControlCategory(V4L2_CID_BACKLIGHT_COMPENSATION) == QStringLiteral("exposure"),
              "Backlight Compensation categorized under exposure");
        check(cameraControlCategory(V4L2_CID_POWER_LINE_FREQUENCY) == QStringLiteral("exposure"),
              "Power Line Frequency categorized under exposure");
        check(cameraControlCategory(V4L2_CID_BRIGHTNESS) == QStringLiteral("image"),
              "Brightness categorized under image");
        check(cameraControlCategory(V4L2_CID_WHITE_BALANCE_TEMPERATURE) == QStringLiteral("image"),
              "White Balance Temperature categorized under image");
        check(cameraControlCategory(V4L2_CID_PRIVACY) == QStringLiteral("hardware"),
              "Privacy shutter categorized under hardware");
        check(cameraControlCategory(V4L2_CTRL_CLASS_IMAGE_SOURCE | 0x901) == QStringLiteral("sensor"),
              "Image source class categorized under sensor");
        check(cameraControlCategory(V4L2_CID_PRIVATE_BASE + 1) == QStringLiteral("other"),
              "Driver-private control categorized under other");
    }

    // 4. Control display formatting.
    {
        const QJsonObject brightness {
            {"name", "Brightness"},
            {"type", static_cast<qint64>(V4L2_CTRL_TYPE_INTEGER)},
            {"min", -64}, {"max", 64}, {"flags", 0}
        };
        check(formatCameraControl(brightness) == QStringLiteral("Brightness (-64–64)"),
              "Integer control range formatted cleanly");

        const QJsonObject privacy {
            {"name", "Privacy"},
            {"type", static_cast<qint64>(V4L2_CTRL_TYPE_BOOLEAN)},
            {"flags", static_cast<qint64>(V4L2_CTRL_FLAG_READ_ONLY)}
        };
        check(formatCameraControl(privacy) == QStringLiteral("Privacy (read-only)"),
              "Read-only boolean control formatted with read-only tag");

        const QJsonObject autofocus {
            {"name", "Focus, Automatic Continuous"},
            {"type", static_cast<qint64>(V4L2_CTRL_TYPE_BOOLEAN)},
            {"flags", 0}
        };
        check(formatCameraControl(autofocus) == QStringLiteral("Focus, Automatic Continuous"),
              "Plain boolean control formatted cleanly");

        const QJsonObject powerLine {
            {"name", "Power Line Frequency"},
            {"type", static_cast<qint64>(V4L2_CTRL_TYPE_MENU)},
            {"menu", QJsonArray{"Disabled", "50 Hz", "60 Hz"}},
            {"flags", 0}
        };
        check(formatCameraControl(powerLine) == QStringLiteral("Power Line Frequency (Disabled, 50 Hz, 60 Hz)"),
              "Short menu control lists options inline");

        const QJsonObject longMenu {
            {"name", "Scene Mode"},
            {"type", static_cast<qint64>(V4L2_CTRL_TYPE_MENU)},
            {"menu", QJsonArray{"None", "Backlight", "Beach", "Candle", "Night", "Sports"}},
            {"flags", 0}
        };
        check(formatCameraControl(longMenu)
                  == QStringLiteral("Scene Mode (None, Backlight, Beach, Candle, … (6 options))"),
              "Long menu control truncates cleanly with total count");

        const QJsonObject bitmask {
            {"name", "3A Lock"},
            {"type", static_cast<qint64>(V4L2_CTRL_TYPE_BITMASK)},
            {"flags", static_cast<qint64>(V4L2_CTRL_FLAG_READ_ONLY)}
        };
        check(formatCameraControl(bitmask) == QStringLiteral("3A Lock (bitmask, read-only)"),
              "Bitmask read-only control formatted cleanly");
    }

    return failures ? 1 : 0;
}
