#include "inputproperties.h"
#include "directoryscan.h"
#include "naturalsort.h"
#include "propertyreadhelpers.h"

#include <QThread>
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <linux/input.h>

using namespace PropertyRead;

namespace {
struct CodeName {
    int code;
    const char *name;
};

QStringList decodeFlags(const QVector<quint64> &words, int bitsPerWord,
                        const CodeName *table, std::size_t count)
{
    QStringList result;
    for (std::size_t i = 0; i < count; ++i) {
        if (inputBitSet(words, table[i].code, bitsPerWord))
            result.append(QString::fromLatin1(table[i].name));
    }
    return result;
}

template <std::size_t N>
QStringList decodeFlags(const QVector<quint64> &words, int bitsPerWord,
                        const CodeName (&table)[N])
{
    return decodeFlags(words, bitsPerWord, table, N);
}

bool isHandlerName(const QString &name)
{
    for (const QLatin1String prefix : {QLatin1String("event"), QLatin1String("mouse"),
                                       QLatin1String("js"), QLatin1String("kbd"), QLatin1String("ts")}) {
        if (!name.startsWith(prefix) || name.size() <= prefix.size()) continue;
        bool allDigits = true;
        for (qsizetype i = prefix.size(); i < name.size(); ++i) {
            if (!name.at(i).isDigit()) { allDigits = false; break; }
        }
        if (allDigits) return true;
    }
    return false;
}
bool isButtonCode(int code)
{
    return (code >= 0x100 && code <= 0x15f)
        || (code >= 0x220 && code <= 0x227)
        || (code >= 0x2c0 && code <= 0x2ef);
}
} // namespace

