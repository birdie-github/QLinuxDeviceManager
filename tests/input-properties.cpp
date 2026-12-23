#include "collectors/devices/inputproperties.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <linux/input.h>
#include <unistd.h>

namespace {
bool writeTextFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size();
}
} // namespace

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

    // 1. Multi-word MSB-first bitmask parsing (64-bit and 32-bit words).
    QVector<quint64> words;
    check(parseInputBitmask(QStringLiteral("e520 10000 0 0 0 0"), words, 64),
          "64-bit multi-word touchpad key bitmask parses");
    check(words.size() == 6 && words[4] == 0x10000ULL && words[5] == 0xe520ULL,
          "MSB-first words are stored in LSB-first index order");
    check(inputBitSet(words, BTN_LEFT, 64), "BTN_LEFT (bit 272) decoded");
    check(inputBitSet(words, BTN_TOUCH, 64), "BTN_TOUCH (bit 330) decoded");
    check(inputBitSet(words, BTN_TOOL_QUINTTAP, 64), "BTN_TOOL_QUINTTAP (bit 328) decoded");
    check(!inputBitSet(words, BTN_RIGHT, 64), "Unset BTN_RIGHT is false");

    const InputKeyCapabilities touchpadKeys = decodeInputKeyCapabilities(words, 64);
    check(touchpadKeys.mouseButtons == QStringList({QStringLiteral("Left")}),
          "Touchpad mouse buttons decoded");
    check(touchpadKeys.touchGestures == QStringList({QStringLiteral("Touch")}),
          "Touchpad touch gesture decoded");
    check(touchpadKeys.maxFingers == 5, "Touchpad 5-finger tap decoded");

    // 32-bit word layout for the same BTN_LEFT (bit 272 = word 8, offset 16).
    QVector<quint64> words32;
    check(parseInputBitmask(QStringLiteral("10000 0 0 0 0 0 0 0 0"), words32, 32),
          "32-bit multi-word bitmask parses");
    check(inputBitSet(words32, BTN_LEFT, 32), "BTN_LEFT decoded with 32-bit word stride");
    check(!parseInputBitmask(QStringLiteral("100000000"), words32, 32),
          "32-bit parser rejects >8 hex digit token");
    check(!parseInputBitmask(QStringLiteral("nothex"), words, 64),
          "Non-hex bitmask rejected");
    check(!parseInputBitmask(QString(), words, 64), "Empty bitmask rejected");

    // 2. Touchpad properties, ev, abs (including multi-touch), and msc.
    check(parseInputBitmask(QStringLiteral("5"), words, 64), "Properties mask parses");
    check(inputPropertyNames(words, 64)
              == QStringList({QStringLiteral("Pointer"), QStringLiteral("Clickpad (Buttonpad)")}),
          "Touchpad properties decoded");

    check(parseInputBitmask(QStringLiteral("1b"), words, 64), "Event mask parses");
    check(inputEventTypeNames(words, 64)
              == QStringList({QStringLiteral("Keys / Buttons"), QStringLiteral("Absolute axes"),
                              QStringLiteral("Misc")}),
          "Touchpad event types decoded without EV_SYN");

    check(parseInputBitmask(QStringLiteral("2e0800000000003"), words, 64), "ABS mask parses");
    const InputAbsCapabilities abs = decodeInputAbsCapabilities(words, 64);
    check(abs.axes == QStringList({QStringLiteral("X"), QStringLiteral("Y")}),
          "Standard ABS axes decoded");
    check(abs.multiTouchAxes
              == QStringList({QStringLiteral("Slot"), QStringLiteral("Position X"),
                              QStringLiteral("Position Y"), QStringLiteral("Tool type"),
                              QStringLiteral("Tracking ID")}),
          "Multi-touch ABS axes decoded");

    // 3. Keyboard LEDs, special keys (Power Button), and switches.
    check(parseInputBitmask(QStringLiteral("7"), words, 64), "LED mask parses");
    check(inputLedNames(words, 64)
              == QStringList({QStringLiteral("Num Lock"), QStringLiteral("Caps Lock"),
                              QStringLiteral("Scroll Lock")}),
          "Keyboard LEDs decoded");

    check(parseInputBitmask(QStringLiteral("8000 10000000000000 0"), words, 64),
          "Power button key mask parses");
    const InputKeyCapabilities powerKeys = decodeInputKeyCapabilities(words, 64);
    check(!powerKeys.hasAlphaKeys && powerKeys.specialKeys
              == QStringList({QStringLiteral("Power"), QStringLiteral("Wake Up")}),
          "Power Button special keys decoded");

    // Intel HID 5 button array: Volume Down/Up, Power, Super, KEY_UNKNOWN (ignored), Rotate Lock (0x231).
    check(parseInputBitmask(QStringLiteral("2000000000000 0 0 0 0 1000000000000 0 201c000000000000 0"), words, 64),
          "5-button array key mask parses");
    const InputKeyCapabilities arrayKeys = decodeInputKeyCapabilities(words, 64);
    check(!arrayKeys.hasAlphaKeys && arrayKeys.keyboardKeys == 5
              && arrayKeys.specialKeys
                     == QStringList({QStringLiteral("Super"), QStringLiteral("Volume Down"),
                                     QStringLiteral("Volume Up"), QStringLiteral("Power"),
                                     QStringLiteral("Rotate Lock")}),
          "5-button array decodes all 5 keys including high-numbered Rotate Lock and ignores KEY_UNKNOWN");

    check(parseInputBitmask(QStringLiteral("1"), words, 64), "Lid switch mask parses");
    check(inputSwitchNames(words, 64) == QStringList({QStringLiteral("Lid")}),
          "Lid switch decoded");

    // 4. Bus type names.
    check(inputBusTypeName(BUS_USB) == QStringLiteral("USB"), "BUS_USB decoded");
    check(inputBusTypeName(BUS_BLUETOOTH) == QStringLiteral("Bluetooth"), "BUS_BLUETOOTH decoded");
    check(inputBusTypeName(BUS_I2C) == QStringLiteral("I2C"), "BUS_I2C decoded");
    check(inputBusTypeName(BUS_I8042) == QStringLiteral("PS/2 (i8042)"), "BUS_I8042 decoded");
    check(inputBusTypeName(0xffffU).isEmpty(), "Unknown bus type returns empty");

    // 5. End-to-end sysfs directory collection.
    QTemporaryDir temp;
    check(temp.isValid(), "Temporary directory created");
    if (temp.isValid()) {
        const QString root = temp.path() + QStringLiteral("/input7");
        QDir().mkpath(root + QStringLiteral("/id"));
        QDir().mkpath(root + QStringLiteral("/capabilities"));
        QDir().mkpath(root + QStringLiteral("/event10"));
        QDir().mkpath(root + QStringLiteral("/event2"));
        QDir().mkpath(root + QStringLiteral("/mouse0"));
        QDir().mkpath(root + QStringLiteral("/power"));

        writeTextFile(root + QStringLiteral("/id/bustype"), "0018\n");
        writeTextFile(root + QStringLiteral("/id/vendor"), "06cb\n");
        writeTextFile(root + QStringLiteral("/id/product"), "cfc6\n");
        writeTextFile(root + QStringLiteral("/id/version"), "0100\n");
        writeTextFile(root + QStringLiteral("/phys"), "i2c-SYNA3517:00\n");
        writeTextFile(root + QStringLiteral("/uniq"), "\n");
        writeTextFile(root + QStringLiteral("/properties"), "5\n");
        writeTextFile(root + QStringLiteral("/capabilities/ev"), "1b\n");
        writeTextFile(root + QStringLiteral("/capabilities/key"), "e520 10000 0 0 0 0\n");
        writeTextFile(root + QStringLiteral("/capabilities/abs"), "2e0800000000003\n");
        writeTextFile(root + QStringLiteral("/capabilities/rel"), "0\n");
        writeTextFile(root + QStringLiteral("/capabilities/msc"), "20\n");
        writeTextFile(root + QStringLiteral("/capabilities/led"), "0\n");
        writeTextFile(root + QStringLiteral("/capabilities/snd"), "0\n");
        writeTextFile(root + QStringLiteral("/capabilities/ff"), "0\n");
        writeTextFile(root + QStringLiteral("/capabilities/sw"), "0\n");

        Device d;
        d.path = root;
        d.subsystem = QStringLiteral("input");
        d.sysname = QStringLiteral("input7");

        const int fd = open(QFile::encodeName(root).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        check(fd >= 0, "Opened synthetic input sysfs directory");
        if (fd >= 0) {
            const InputProperties props = collectInputProperties(fd, d);
            close(fd);
            check(props.applicable, "collectInputProperties marks inputN applicable");
            check(props.bustype.state == ReadState::Available && props.bustype.value == QStringLiteral("0018"),
                  "Collected bustype");
            check(props.vendor.value == QStringLiteral("06cb") && props.product.value == QStringLiteral("cfc6"),
                  "Collected vendor/product");
            check(props.version.value == QStringLiteral("0100") && props.properties.value == QStringLiteral("5"),
                  "Grouped reads preserve the ID version and root property bitmap");
            check(props.phys.value == QStringLiteral("i2c-SYNA3517:00"), "Collected phys");
            check(props.sources.value("vendor") == root + "/id/vendor"
                      && props.sources.value("phys") == root + "/phys"
                      && props.sources.value("cap/ev") == root + "/capabilities/ev",
                  "Identity, root and capability sources match their sysfs paths");
            check(props.uniq.state == ReadState::Available && props.uniq.value.isEmpty(),
                  "An empty readable identifier is distinct from a missing one");
            check(props.handlers
                      == QStringList({QStringLiteral("event2"), QStringLiteral("event10"),
                                      QStringLiteral("mouse0")}),
                  "Collected and naturally sorted kernel handlers without non-handler dirs");
        }

        QDir dir(root);
        check(dir.rename("id", "old-id") && dir.rename("capabilities", "old-capabilities"),
              "Moved synthetic directories out of the collector's view");
        const int missingFd = open(QFile::encodeName(root).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        check(missingFd >= 0, "Reopened input fixture");
        if (missingFd >= 0) {
            const auto missing = collectInputProperties(missingFd, d);
            close(missingFd);
            for (const auto &id : {missing.bustype, missing.vendor, missing.product, missing.version})
                check(id.state == ReadState::Unavailable && id.error == ENOENT, "Missing ID directory");
            check(missing.capabilities.size() == 9, "Missing capabilities retain every expected key");
            for (const auto &cap : missing.capabilities)
                check(cap.state == ReadState::Unavailable && cap.error == ENOENT, "Missing capability directory");
            check(missing.phys.state == ReadState::Available && missing.sources.value("cap/key") == root + "/capabilities/key",
                  "Missing directories preserve provenance and independent root reads");
        }

        // Event child node (event4) must not be marked applicable.
        Device ev;
        ev.path = root + QStringLiteral("/event2");
        ev.subsystem = QStringLiteral("input");
        ev.sysname = QStringLiteral("event2");
        const int evFd = open(QFile::encodeName(ev.path).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (evFd >= 0) {
            const InputProperties evProps = collectInputProperties(evFd, ev);
            close(evFd);
            check(!evProps.applicable, "eventN child node is not applicable");
        }
    }

    return failures ? 1 : 0;
}
