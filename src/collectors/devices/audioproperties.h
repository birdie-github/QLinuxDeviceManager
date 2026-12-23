#pragma once
#include "collectors/inventory/device.h"
#include <QStringList>
#include <QVector>

struct AudioProfile {
    QString name, description;
    quint32 playback = 0, recording = 0;
    bool available = false, active = false;
};
struct AudioPort {
    QString name, description;
    int direction = 0; // PulseAudio direction mask: output=1, input=2.
    int availability = 0; // Unknown=0, no=1, yes=2.
};
struct AudioEndpoint {
    QString name, description, port, format, channelMap;
    quint32 rate = 0;
    int channels = 0, state = -1, resolutionBits = 0;
    bool input = false, isDefault = false, muted = false;
};
struct AudioCard {
    quint32 index = 0;
    QString name, description, path, driver, mixer, activeProfile;
    QVector<AudioProfile> profiles;
    QVector<AudioPort> ports;
    QVector<AudioEndpoint> endpoints;
};
struct HdaCodecIdentity {
    QString node, path;
    Attribute vendor, chip, id, subsystemId, revision;
    // Optional read-only hardware details from /proc/asound/cardN/codec#M.
    QString procPath;
    QVector<quint32> pcmRates;
    QVector<int> pcmBits;
    QStringList pcmFormats;
    int maxChannels = 0;
    bool digital = false;
    QString powerState;
    QString powerStates;
    QStringList pins;
};
struct AlsaPcmDevice {
    int card = 0;
    int device = 0;
    QString name;
    bool hasPlayback = false;
    bool hasCapture = false;
    QString activePlayback;
    QString activeCapture;
    QString source;
};
struct AlsaUsbStream {
    bool capture = false;
    QStringList formats;
    int maxChannels = 0;
    QVector<quint32> rates;
};
struct AlsaCardHardware {
    int index = -1;
    QString id;
    QString driver;
    QString longName;
    QString sysPath;
    QString procPath;
    QVector<AlsaPcmDevice> pcms;
    QVector<AlsaUsbStream> usbStreams;
};
struct AudioProperties {
    Attribute codecStatus;
    QVector<HdaCodecIdentity> codecs;
    QVector<AlsaCardHardware> alsaCards;
    bool applicable = false;
    Attribute status;
    QString diagnostic, server, version;
    QVector<AudioCard> cards;
};

// Explicit Properties requests only. Queries the current local desktop session
// plus unprivileged ALSA/HDA procfs & sysfs; never opens audio streams or starts
// a server. Owned results cross thread boundaries.
AudioProperties collectAudioProperties(const Device &device);

// Pure defensive parsers and formatters for /proc/asound/* (unit-tested directly).
void parseHdaCodecProc(const QString &text, HdaCodecIdentity &codec);
QString parseAlsaHwParams(const QString &text);
void parseAlsaCardsProc(const QString &text, int cardIndex,
                        QString &idOut, QString &driverOut, QString &longNameOut);
QVector<AlsaUsbStream> parseAlsaUsbStreamProc(const QString &text);
QString formatAlsaRates(const QVector<quint32> &rates);
