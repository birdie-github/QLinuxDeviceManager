#pragma once

#include "device.h"
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

// Owned raw sysfs snapshot for a Linux input class device (inputN).
// Display labels and translations belong to the UI layer.
struct InputProperties {
    bool applicable = false;
    Attribute bustype;
    Attribute vendor;
    Attribute product;
    Attribute version;
    Attribute phys;
    Attribute uniq;
    Attribute properties;
    QStringList handlers;
    QHash<QString, Attribute> capabilities;
    QHash<QString, QString> sources;
};

struct InputKeyCapabilities {
    int totalKeys = 0;
    int keyboardKeys = 0;
    int unnamedKeyboardKeys = 0;
    bool hasAlphaKeys = false;
    QStringList mouseButtons;
    QStringList touchGestures;
    int maxFingers = 0;
    QStringList gamepadButtons;
    bool hasJoystickButtons = false;
    QStringList specialKeys;
};

struct InputAbsCapabilities {
    QStringList axes;
    QStringList multiTouchAxes;
};

// Worker-thread collector reading only unprivileged sysfs attributes from the
// already-opened, instance-validated inputN directory descriptor.
InputProperties collectInputProperties(int fd, const Device &device);

// Pure parsing and decoding helpers for Linux input sysfs bitmasks and IDs.
// Kernel prints bitmaps as space-separated hex unsigned-long words, MSB word first.
bool parseInputBitmask(const QString &raw, QVector<quint64> &words,
                       int bitsPerWord = static_cast<int>(sizeof(unsigned long) * 8));
bool inputBitSet(const QVector<quint64> &words, int bit,
                 int bitsPerWord = static_cast<int>(sizeof(unsigned long) * 8));
int inputBitCount(const QVector<quint64> &words);

QString inputBusTypeName(unsigned int busType);
QStringList inputPropertyNames(const QVector<quint64> &words,
                               int bitsPerWord = static_cast<int>(sizeof(unsigned long) * 8));
QStringList inputEventTypeNames(const QVector<quint64> &words,
                                int bitsPerWord = static_cast<int>(sizeof(unsigned long) * 8));
InputKeyCapabilities decodeInputKeyCapabilities(const QVector<quint64> &words,
                                                int bitsPerWord = static_cast<int>(sizeof(unsigned long) * 8));
QStringList inputRelAxisNames(const QVector<quint64> &words,
                              int bitsPerWord = static_cast<int>(sizeof(unsigned long) * 8));
InputAbsCapabilities decodeInputAbsCapabilities(const QVector<quint64> &words,
                                                int bitsPerWord = static_cast<int>(sizeof(unsigned long) * 8));
QStringList inputLedNames(const QVector<quint64> &words,
                          int bitsPerWord = static_cast<int>(sizeof(unsigned long) * 8));
QStringList inputSwitchNames(const QVector<quint64> &words,
                             int bitsPerWord = static_cast<int>(sizeof(unsigned long) * 8));
QStringList inputForceFeedbackNames(const QVector<quint64> &words,
                                    int bitsPerWord = static_cast<int>(sizeof(unsigned long) * 8));
QStringList inputSoundNames(const QVector<quint64> &words,
                            int bitsPerWord = static_cast<int>(sizeof(unsigned long) * 8));
QStringList inputMiscNames(const QVector<quint64> &words,
                           int bitsPerWord = static_cast<int>(sizeof(unsigned long) * 8));
