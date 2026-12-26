#include "builders.h"
#include "reports/valueformat.h"
#include "collectors/devices/audioproperties.h"
#include <QLocale>
#include <cerrno>

namespace DeviceReport {
namespace {
struct AudioPageText { Q_DECLARE_TR_FUNCTIONS(AudioPage) };
}

Document audio(const DeviceProperties &snapshot)
{
    Document doc;
    doc.hint = AudioPageText::tr("Hardware codec capabilities, physical pins, and ALSA PCM devices are read directly from kernel sysfs and /proc/asound "
           "without opening audio streams. Session endpoints are queried read-only from the local PulseAudio or PipeWire-Pulse server. "
           "No playback, recording, profile or volume changes. Reload properties to refresh.");
    const auto &data = snapshot.audio;
    const auto &devicePath = snapshot.device.path;
    doc.copyPreamble = {AudioPageText::tr("Audio — read-only snapshot"), devicePath};
    const auto value = [](const QString &s) { return s.isEmpty() ? AudioPageText::tr("Not reported") : s; };
    const auto yesNo = [](bool yes) { return yes ? AudioPageText::tr("Yes") : AudioPageText::tr("No"); };
    const auto availability = [](int state) {
        return state == 1 ? AudioPageText::tr("Unavailable") : state == 2 ? AudioPageText::tr("Available") : AudioPageText::tr("Unknown");
    };
    const auto table = [&](const QString &title, const QString &caption, const QStringList &headers,
                           const QVector<QStringList> &rows, const QStringList &hints) {
        if (rows.isEmpty()) {
            doc.privateGroup(title, caption)->reportField({}, AudioPageText::tr("No endpoints reported for the active profile"));
            return;
        }
        Table endpoints(headers);
        endpoints.reportTitle = caption;
        for (qsizetype column = 0; column < headers.size(); ++column)
            endpoints.privateColumns.append(column);
        for (qsizetype row = 0; row < rows.size(); ++row) {
            const QString hint = hints.value(row);
            const QString text = hint.isEmpty() ? QString() : rows.at(row).join('\t') + '\n' + hint;
            endpoints.rows.append(Row{rows.at(row), hint, text});
        }
        doc.group(title)->table(std::move(endpoints));
    };

    for (const auto &codec : data.codecs) {
        const QString vendor = codec.vendor.state == ReadState::Available ? codec.vendor.value.trimmed() : QString();
        const QString chip = codec.chip.state == ReadState::Available ? codec.chip.value.trimmed() : QString();
        QString label;
        if (!vendor.isEmpty() && !chip.isEmpty()) {
            label = chip.startsWith(vendor, Qt::CaseInsensitive) ? chip : vendor + QLatin1Char(' ') + chip;
        } else {
            label = !chip.isEmpty() ? chip : vendor;
        }
        const QString title = label.isEmpty()
            ? AudioPageText::tr("HDA codec — %1").arg(codec.node)
            : AudioPageText::tr("HDA codec — %1 (%2)").arg(label, codec.node);
        auto *hardware = doc.privateGroup(title, AudioPageText::tr("HDA codec"));

        QStringList idParts;
        QStringList idSources;
        if (codec.id.state == ReadState::Available && !codec.id.value.isEmpty()) {
            idParts.append(AudioPageText::tr("ID %1").arg(codec.id.value));
            idSources.append(codec.path + QStringLiteral("/vendor_id"));
        }
        if (codec.subsystemId.state == ReadState::Available && !codec.subsystemId.value.isEmpty()) {
            idParts.append(AudioPageText::tr("Subsystem %1").arg(codec.subsystemId.value));
            idSources.append(codec.path + QStringLiteral("/subsystem_id"));
        }
        if (codec.revision.state == ReadState::Available && !codec.revision.value.isEmpty()) {
            idParts.append(AudioPageText::tr("Rev %1").arg(codec.revision.value));
            idSources.append(codec.path + QStringLiteral("/revision_id"));
        }
        if (!idParts.isEmpty())
            hardware->privateField(AudioPageText::tr("Identifiers"), idParts.join(QStringLiteral(" · ")), idSources.join(QLatin1Char('\n')));
        hardware->privateField(AudioPageText::tr("Hardware path"), codec.path);

        if (!codec.pcmRates.isEmpty() || !codec.pcmBits.isEmpty() || !codec.pcmFormats.isEmpty()) {
            QStringList pcmParts;
            if (!codec.pcmRates.isEmpty()) pcmParts.append(formatAlsaRates(codec.pcmRates));
            if (!codec.pcmBits.isEmpty()) {
                QStringList bits;
                for (const int b : codec.pcmBits) bits.append(QString::number(b));
                pcmParts.append(AudioPageText::tr("%1-bit").arg(bits.join(QStringLiteral(" / "))));
            }
            if (!codec.pcmFormats.isEmpty()) pcmParts.append(codec.pcmFormats.join(QStringLiteral(", ")));
            if (codec.maxChannels > 2) {
                pcmParts.append(codec.digital
                                    ? AudioPageText::tr("up to %1 ch Digital").arg(codec.maxChannels)
                                    : AudioPageText::tr("up to %1 ch").arg(codec.maxChannels));
            }
            hardware->reportField(AudioPageText::tr("Hardware PCM"), pcmParts.join(QStringLiteral(" · ")), codec.procPath);
        }

        if (!codec.powerState.isEmpty() || !codec.powerStates.isEmpty()) {
            QString pwr = codec.powerState;
            if (!codec.powerStates.isEmpty()) {
                pwr = pwr.isEmpty()
                    ? codec.powerStates
                    : AudioPageText::tr("%1 (supports %2)").arg(pwr, codec.powerStates);
            }
            hardware->reportField(AudioPageText::tr("AFG power"), pwr, codec.procPath);
        }

        if (!codec.pins.isEmpty())
            hardware->reportField(AudioPageText::tr("Physical pins"), codec.pins.join(QLatin1Char('\n')), codec.procPath);
    }
    if (data.codecStatus.state == ReadState::Error || data.codecStatus.state == ReadState::PermissionDenied) {
        auto *hardware = doc.reportGroup(AudioPageText::tr("HDA codec collection"));
        hardware->reportField(AudioPageText::tr("Query status"), propertyReadValue(data.codecStatus),
                     QStringLiteral("/sys/bus/hdaudio/devices"));
    }

    for (const auto &alsa : data.alsaCards) {
        const QString cardLabel = alsa.id.isEmpty()
            ? AudioPageText::tr("card%1").arg(alsa.index)
            : AudioPageText::tr("card%1 [%2]").arg(alsa.index).arg(alsa.id);
        auto *alsaGroup = doc.privateGroup(AudioPageText::tr("ALSA hardware — %1").arg(cardLabel),
                                           AudioPageText::tr("ALSA hardware"));
        QStringList cardParts;
        if (!alsa.driver.isEmpty()) cardParts.append(alsa.driver);
        if (!alsa.longName.isEmpty() && alsa.longName != alsa.driver) cardParts.append(alsa.longName);
        if (!cardParts.isEmpty())
            alsaGroup->privateField(AudioPageText::tr("Card"), cardParts.join(QStringLiteral(" · ")),
                         QStringLiteral("/proc/asound/cards\n") + alsa.sysPath);
        else
            alsaGroup->privateField(AudioPageText::tr("Hardware path"), alsa.sysPath, alsa.procPath);

        if (!alsa.usbStreams.isEmpty()) {
            QStringList lines;
            for (const AlsaUsbStream &s : alsa.usbStreams) {
                QStringList parts;
                if (!s.formats.isEmpty()) parts.append(s.formats.join(QStringLiteral(", ")));
                if (s.maxChannels > 0) parts.append(AudioPageText::tr("up to %1 ch").arg(s.maxChannels));
                if (!s.rates.isEmpty()) parts.append(formatAlsaRates(s.rates));
                if (!parts.isEmpty()) {
                    lines.append(AudioPageText::tr("%1: %2").arg(s.capture ? AudioPageText::tr("Capture") : AudioPageText::tr("Playback"),
                                                  parts.join(QStringLiteral(" · "))));
                }
            }
            if (!lines.isEmpty())
                alsaGroup->privateField(AudioPageText::tr("USB audio formats"), lines.join(QLatin1Char('\n')),
                             alsa.procPath + QStringLiteral("/stream0"));
        }

        if (!alsa.pcms.isEmpty()) {
            QVector<QStringList> pcmRows;
            QStringList pcmHints;
            for (const AlsaPcmDevice &pcm : alsa.pcms) {
                QStringList dirs;
                if (pcm.hasPlayback) dirs.append(AudioPageText::tr("Playback"));
                if (pcm.hasCapture) dirs.append(AudioPageText::tr("Capture"));
                QString stateText;
                if (!pcm.activePlayback.isEmpty() && !pcm.activeCapture.isEmpty()) {
                    stateText = AudioPageText::tr("Active (Out: %1 · In: %2)").arg(pcm.activePlayback, pcm.activeCapture);
                } else if (!pcm.activePlayback.isEmpty()) {
                    stateText = AudioPageText::tr("Active (%1)").arg(pcm.activePlayback);
                } else if (!pcm.activeCapture.isEmpty()) {
                    stateText = AudioPageText::tr("Active (%1)").arg(pcm.activeCapture);
                } else {
                    stateText = AudioPageText::tr("Idle");
                }
                pcmRows.append({QStringLiteral("hw:%1,%2").arg(pcm.card).arg(pcm.device),
                                value(pcm.name), dirs.join(QStringLiteral(", ")), stateText});
                pcmHints.append(pcm.source);
            }
            table(AudioPageText::tr("Hardware PCM devices — %1").arg(cardLabel), AudioPageText::tr("Hardware PCM devices"),
                  {AudioPageText::tr("Device"), AudioPageText::tr("Name"), AudioPageText::tr("Direction"), AudioPageText::tr("State")}, pcmRows, pcmHints);
        }
    }

    auto *session = doc.reportGroup(AudioPageText::tr("Audio session"));
    QString status;
    if (!data.applicable) status = AudioPageText::tr("Not collected yet");
    else if (data.status.state == ReadState::Unsupported)
        status = AudioPageText::tr("Audio server support was not included in this build");
    else if (data.status.error == ETIMEDOUT) status = AudioPageText::tr("Audio server query timed out");
    else if (data.status.error == ECONNREFUSED) status = AudioPageText::tr("No accessible audio server in this session");
    else if (data.status.error == EOPNOTSUPP) status = AudioPageText::tr("Remote audio servers cannot be matched to local hardware");
    else if (data.status.error == EOVERFLOW) status = AudioPageText::tr("Audio report limit exceeded");
    else if (data.status.state == ReadState::PermissionDenied)
        status = AudioPageText::tr("Access denied to this session's audio server");
    else if (data.status.state == ReadState::Available) status = AudioPageText::tr("Snapshot collected");
    else status = propertyReadValue(data.status);
    session->reportField(AudioPageText::tr("Query status"), status, data.diagnostic);
    if (!data.diagnostic.isEmpty()) session->privateField(AudioPageText::tr("Server message"), data.diagnostic);
    if (!data.server.isEmpty()) {
        session->privateField(AudioPageText::tr("Server"), data.server, "libpulse: pa_server_info.server_name");
        session->reportField(AudioPageText::tr("Server-reported version"), value(data.version), "libpulse: pa_server_info.server_version");
    }
    if (data.applicable && data.status.state != ReadState::Available && data.status.state != ReadState::Unsupported) {
        session->reportField(AudioPageText::tr("Session access"), AudioPageText::tr("Open the application as the desktop user with access to the audio session. "
            "Administrator privileges do not grant access to another user's audio server."));
    } else if (data.cards.isEmpty()) {
        session->privateField(AudioPageText::tr("Hardware association"), AudioPageText::tr("No audio server card has a matching local sysfs path. "
            "This may be a codec or other device for which the server exposes no separate card."));
    }
    for (const auto &card : data.cards) {
        const QString cardName = card.description.isEmpty() ? value(card.name) : card.description;
        auto *identity = doc.privateGroup(AudioPageText::tr("Associated card — %1").arg(cardName),
                                          AudioPageText::tr("Associated card"));
        identity->privateField(AudioPageText::tr("Card identifier"), value(card.name), "libpulse: pa_card_info.name");
        identity->privateField(AudioPageText::tr("Hardware path"), card.path, "libpulse: sysfs.path, canonical local sysfs association");
        identity->privateField(AudioPageText::tr("Driver"), value(card.driver), "libpulse: alsa.driver_name");
        identity->privateField(AudioPageText::tr("Mixer / codec"), value(card.mixer), "libpulse: alsa.mixer_name");
        identity->privateField(AudioPageText::tr("Active profile"), value(card.activeProfile), "libpulse: pa_card_info.active_profile2");
        identity->field(AudioPageText::tr("Scope"), AudioPageText::tr("All endpoints of this associated card. Output monitor sources are omitted."));
        QVector<QStringList> profiles, ports;
        QStringList profileHints, portHints;
        for (const auto &profile : card.profiles) {
            profiles.append({value(profile.description), yesNo(profile.active), yesNo(profile.available),
                QString::number(profile.playback), QString::number(profile.recording)});
            profileHints.append("libpulse: pa_card_info.profiles2\n" + profile.name);
        }
        if (!profiles.isEmpty()) table(AudioPageText::tr("Profiles — %1").arg(cardName), AudioPageText::tr("Profiles"),
            {AudioPageText::tr("Profile"), AudioPageText::tr("Active"), AudioPageText::tr("Available"), AudioPageText::tr("Playback endpoints"), AudioPageText::tr("Recording endpoints")}, profiles, profileHints);
        for (const auto &port : card.ports) {
            const QString direction = (port.direction & 3) == 3 ? AudioPageText::tr("Playback / Recording")
                : port.direction & 1 ? AudioPageText::tr("Playback") : port.direction & 2 ? AudioPageText::tr("Recording") : AudioPageText::tr("Unknown");
            ports.append({value(port.description), direction, availability(port.availability)});
            portHints.append("libpulse: pa_card_info.ports\n" + port.name);
        }
        if (!ports.isEmpty()) table(AudioPageText::tr("Ports — %1").arg(cardName), AudioPageText::tr("Ports"),
            {AudioPageText::tr("Port"), AudioPageText::tr("Direction"), AudioPageText::tr("Availability")}, ports, portHints);
        for (bool input : {false, true}) {
            QVector<QStringList> endpoints;
            QStringList hints;
            for (const auto &endpoint : card.endpoints) {
                if (endpoint.input != input) continue;
                const QString state = endpoint.state == 0 ? AudioPageText::tr("Running") : endpoint.state == 1 ? AudioPageText::tr("Idle")
                    : endpoint.state == 2 ? AudioPageText::tr("Suspended") : AudioPageText::tr("Unknown");
                const QString format = endpoint.format.isEmpty() || !endpoint.rate || !endpoint.channels ? AudioPageText::tr("Not reported")
                    : AudioPageText::tr("%1 · %2 Hz · %3 channels").arg(endpoint.format,
                        QLocale().toString(endpoint.rate), QString::number(endpoint.channels));
                QString portName = endpoint.port;
                for (const auto &port : card.ports)
                    if (port.name == endpoint.port && !port.description.isEmpty()) { portName = port.description; break; }
                endpoints.append({value(endpoint.description.isEmpty() ? endpoint.name : endpoint.description),
                    state, yesNo(endpoint.isDefault), value(portName), format, value(endpoint.channelMap),
                    yesNo(endpoint.muted), endpoint.resolutionBits ? AudioPageText::tr("%1 bits").arg(endpoint.resolutionBits) : AudioPageText::tr("Not reported")});
                hints.append(QStringLiteral("libpulse: %1\n%2\n").arg(input ? "pa_source_info" : "pa_sink_info", endpoint.name)
                    + AudioPageText::tr("Configured format is not a hardware capability limit. Reported resolution is separate "
                         "ALSA metadata and does not establish effective audio quality."));
            }
            table((input ? AudioPageText::tr("Recording — %1") : AudioPageText::tr("Playback — %1")).arg(cardName),
                input ? AudioPageText::tr("Recording") : AudioPageText::tr("Playback"),
                {AudioPageText::tr("Endpoint"), AudioPageText::tr("State"), AudioPageText::tr("Default"), AudioPageText::tr("Selected port"), AudioPageText::tr("Configured format"),
                 AudioPageText::tr("Channel layout"), AudioPageText::tr("Muted"), AudioPageText::tr("Reported resolution")}, endpoints, hints);
        }
    }
    return doc;
}
}