InputProperties collectInputProperties(int fd, const Device &device)
{
    InputProperties result;
    if (device.subsystem != QLatin1String("input") || !device.sysname.startsWith(QLatin1String("input")))
        return result;
    result.applicable = true;

    Descriptor idDir(openat(fd, "id", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (idDir.fd >= 0) {
        result.bustype = readText(idDir.fd, "bustype");
        result.vendor = readText(idDir.fd, "vendor");
        result.product = readText(idDir.fd, "product");
        result.version = readText(idDir.fd, "version");
    } else {
        const Attribute err = failure(errno);
        result.bustype = result.vendor = result.product = result.version = err;
    }
    result.sources.insert(QStringLiteral("bustype"), device.path + QStringLiteral("/id/bustype"));
    result.sources.insert(QStringLiteral("vendor"), device.path + QStringLiteral("/id/vendor"));
    result.sources.insert(QStringLiteral("product"), device.path + QStringLiteral("/id/product"));
    result.sources.insert(QStringLiteral("version"), device.path + QStringLiteral("/id/version"));

    result.phys = readText(fd, "phys");
    result.sources.insert(QStringLiteral("phys"), device.path + QStringLiteral("/phys"));
    result.uniq = readText(fd, "uniq");
    result.sources.insert(QStringLiteral("uniq"), device.path + QStringLiteral("/uniq"));
    result.properties = readText(fd, "properties");
    result.sources.insert(QStringLiteral("properties"), device.path + QStringLiteral("/properties"));

    static constexpr const char *kCapKeys[] = {"ev", "key", "rel", "abs", "msc", "led", "snd", "ff", "sw"};
    Descriptor capDir(openat(fd, "capabilities", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    for (const char *key : kCapKeys) {
        if (QThread::currentThread()->isInterruptionRequested()) break;
        const QString name = QLatin1String(key);
        const QString source = device.path + QStringLiteral("/capabilities/") + name;
        result.sources.insert(QStringLiteral("cap/") + name, source);
        if (capDir.fd >= 0) result.capabilities.insert(name, readText(capDir.fd, key));
        else result.capabilities.insert(name, failure(errno));
    }

    const DirectoryNames entries = boundedDirectoryNames(device.path, 64);
    if (!entries.error) {
        for (const QString &name : entries.names) {
            if (isHandlerName(name)) result.handlers.append(name);
        }
        std::sort(result.handlers.begin(), result.handlers.end(),
                  [](const QString &a, const QString &b) { return naturalCompare(a, b) < 0; });
        result.sources.insert(QStringLiteral("handlers"), device.path);
    }

    return result;
}

bool parseInputBitmask(const QString &raw, QVector<quint64> &words, int bitsPerWord)
{
    words.clear();
    if (bitsPerWord != 32 && bitsPerWord != 64) return false;
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty()) return false;
    const QStringList tokens = trimmed.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (tokens.isEmpty() || tokens.size() > 64) return false;

    const int maxHexDigits = bitsPerWord / 4;
    words.resize(tokens.size());
    // Linux sysfs prints MSB word first, LSB word last.
    for (qsizetype i = 0; i < tokens.size(); ++i) {
        const QString &token = tokens.at(i);
        if (token.size() > maxHexDigits) { words.clear(); return false; }
        bool ok = false;
        const quint64 value = token.toULongLong(&ok, 16);
        if (!ok) { words.clear(); return false; }
        if (bitsPerWord == 32 && value > 0xffffffffULL) { words.clear(); return false; }
        words[tokens.size() - 1 - i] = value;
    }
    return true;
}

bool inputBitSet(const QVector<quint64> &words, int bit, int bitsPerWord)
{
    if (bit < 0 || (bitsPerWord != 32 && bitsPerWord != 64)) return false;
    const qsizetype wordIndex = bit / bitsPerWord;
    if (wordIndex >= words.size()) return false;
    const int offset = bit % bitsPerWord;
    return (words.at(wordIndex) & (quint64{1} << offset)) != 0;
}

int inputBitCount(const QVector<quint64> &words)
{
    int count = 0;
    for (quint64 word : words) {
        while (word) {
            word &= word - 1;
            ++count;
        }
    }
    return count;
}

QString inputBusTypeName(unsigned int busType)
{
    switch (busType) {
    case BUS_PCI: return QStringLiteral("PCI");
    case BUS_ISAPNP: return QStringLiteral("ISA PnP");
    case BUS_USB: return QStringLiteral("USB");
    case BUS_HIL: return QStringLiteral("HIL");
    case BUS_BLUETOOTH: return QStringLiteral("Bluetooth");
    case BUS_VIRTUAL: return QStringLiteral("Virtual");
    case BUS_ISA: return QStringLiteral("ISA");
    case BUS_I8042: return QStringLiteral("PS/2 (i8042)");
    case BUS_XTKBD: return QStringLiteral("XT Keyboard");
    case BUS_RS232: return QStringLiteral("RS-232 Serial");
    case BUS_GAMEPORT: return QStringLiteral("Gameport");
    case BUS_PARPORT: return QStringLiteral("Parallel Port");
    case BUS_AMIGA: return QStringLiteral("Amiga");
    case BUS_ADB: return QStringLiteral("ADB");
    case BUS_I2C: return QStringLiteral("I2C");
    case BUS_HOST: return QStringLiteral("Host / Platform");
    case BUS_GSC: return QStringLiteral("GSC");
    case BUS_ATARI: return QStringLiteral("Atari");
    case BUS_SPI: return QStringLiteral("SPI");
#ifdef BUS_RMI
    case BUS_RMI: return QStringLiteral("RMI");
#endif
#ifdef BUS_CEC
    case BUS_CEC: return QStringLiteral("HDMI-CEC");
#endif
#ifdef BUS_INTEL_ISHTP
    case BUS_INTEL_ISHTP: return QStringLiteral("Intel ISHTP");
#endif
#ifdef BUS_AMD_SFH
    case BUS_AMD_SFH: return QStringLiteral("AMD SFH");
#endif
    default: return {};
    }
}

QStringList inputPropertyNames(const QVector<quint64> &words, int bitsPerWord)
{
    static constexpr CodeName kProps[] = {
        {INPUT_PROP_POINTER, "Pointer"},
        {INPUT_PROP_DIRECT, "Direct (Touchscreen)"},
        {INPUT_PROP_BUTTONPAD, "Clickpad (Buttonpad)"},
        {INPUT_PROP_SEMI_MT, "Semi-multi-touch"},
#ifdef INPUT_PROP_TOPBUTTONPAD
        {INPUT_PROP_TOPBUTTONPAD, "Top buttonpad"},
#endif
#ifdef INPUT_PROP_POINTING_STICK
        {INPUT_PROP_POINTING_STICK, "Pointing stick"},
#endif
#ifdef INPUT_PROP_ACCELEROMETER
        {INPUT_PROP_ACCELEROMETER, "Accelerometer"},
#endif
    };
    return decodeFlags(words, bitsPerWord, kProps);
}

QStringList inputEventTypeNames(const QVector<quint64> &words, int bitsPerWord)
{
    // Omit EV_SYN (bit 0) since it is framing common to every input device.
    static constexpr CodeName kEvents[] = {
        {EV_KEY, "Keys / Buttons"},
        {EV_REL, "Relative axes"},
        {EV_ABS, "Absolute axes"},
        {EV_SW, "Switches"},
        {EV_LED, "LEDs"},
        {EV_REP, "Auto-repeat"},
        {EV_FF, "Force feedback"},
        {EV_SND, "Sound"},
        {EV_MSC, "Misc"},
        {EV_PWR, "Power"},
        {EV_FF_STATUS, "Force feedback status"},
    };
    return decodeFlags(words, bitsPerWord, kEvents);
}

InputKeyCapabilities decodeInputKeyCapabilities(const QVector<quint64> &words, int bitsPerWord)
{
    InputKeyCapabilities result;
    result.totalKeys = inputBitCount(words);
    if (inputBitSet(words, KEY_UNKNOWN, bitsPerWord)) --result.totalKeys;
    if (result.totalKeys <= 0) {
        result.totalKeys = 0;
        return result;
    }

    // Count non-button KEY_* codes across the full range (1..KEY_MAX),
    // ignoring KEY_UNKNOWN (0xF0, driver placeholder for unmapped scancodes).
    const int maxBit = qMin(KEY_MAX, static_cast<int>(words.size()) * bitsPerWord - 1);
    for (int code = KEY_ESC; code <= maxBit; ++code) {
        if (code == KEY_UNKNOWN || isButtonCode(code)) continue;
        if (inputBitSet(words, code, bitsPerWord)) ++result.keyboardKeys;
    }
    int alphaCount = 0;
    for (const int code : {KEY_Q, KEY_W, KEY_E, KEY_R, KEY_T, KEY_Y,
                           KEY_A, KEY_S, KEY_D, KEY_F, KEY_G, KEY_H}) {
        if (inputBitSet(words, code, bitsPerWord)) ++alphaCount;
    }
    result.hasAlphaKeys = alphaCount >= 8;

    static constexpr CodeName kMouseButtons[] = {
        {BTN_LEFT, "Left"},
        {BTN_RIGHT, "Right"},
        {BTN_MIDDLE, "Middle"},
        {BTN_SIDE, "Side"},
        {BTN_EXTRA, "Extra"},
        {BTN_FORWARD, "Forward"},
        {BTN_BACK, "Back"},
        {BTN_TASK, "Task"},
    };
    result.mouseButtons = decodeFlags(words, bitsPerWord, kMouseButtons);

    static constexpr CodeName kTouchTools[] = {
        {BTN_TOUCH, "Touch"},
        {BTN_TOOL_PEN, "Pen"},
        {BTN_TOOL_RUBBER, "Eraser"},
        {BTN_TOOL_BRUSH, "Brush"},
        {BTN_TOOL_PENCIL, "Pencil"},
        {BTN_TOOL_AIRBRUSH, "Airbrush"},
        {BTN_TOOL_MOUSE, "Mouse tool"},
        {BTN_TOOL_LENS, "Lens"},
        {BTN_STYLUS, "Stylus"},
        {BTN_STYLUS2, "Stylus 2"},
#ifdef BTN_STYLUS3
        {BTN_STYLUS3, "Stylus 3"},
#endif
    };
    result.touchGestures = decodeFlags(words, bitsPerWord, kTouchTools);

    if (inputBitSet(words, BTN_TOOL_QUINTTAP, bitsPerWord)) result.maxFingers = 5;
    else if (inputBitSet(words, BTN_TOOL_QUADTAP, bitsPerWord)) result.maxFingers = 4;
    else if (inputBitSet(words, BTN_TOOL_TRIPLETAP, bitsPerWord)) result.maxFingers = 3;
    else if (inputBitSet(words, BTN_TOOL_DOUBLETAP, bitsPerWord)) result.maxFingers = 2;
    else if (inputBitSet(words, BTN_TOOL_FINGER, bitsPerWord)) result.maxFingers = 1;

    static constexpr CodeName kGamepadButtons[] = {
        {BTN_SOUTH, "A / South"},
        {BTN_EAST, "B / East"},
        {BTN_NORTH, "X / North"},
        {BTN_WEST, "Y / West"},
        {BTN_TL, "LB"},
        {BTN_TR, "RB"},
        {BTN_TL2, "LT"},
        {BTN_TR2, "RT"},
        {BTN_SELECT, "Select"},
        {BTN_START, "Start"},
        {BTN_MODE, "Mode"},
        {BTN_THUMBL, "L3"},
        {BTN_THUMBR, "R3"},
#ifdef BTN_DPAD_UP
        {BTN_DPAD_UP, "D-Pad"},
#endif
    };
    result.gamepadButtons = decodeFlags(words, bitsPerWord, kGamepadButtons);

    for (int code = BTN_TRIGGER; code <= BTN_DEAD; ++code) {
        if (inputBitSet(words, code, bitsPerWord)) {
            result.hasJoystickButtons = true;
            break;
        }
    }

    // For non-keyboard devices with a compact set of dedicated keys (Power Button,
    // Video Bus, ACPI/WMI hotkeys, media controllers, button arrays).
    if (!result.hasAlphaKeys && result.keyboardKeys > 0 && result.keyboardKeys <= 24) {
        static constexpr CodeName kSpecialKeys[] = {
            {KEY_ESC, "Esc"},
            {KEY_TAB, "Tab"},
            {KEY_ENTER, "Enter"},
            {KEY_SPACE, "Space"},
            {KEY_BACKSPACE, "Backspace"},
            {KEY_CAPSLOCK, "Caps Lock"},
            {KEY_NUMLOCK, "Num Lock"},
            {KEY_SCROLLLOCK, "Scroll Lock"},
            {KEY_LEFTCTRL, "Left Ctrl"},
            {KEY_RIGHTCTRL, "Right Ctrl"},
            {KEY_LEFTSHIFT, "Left Shift"},
            {KEY_RIGHTSHIFT, "Right Shift"},
            {KEY_LEFTALT, "Left Alt"},
            {KEY_RIGHTALT, "Right Alt"},
            {KEY_LEFTMETA, "Super"},
            {KEY_RIGHTMETA, "Right Super"},
            {KEY_HOME, "Home"},
            {KEY_UP, "Up"},
            {KEY_PAGEUP, "Page Up"},
            {KEY_LEFT, "Left"},
            {KEY_RIGHT, "Right"},
            {KEY_END, "End"},
            {KEY_DOWN, "Down"},
            {KEY_PAGEDOWN, "Page Down"},
            {KEY_INSERT, "Insert"},
            {KEY_DELETE, "Delete"},
            {KEY_MUTE, "Mute"},
            {KEY_VOLUMEDOWN, "Volume Down"},
            {KEY_VOLUMEUP, "Volume Up"},
            {KEY_POWER, "Power"},
            {KEY_PAUSE, "Pause"},
            {KEY_SYSRQ, "Print Screen"},
            {KEY_COMPOSE, "Menu"},
            {KEY_STOP, "Stop"},
            {KEY_HELP, "Help"},
            {KEY_CALC, "Calculator"},
            {KEY_SETUP, "Setup"},
            {KEY_SLEEP, "Sleep"},
            {KEY_WAKEUP, "Wake Up"},
            {KEY_FILE, "Files"},
            {KEY_WWW, "Browser"},
            {KEY_SCREENLOCK, "Screen Lock"},
            {KEY_MAIL, "Mail"},
            {KEY_BOOKMARKS, "Bookmarks"},
            {KEY_COMPUTER, "Computer"},
            {KEY_BACK, "Back"},
            {KEY_FORWARD, "Forward"},
            {KEY_EJECTCD, "Eject"},
            {KEY_NEXTSONG, "Next Track"},
            {KEY_PLAYPAUSE, "Play/Pause"},
            {KEY_PREVIOUSSONG, "Previous Track"},
            {KEY_STOPCD, "Stop"},
            {KEY_RECORD, "Record"},
            {KEY_REWIND, "Rewind"},
            {KEY_PHONE, "Phone"},
            {KEY_CONFIG, "Settings"},
            {KEY_HOMEPAGE, "Homepage"},
            {KEY_REFRESH, "Refresh"},
            {KEY_PLAYCD, "Play"},
            {KEY_PAUSECD, "Pause"},
            {KEY_PROG1, "Prog 1"},
            {KEY_PROG2, "Prog 2"},
            {KEY_PROG3, "Prog 3"},
            {KEY_PROG4, "Prog 4"},
            {KEY_DASHBOARD, "Dashboard"},
            {KEY_SUSPEND, "Suspend"},
            {KEY_PLAY, "Play"},
            {KEY_FASTFORWARD, "Fast Forward"},
            {KEY_PRINT, "Print"},
            {KEY_CAMERA, "Camera"},
            {KEY_CHAT, "Chat"},
            {KEY_SEARCH, "Search"},
            {KEY_BRIGHTNESSDOWN, "Brightness Down"},
            {KEY_BRIGHTNESSUP, "Brightness Up"},
            {KEY_MEDIA, "Media"},
            {KEY_SWITCHVIDEOMODE, "Display Switch"},
            {KEY_KBDILLUMTOGGLE, "Keyboard Backlight Toggle"},
            {KEY_KBDILLUMDOWN, "Keyboard Backlight Down"},
            {KEY_KBDILLUMUP, "Keyboard Backlight Up"},
            {KEY_BATTERY, "Battery"},
            {KEY_BLUETOOTH, "Bluetooth"},
            {KEY_WLAN, "Wireless"},
            {KEY_VIDEO_NEXT, "Video Next"},
            {KEY_VIDEO_PREV, "Video Previous"},
            {KEY_BRIGHTNESS_CYCLE, "Brightness Cycle"},
            {KEY_BRIGHTNESS_AUTO, "Auto Brightness"},
            {KEY_DISPLAY_OFF, "Display Off"},
            {KEY_WWAN, "WWAN"},
            {KEY_RFKILL, "RF Kill"},
            {KEY_MICMUTE, "Mic Mute"},
            {KEY_OK, "OK"},
            {KEY_INFO, "Info"},
            {KEY_ZOOM, "Zoom"},
            {KEY_CALENDAR, "Calendar"},
            {KEY_CHANNELUP, "Channel Up"},
            {KEY_CHANNELDOWN, "Channel Down"},
            {KEY_FN, "Fn"},
            {KEY_FN_ESC, "Fn+Esc"},
            {KEY_TOUCHPAD_TOGGLE, "Touchpad Toggle"},
            {KEY_TOUCHPAD_ON, "Touchpad On"},
            {KEY_TOUCHPAD_OFF, "Touchpad Off"},
#ifdef KEY_ROTATE_DISPLAY
            {KEY_ROTATE_DISPLAY, "Rotate Display"},
#endif
#ifdef KEY_ROTATE_LOCK_TOGGLE
            {KEY_ROTATE_LOCK_TOGGLE, "Rotate Lock"},
#endif
#ifdef KEY_VOICECOMMAND
            {KEY_VOICECOMMAND, "Voice Command"},
#endif
#ifdef KEY_ASSISTANT
            {KEY_ASSISTANT, "Assistant"},
#endif
#ifdef KEY_NOTIFICATION_CENTER
            {KEY_NOTIFICATION_CENTER, "Notifications"},
#endif
#ifdef KEY_PICKUP_PHONE
            {KEY_PICKUP_PHONE, "Answer Call"},
#endif
#ifdef KEY_HANGUP_PHONE
            {KEY_HANGUP_PHONE, "Hang Up"},
#endif
#ifdef KEY_PRIVACY_SCREEN_TOGGLE
            {KEY_PRIVACY_SCREEN_TOGGLE, "Privacy Screen"},
#endif
#ifdef KEY_ALL_APPLICATIONS
            {KEY_ALL_APPLICATIONS, "Overview"},
#endif
#ifdef KEY_DICTATE
            {KEY_DICTATE, "Dictate"},
#endif
#ifdef KEY_CAMERA_ACCESS_TOGGLE
            {KEY_CAMERA_ACCESS_TOGGLE, "Camera Privacy Toggle"},
#endif
#ifdef KEY_PERFORMANCE
            {KEY_PERFORMANCE, "Performance Mode"},
#endif
        };
        int matched = 0;
        for (const CodeName &entry : kSpecialKeys) {
            if (!inputBitSet(words, entry.code, bitsPerWord)) continue;
            ++matched;
            const QString label = QString::fromLatin1(entry.name);
            if (!result.specialKeys.contains(label)) result.specialKeys.append(label);
        }
        result.unnamedKeyboardKeys = qMax(0, result.keyboardKeys - matched);
    }

    return result;
}

QStringList inputRelAxisNames(const QVector<quint64> &words, int bitsPerWord)
{
    static constexpr CodeName kRel[] = {
        {REL_X, "X"},
        {REL_Y, "Y"},
        {REL_Z, "Z"},
        {REL_RX, "RX"},
        {REL_RY, "RY"},
        {REL_RZ, "RZ"},
        {REL_HWHEEL, "Horizontal wheel"},
        {REL_DIAL, "Dial"},
        {REL_WHEEL, "Wheel"},
        {REL_MISC, "Misc"},
#ifdef REL_WHEEL_HI_RES
        {REL_WHEEL_HI_RES, "Hi-Res wheel"},
#endif
#ifdef REL_HWHEEL_HI_RES
        {REL_HWHEEL_HI_RES, "Hi-Res horizontal wheel"},
#endif
    };
    return decodeFlags(words, bitsPerWord, kRel);
}

InputAbsCapabilities decodeInputAbsCapabilities(const QVector<quint64> &words, int bitsPerWord)
{
    InputAbsCapabilities result;
    static constexpr CodeName kAbs[] = {
        {ABS_X, "X"},
        {ABS_Y, "Y"},
        {ABS_Z, "Z"},
        {ABS_RX, "RX"},
        {ABS_RY, "RY"},
        {ABS_RZ, "RZ"},
        {ABS_THROTTLE, "Throttle"},
        {ABS_RUDDER, "Rudder"},
        {ABS_WHEEL, "Wheel"},
        {ABS_GAS, "Gas"},
        {ABS_BRAKE, "Brake"},
        {ABS_HAT0X, "Hat 0 X"},
        {ABS_HAT0Y, "Hat 0 Y"},
        {ABS_HAT1X, "Hat 1 X"},
        {ABS_HAT1Y, "Hat 1 Y"},
        {ABS_HAT2X, "Hat 2 X"},
        {ABS_HAT2Y, "Hat 2 Y"},
        {ABS_HAT3X, "Hat 3 X"},
        {ABS_HAT3Y, "Hat 3 Y"},
        {ABS_PRESSURE, "Pressure"},
        {ABS_DISTANCE, "Distance"},
        {ABS_TILT_X, "Tilt X"},
        {ABS_TILT_Y, "Tilt Y"},
        {ABS_TOOL_WIDTH, "Tool width"},
        {ABS_VOLUME, "Volume"},
#ifdef ABS_PROFILE
        {ABS_PROFILE, "Profile"},
#endif
        {ABS_MISC, "Misc"},
    };
    static constexpr CodeName kMt[] = {
        {ABS_MT_SLOT, "Slot"},
        {ABS_MT_TOUCH_MAJOR, "Touch major"},
        {ABS_MT_TOUCH_MINOR, "Touch minor"},
        {ABS_MT_WIDTH_MAJOR, "Width major"},
        {ABS_MT_WIDTH_MINOR, "Width minor"},
        {ABS_MT_ORIENTATION, "Orientation"},
        {ABS_MT_POSITION_X, "Position X"},
        {ABS_MT_POSITION_Y, "Position Y"},
        {ABS_MT_TOOL_TYPE, "Tool type"},
        {ABS_MT_BLOB_ID, "Blob ID"},
        {ABS_MT_TRACKING_ID, "Tracking ID"},
        {ABS_MT_PRESSURE, "Pressure"},
        {ABS_MT_DISTANCE, "Distance"},
        {ABS_MT_TOOL_X, "Tool X"},
        {ABS_MT_TOOL_Y, "Tool Y"},
    };
    result.axes = decodeFlags(words, bitsPerWord, kAbs);
    result.multiTouchAxes = decodeFlags(words, bitsPerWord, kMt);
    return result;
}

QStringList inputLedNames(const QVector<quint64> &words, int bitsPerWord)
{
    static constexpr CodeName kLeds[] = {
        {LED_NUML, "Num Lock"},
        {LED_CAPSL, "Caps Lock"},
        {LED_SCROLLL, "Scroll Lock"},
        {LED_COMPOSE, "Compose"},
        {LED_KANA, "Kana"},
        {LED_SLEEP, "Sleep"},
        {LED_SUSPEND, "Suspend"},
        {LED_MUTE, "Mute"},
        {LED_MISC, "Misc"},
        {LED_MAIL, "Mail"},
        {LED_CHARGING, "Charging"},
    };
    return decodeFlags(words, bitsPerWord, kLeds);
}

QStringList inputSwitchNames(const QVector<quint64> &words, int bitsPerWord)
{
    static constexpr CodeName kSwitches[] = {
        {SW_LID, "Lid"},
        {SW_TABLET_MODE, "Tablet mode"},
        {SW_HEADPHONE_INSERT, "Headphone insert"},
        {SW_RFKILL_ALL, "RF Kill"},
        {SW_MICROPHONE_INSERT, "Microphone insert"},
        {SW_DOCK, "Dock"},
        {SW_LINEOUT_INSERT, "Line-out insert"},
        {SW_JACK_PHYSICAL_INSERT, "Jack physical insert"},
        {SW_VIDEOOUT_INSERT, "Video-out insert"},
        {SW_CAMERA_LENS_COVER, "Camera lens cover"},
        {SW_KEYPAD_SLIDE, "Keypad slide"},
        {SW_FRONT_PROXIMITY, "Front proximity"},
        {SW_ROTATE_LOCK, "Rotate lock"},
        {SW_LINEIN_INSERT, "Line-in insert"},
#ifdef SW_MUTE_DEVICE
        {SW_MUTE_DEVICE, "Mute device"},
#endif
#ifdef SW_PEN_INSERTED
        {SW_PEN_INSERTED, "Pen inserted"},
#endif
#ifdef SW_MACHINE_COVER
        {SW_MACHINE_COVER, "Machine cover"},
#endif
    };
    return decodeFlags(words, bitsPerWord, kSwitches);
}

QStringList inputForceFeedbackNames(const QVector<quint64> &words, int bitsPerWord)
{
    static constexpr CodeName kFf[] = {
        {FF_RUMBLE, "Rumble"},
        {FF_PERIODIC, "Periodic"},
        {FF_CONSTANT, "Constant"},
        {FF_SPRING, "Spring"},
        {FF_FRICTION, "Friction"},
        {FF_DAMPER, "Damper"},
        {FF_INERTIA, "Inertia"},
        {FF_RAMP, "Ramp"},
        {FF_SQUARE, "Square"},
        {FF_TRIANGLE, "Triangle"},
        {FF_SINE, "Sine"},
        {FF_SAW_UP, "Saw up"},
        {FF_SAW_DOWN, "Saw down"},
        {FF_CUSTOM, "Custom"},
        {FF_GAIN, "Gain"},
        {FF_AUTOCENTER, "Autocenter"},
    };
    return decodeFlags(words, bitsPerWord, kFf);
}

QStringList inputSoundNames(const QVector<quint64> &words, int bitsPerWord)
{
    static constexpr CodeName kSnd[] = {
        {SND_CLICK, "Click"},
        {SND_BELL, "Bell"},
        {SND_TONE, "Tone"},
    };
    return decodeFlags(words, bitsPerWord, kSnd);
}

QStringList inputMiscNames(const QVector<quint64> &words, int bitsPerWord)
{
    static constexpr CodeName kMsc[] = {
        {MSC_SERIAL, "Serial"},
        {MSC_PULSELED, "Pulse LED"},
        {MSC_GESTURE, "Gesture"},
        {MSC_RAW, "Raw"},
        {MSC_SCAN, "Scancodes"},
#ifdef MSC_TIMESTAMP
        {MSC_TIMESTAMP, "Hardware timestamps"},
#endif
    };
    return decodeFlags(words, bitsPerWord, kMsc);
}
