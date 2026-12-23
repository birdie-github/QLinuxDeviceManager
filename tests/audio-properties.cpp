#include "collectors/devices/audioproperties.h"

#include <QCoreApplication>
#include <cstdio>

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

    // 1. Analog HDA codec procfs (Realtek ALC245 style).
    const QString analogCodecText = QStringLiteral(
        "Codec: Realtek ALC245\n"
        "Address: 0\n"
        "Default PCM:\n"
        "    rates [0x560]: 44100 48000 96000 192000\n"
        "    bits [0xe]: 16 20 24\n"
        "    formats [0x1]: PCM\n"
        "State of AFG node 0x01:\n"
        "  Power states:  D0 D1 D2 D3 D3cold CLKSTOP EPSS\n"
        "  Power: setting=D0, actual=D0\n"
        "Node 0x12 [Pin Complex] wcaps 0x40040b: Stereo Amp-In\n"
        "  Pin Default 0x411111f0: [N/A] Speaker at Ext Rear\n"
        "    Conn = 1/8, Color = Black\n"
        "Node 0x17 [Pin Complex] wcaps 0x40058d: Stereo Amp-Out\n"
        "  Pin Default 0x90170110: [Fixed] Speaker at Int N/A\n"
        "    Conn = Analog, Color = Unknown\n"
        "Node 0x19 [Pin Complex] wcaps 0x40048b: Stereo Amp-In\n"
        "  Pin Default 0x03a11040: [Jack] Mic at Ext Left\n"
        "    Conn = 1/8, Color = Black\n"
        "Node 0x21 [Pin Complex] wcaps 0x40058d: Stereo Amp-Out\n"
        "  Pin Default 0x03211020: [Jack] HP Out at Ext Left\n"
        "    Conn = 1/8, Color = Black\n");

    HdaCodecIdentity analog;
    parseHdaCodecProc(analogCodecText, analog);
    check(analog.pcmRates == QVector<quint32>({44100u, 48000u, 96000u, 192000u}),
          "Analog codec PCM rates parsed");
    check(analog.pcmBits == QVector<int>({16, 20, 24}), "Analog codec PCM bit depths parsed");
    check(analog.pcmFormats == QStringList({QStringLiteral("PCM")}), "Analog codec PCM formats parsed");
    check(analog.powerState == QStringLiteral("D0")
              && analog.powerStates == QStringLiteral("D0 D1 D2 D3 D3cold CLKSTOP EPSS"),
          "AFG power state parsed");
    check(analog.pins == QStringList({
              QStringLiteral("Speaker (Fixed, Analog, Internal)"),
              QStringLiteral("Mic (3.5 mm Jack, Left, Black)"),
              QStringLiteral("Headphone (3.5 mm Jack, Left, Black)")}),
          "Physical pins parsed and [N/A] pins excluded");

    // 2. HDMI HDA codec procfs (empty Default PCM, converter nodes + duplicate HDMI pins).
    const QString hdmiCodecText = QStringLiteral(
        "Codec: Intel Panther Lake HDMI\n"
        "Default PCM:\n"
        "    rates [0x0]:\n"
        "    bits [0x0]:\n"
        "    formats [0x0]:\n"
        "Node 0x02 [Audio Output] wcaps 0x6611: 8-Channels Digital\n"
        "  PCM:\n"
        "    rates [0x7f0]: 32000 44100 48000 88200 96000 176400 192000\n"
        "    bits [0x1a]: 16 24 32\n"
        "    formats [0x5]: PCM AC3\n"
        "Node 0x04 [Pin Complex] wcaps 0x40778d: 8-Channels Digital Amp-Out CP\n"
        "  Pin Default 0x18560010: [Jack] Digital Out at Int HDMI\n"
        "    Conn = Digital, Color = Unknown\n"
        "Node 0x06 [Pin Complex] wcaps 0x40778d: 8-Channels Digital Amp-Out CP\n"
        "  Pin Default 0x18560010: [Jack] Digital Out at Int HDMI\n"
        "    Conn = Digital, Color = Unknown\n");

    HdaCodecIdentity hdmi;
    parseHdaCodecProc(hdmiCodecText, hdmi);
    check(hdmi.digital && hdmi.maxChannels == 8, "HDMI 8-channel digital capability parsed");
    check(hdmi.pcmBits == QVector<int>({16, 24, 32}), "HDMI converter bit depths parsed");
    check(hdmi.pcmFormats == QStringList({QStringLiteral("PCM"), QStringLiteral("AC3")}),
          "HDMI converter formats parsed");
    check(hdmi.pins == QStringList({QStringLiteral("2 × Digital Out (Digital Jack, HDMI)")}),
          "Identical HDMI pins collapsed with count");

    // 3. /proc/asound/cards and hw_params parsing.
    const QString cardsText = QStringLiteral(
        " 0 [sofhdadsp      ]: sof-hda-dsp - sof-hda-dsp\n"
        "                      HP-HPOmniBook7Laptop16_bh0xxx-8E60\n"
        " 1 [DAC            ]: USB-Audio - Topping E30 II\n"
        "                      Topping E30 II at usb-0000:00:14.0-2, high speed\n");
    QString id, drv, longName;
    parseAlsaCardsProc(cardsText, 0, id, drv, longName);
    check(id == QStringLiteral("sofhdadsp") && drv == QStringLiteral("sof-hda-dsp")
              && longName == QStringLiteral("HP-HPOmniBook7Laptop16_bh0xxx-8E60"),
          "ALSA card0 entry parsed from /proc/asound/cards");

    check(!parseAlsaHwParams("rate: 8000").isEmpty() && !parseAlsaHwParams("rate: 768000").isEmpty()
          && parseAlsaHwParams("rate: 7999").isEmpty() && parseAlsaHwParams("rate: 768001").isEmpty()
          && parseAlsaHwParams("rate: +48000").isEmpty(), "ALSA rates use inclusive unsigned bounds");
    check(parseAlsaHwParams(QStringLiteral("closed\n")).isEmpty(), "Closed hw_params yields empty");
    check(parseAlsaHwParams(QStringLiteral(
              "access: MMAP_INTERLEAVED\n"
              "format: S32_LE\n"
              "subformat: STD\n"
              "channels: 2\n"
              "rate: 48000 (48000/1)\n"))
              == QStringLiteral("S32_LE · 48 kHz · 2 ch"),
          "Active hw_params parsed cleanly");

    // 4. USB Audio stream0 parsing.
    const QString usbStreamText = QStringLiteral(
        "Topping E30 II at usb-0000:00:14.0-2, high speed : USB Audio\n"
        "\n"
        "Playback:\n"
        "  Status: Stop\n"
        "  Interface 1\n"
        "    Altset 1\n"
        "    Format: S32_LE\n"
        "    Channels: 2\n"
        "    Rates: 44100, 48000, 96000, 192000, 384000\n"
        "    Altset 2\n"
        "    Format: SPECIAL DSD_U32_BE\n"
        "    Channels: 2\n"
        "    Rates: 44100 - 384000\n");
    const QVector<AlsaUsbStream> usb = parseAlsaUsbStreamProc(usbStreamText);
    check(usb.size() == 1 && !usb[0].capture && usb[0].maxChannels == 2
              && usb[0].formats == QStringList({QStringLiteral("S32_LE"), QStringLiteral("SPECIAL DSD_U32_BE")})
              && usb[0].rates == QVector<quint32>({44100u, 48000u, 96000u, 192000u, 384000u}),
          "USB Audio stream0 formats, channels, and rates parsed");

    // 5. Defensive handling of unexpected / future-changed / malformed procfs text.
    HdaCodecIdentity malformed;
    parseHdaCodecProc(QStringLiteral("FutureKernelFormat v99\nrates [bad]: notanumber 999999999\n"
                                     "Node 0x99 [Pin Complex]\n  Pin Default invalid\n"),
                      malformed);
    check(malformed.pcmRates.isEmpty() && malformed.pins.isEmpty(),
          "Malformed/future procfs lines are ignored gracefully without errors");
    check(parseAlsaHwParams(QStringLiteral("unexpected: value\nrate: garbage\n")).isEmpty(),
          "Malformed hw_params ignored gracefully");

    return failures ? 1 : 0;
}
