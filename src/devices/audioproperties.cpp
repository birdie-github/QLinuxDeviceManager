#include "audioproperties.h"
#include "directoryscan.h"
#include "propertyreadhelpers.h"
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QLocale>
#include <QRegularExpression>
#include <QThread>
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#ifdef QLDM_HAVE_PULSE
#include <QElapsedTimer>
#include <pulse/pulseaudio.h>
#include <cstring>
#include <functional>

namespace {
// Limits cover the entire snapshot, not each individual wait.
constexpr int queryBudgetMs = 2000;
constexpr int objectLimit = 512;
constexpr int cardLimit = 16;
constexpr int listLimit = 128;
constexpr size_t textLimit = 4096;

class Query final {
public:
    explicit Query(const Device &device) : devicePath_(QFileInfo(device.path).canonicalFilePath()) {}
    ~Query()
    {
        if (context_) {
            if (PA_CONTEXT_IS_GOOD(pa_context_get_state(context_))) pa_context_disconnect(context_);
            pa_context_unref(context_);
        }
        if (loop_) pa_mainloop_free(loop_);
    }
    AudioProperties run()
    {
        result_.applicable = true;
        timer_.start();
        loop_ = pa_mainloop_new();
        if (loop_) context_ = pa_context_new(pa_mainloop_get_api(loop_), "QLinuxDeviceManager");
        if (!context_) error_ = ENOMEM;
        else if (!devicePath_.startsWith("/sys/devices/")) error_ = ENOENT;
        else if (pa_context_connect(context_, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0) pulseFailure();
        else if (waitUntil([this] { return pa_context_get_state(context_) == PA_CONTEXT_READY; })) {
            // Remote servers cannot establish identity with this machine's sysfs.
            if (pa_context_is_local(context_) != 1) error_ = EOPNOTSUPP;
            else if (operation(pa_context_get_server_info(context_, serverInfo, this))
                && operation(pa_context_get_card_info_list(context_, cardInfo, this))
                && !result_.cards.isEmpty()
                && operation(pa_context_get_sink_info_list(context_, sinkInfo, this)))
                operation(pa_context_get_source_info_list(context_, sourceInfo, this));
        }
        if (error_) {
            result_.cards.clear(); // Never present incomplete rows as a complete report.
            result_.status = {error_ == EACCES ? ReadState::PermissionDenied : ReadState::Error, {}, error_};
        } else result_.status = {ReadState::Available, {}, 0};
        return result_;
    }
private:
    QString string(const char *value)
    {
        if (!value) return {};
        const size_t size = strnlen(value, textLimit + 1);
        if (size > textLimit) { error_ = EOVERFLOW; return {}; }
        return QString::fromUtf8(value, static_cast<qsizetype>(size));
    }
    QString property(pa_proplist *properties, const char *key)
    {
        return properties ? string(pa_proplist_gets(properties, key)) : QString();
    }
    void pulseFailure()
    {
        const int code = pa_context_errno(context_);
        result_.diagnostic = string(pa_strerror(code));
        error_ = code == PA_ERR_ACCESS ? EACCES : code == PA_ERR_CONNECTIONREFUSED ? ECONNREFUSED : EIO;
    }
    bool waitUntil(const std::function<bool()> &done)
    {
        while (!error_ && !done()) {
            if (QThread::currentThread()->isInterruptionRequested()) { error_ = ECANCELED; break; }
            if (timer_.elapsed() >= queryBudgetMs) { error_ = ETIMEDOUT; break; }
            const auto state = pa_context_get_state(context_);
            if (!PA_CONTEXT_IS_GOOD(state)) { pulseFailure(); break; }
            const int events = pa_mainloop_iterate(loop_, 0, nullptr);
            if (events < 0) { error_ = EIO; break; }
            if (!events) QThread::msleep(2);
        }
        return !error_;
    }
    bool operation(pa_operation *op)
    {
        if (!op) { pulseFailure(); return false; }
        const bool ok = waitUntil([op] { return pa_operation_get_state(op) != PA_OPERATION_RUNNING; });
        if (!ok) pa_operation_cancel(op);
        else if (!complete_) error_ = EPROTO;
        pa_operation_unref(op);
        complete_ = false;
        objects_ = 0;
        return !error_;
    }
    bool entry(int eol)
    {
        if (eol) {
            complete_ = true;
            if (eol < 0) pulseFailure();
            return false;
        }
        if (++objects_ > objectLimit) error_ = EOVERFLOW;
        return !error_;
    }
    static void serverInfo(pa_context *, const pa_server_info *info, void *data)
    {
        auto &q = *static_cast<Query *>(data);
        q.complete_ = true;
        if (!info) { q.pulseFailure(); return; }
        q.result_.server = q.string(info->server_name);
        q.result_.version = q.string(info->server_version);
        q.defaultSink_ = q.string(info->default_sink_name);
        q.defaultSource_ = q.string(info->default_source_name);
    }
    static void cardInfo(pa_context *, const pa_card_info *info, int eol, void *data)
    {
        auto &q = *static_cast<Query *>(data);
        if (!q.entry(eol) || !info) return;
        QString path = q.property(info->proplist, "sysfs.path");
        if (path.startsWith("/devices/")) path.prepend("/sys");
        if (!path.startsWith("/sys/devices/")) return;
        path = QFileInfo(path).canonicalFilePath();
        if (path.isEmpty() || !(path == q.devicePath_ || path.startsWith(q.devicePath_ + '/')
            || q.devicePath_.startsWith(path + '/'))) return;
        if (q.result_.cards.size() >= cardLimit || info->n_profiles > listLimit || info->n_ports > listLimit) {
            q.error_ = EOVERFLOW; return;
        }
        AudioCard card;
        card.index = info->index;
        card.name = q.string(info->name);
        card.description = q.property(info->proplist, "device.description");
        card.path = path;
        card.driver = q.property(info->proplist, "alsa.driver_name");
        card.mixer = q.property(info->proplist, "alsa.mixer_name");
        if (info->active_profile2) card.activeProfile = q.string(info->active_profile2->name);
        for (uint32_t i = 0; info->profiles2 && i < info->n_profiles; ++i) {
            const auto *profile = info->profiles2[i];
            if (!profile) break;
            AudioProfile row;
            row.name = q.string(profile->name);
            row.description = q.string(profile->description);
            row.playback = profile->n_sinks;
            row.recording = profile->n_sources;
            row.available = profile->available != 0;
            row.active = row.name == card.activeProfile;
            card.profiles.append(row);
        }
        for (uint32_t i = 0; info->ports && i < info->n_ports; ++i) {
            const auto *port = info->ports[i];
            if (!port) break;
            card.ports.append({q.string(port->name), q.string(port->description),
                static_cast<int>(port->direction), static_cast<int>(port->available)});
        }
        q.result_.cards.append(card);
    }
    template<class Info> void endpoint(const Info &info, bool input)
    {
        for (auto &card : result_.cards) {
            if (card.index != info.card) continue;
            AudioEndpoint row;
            row.name = string(info.name);
            row.description = string(info.description);
            row.input = input;
            row.isDefault = row.name == (input ? defaultSource_ : defaultSink_);
            row.muted = info.mute != 0;
            row.state = static_cast<int>(info.state);
            row.format = string(pa_sample_format_to_string(info.sample_spec.format));
            row.rate = info.sample_spec.rate;
            row.channels = info.sample_spec.channels;
            char map[PA_CHANNEL_MAP_SNPRINT_MAX];
            row.channelMap = string(pa_channel_map_snprint(map, sizeof(map), &info.channel_map));
            if (info.active_port) row.port = string(info.active_port->name);
            bool valid = false;
            const int bits = property(info.proplist, "alsa.resolution_bits").toInt(&valid);
            if (valid && bits > 0 && bits <= 64) row.resolutionBits = bits;
            card.endpoints.append(row);
            break;
        }
    }
    static void sinkInfo(pa_context *, const pa_sink_info *info, int eol, void *data)
    {
        auto &q = *static_cast<Query *>(data);
        if (q.entry(eol) && info) q.endpoint(*info, false);
    }
    static void sourceInfo(pa_context *, const pa_source_info *info, int eol, void *data)
    {
        auto &q = *static_cast<Query *>(data);
        if (q.entry(eol) && info && info->monitor_of_sink == PA_INVALID_INDEX) q.endpoint(*info, true);
    }
    QString devicePath_, defaultSink_, defaultSource_;
    AudioProperties result_;
    QElapsedTimer timer_;
    pa_mainloop *loop_ = nullptr;
    pa_context *context_ = nullptr;
    int error_ = 0, objects_ = 0;
    bool complete_ = false;
};
}
#endif

namespace {
QString readBoundedProcFile(const QString &path, int limit)
{
    const QByteArray encoded = QFile::encodeName(path);
    const PropertyRead::Descriptor fd(open(encoded.constData(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    if (fd.fd < 0) return {};
    QByteArray bytes;
    char buffer[4096];
    while (bytes.size() <= limit && !QThread::currentThread()->isInterruptionRequested()) {
        const int wanted = qMin(static_cast<int>(sizeof(buffer)), limit + 1 - static_cast<int>(bytes.size()));
        const ssize_t count = read(fd.fd, buffer, static_cast<size_t>(wanted));
        if (count < 0) {
            if (errno == EINTR) continue;
            return {};
        }
        if (count == 0) break;
        bytes.append(buffer, static_cast<int>(count));
    }
    if (bytes.size() > limit) bytes.truncate(limit);
    return QString::fromUtf8(bytes);
}

QString formatPinDeviceName(const QString &raw)
{
    const QString trimmed = raw.trimmed();
    if (trimmed == QLatin1String("HP Out")) return QStringLiteral("Headphone");
    if (trimmed == QLatin1String("SPDIF Out")) return QStringLiteral("S/PDIF Out");
    if (trimmed == QLatin1String("SPDIF In")) return QStringLiteral("S/PDIF In");
    return trimmed;
}

QString formatPinConn(const QString &raw)
{
    const QString trimmed = raw.trimmed();
    if (trimmed == QLatin1String("1/8")) return QStringLiteral("3.5 mm");
    if (trimmed == QLatin1String("1/4")) return QStringLiteral("6.35 mm");
    if (trimmed == QLatin1String("Unknown") || trimmed == QLatin1String("Other")) return {};
    return trimmed;
}

QString formatPinSummary(const QString &mount, const QString &dev, const QString &loc1,
                         const QString &loc2, const QString &conn, const QString &color)
{
    const QString devName = formatPinDeviceName(dev);
    if (devName.isEmpty()) return {};
    QStringList details;
    const QString c = formatPinConn(conn);
    if (mount == QLatin1String("Jack")) {
        details.append(c.isEmpty() ? QStringLiteral("Jack") : c + QStringLiteral(" Jack"));
    } else if (mount == QLatin1String("Fixed")) {
        details.append(QStringLiteral("Fixed"));
        if (!c.isEmpty()) details.append(c);
    } else if (mount == QLatin1String("Both")) {
        details.append(c.isEmpty() ? QStringLiteral("Jack / Fixed") : c + QStringLiteral(" Jack / Fixed"));
    } else if (!c.isEmpty()) {
        details.append(c);
    }

    const QString l1 = loc1.trimmed();
    const QString l2 = loc2.trimmed();
    const bool l2Useful = !l2.isEmpty() && l2 != QLatin1String("N/A") && l2 != QLatin1String("Unknown");
    if (l1 == QLatin1String("Int")) {
        if (l2 == QLatin1String("HDMI") || l2 == QLatin1String("ATAPI"))
            details.append(l2);
        else
            details.append(l2Useful ? QStringLiteral("Internal ") + l2 : QStringLiteral("Internal"));
    } else if (l1 == QLatin1String("Ext")) {
        if (l2Useful) details.append(l2);
        else details.append(QStringLiteral("External"));
    } else if (l2Useful) {
        details.append(l2);
    }

    const QString col = color.trimmed();
    if (!col.isEmpty() && col != QLatin1String("Unknown") && col != QLatin1String("Other"))
        details.append(col);

    return details.isEmpty() ? devName : QStringLiteral("%1 (%2)").arg(devName, details.join(QStringLiteral(", ")));
}

void collectHdaCodecs(const Device &device, AudioProperties &result)
{
    const QString selected = QFileInfo(device.path).canonicalFilePath();
    if (selected.isEmpty()) return;
    const QString directory = QStringLiteral("/sys/bus/hdaudio/devices");
    const auto devices = boundedDirectoryNames(directory, 256, {QStringLiteral("hdaudioC*D*")});
    if (devices.error) {
        result.codecStatus = PropertyRead::failure(devices.error);
        return;
    }
    static const QRegularExpression codecName(QStringLiteral("^hdaudioC([0-9]+)D([0-9]+)$"));
    const auto contains = [](const QString &parent, const QString &path) {
        return path == parent || path.startsWith(parent + '/');
    };
    for (const QString &name : devices.names) {
        if (QThread::currentThread()->isInterruptionRequested()) break;
        const auto match = codecName.match(name);
        if (!match.hasMatch()) continue;
        const QString link = directory + '/' + name;
        const QString path = QFileInfo(link).canonicalFilePath();
        if (!path.startsWith("/sys/devices/")) continue;
        bool associated = contains(selected, path);
        if (!associated && device.subsystem == "sound") {
            const QString cardLink = QStringLiteral("/sys/class/sound/card%1").arg(match.captured(1));
            const QString card = QFileInfo(cardLink).canonicalFilePath();
            const QString controller = QFileInfo(cardLink + "/device").canonicalFilePath();
            // A card number alone is insufficient: corroborate the common controller.
            associated = !card.isEmpty() && !controller.isEmpty()
                && contains(card, selected) && contains(controller, card) && contains(controller, path);
        }
        if (!associated) continue;
        const QByteArray encoded = QFile::encodeName(path);
        const PropertyRead::Descriptor fd(open(encoded.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
        if (fd.fd < 0) {
            result.codecStatus = PropertyRead::failure(errno);
            continue;
        }
        const auto read = [&](const char *key) { return PropertyRead::readText(fd.fd, key); };
        HdaCodecIdentity codec;
        codec.node = name;
        codec.path = path;
        codec.vendor = read("vendor_name");
        codec.chip = read("chip_name");
        codec.id = read("vendor_id");
        codec.subsystemId = read("subsystem_id");
        codec.revision = read("revision_id");
        struct stat opened {}, current {};
        if (fstat(fd.fd, &opened) != 0 || stat(encoded.constData(), &current) != 0
            || opened.st_dev != current.st_dev || opened.st_ino != current.st_ino
            || QFileInfo(link).canonicalFilePath() != path) {
            result.codecStatus = PropertyRead::failure(EAGAIN);
            continue;
        }
        // Optional enrichment from /proc/asound/card<C>/codec#<D>; never fails codec collection.
        const QString procPath = QStringLiteral("/proc/asound/card%1/codec#%2")
                                     .arg(match.captured(1), match.captured(2));
        const QString procText = readBoundedProcFile(procPath, 256 * 1024);
        if (!procText.isEmpty()) {
            codec.procPath = procPath;
            parseHdaCodecProc(procText, codec);
        }
        result.codecs.append(std::move(codec));
    }
}

void collectAlsaCards(const Device &device, AudioProperties &result)
{
    const QString selected = QFileInfo(device.path).canonicalFilePath();
    if (!selected.startsWith(QLatin1String("/sys/devices/"))) return;

    const QString soundClass = QStringLiteral("/sys/class/sound");
    const auto entries = boundedDirectoryNames(soundClass, 64, {QStringLiteral("card*")});
    if (entries.error || entries.names.isEmpty()) return;

    static const QRegularExpression cardRe(QStringLiteral("^card([0-9]+)$"));
    static const QRegularExpression pcmDirRe(QStringLiteral("^pcm([0-9]+)([pc])$"));
    const auto contains = [](const QString &parent, const QString &path) {
        return path == parent || path.startsWith(parent + QLatin1Char('/'));
    };

    const QString cardsProcText = readBoundedProcFile(QStringLiteral("/proc/asound/cards"), 16 * 1024);

    QVector<int> matchedCards;
    QHash<int, QString> cardSysPaths;
    for (const QString &name : entries.names) {
        if (QThread::currentThread()->isInterruptionRequested()) return;
        const auto m = cardRe.match(name);
        if (!m.hasMatch()) continue;
        bool ok = false;
        const int cardIdx = m.captured(1).toInt(&ok);
        if (!ok || cardIdx < 0) continue;

        const QString cardLink = soundClass + QLatin1Char('/') + name;
        const QString cardPath = QFileInfo(cardLink).canonicalFilePath();
        if (!cardPath.startsWith(QLatin1String("/sys/devices/"))) continue;
        const QString controllerPath = QFileInfo(cardLink + QStringLiteral("/device")).canonicalFilePath();

        // Associate only via canonical sysfs ancestry (controller <-> card <-> selected).
        const bool associated = contains(selected, cardPath) || contains(cardPath, selected)
            || (!controllerPath.isEmpty() && contains(controllerPath, selected) && contains(controllerPath, cardPath));
        if (!associated) continue;
        matchedCards.append(cardIdx);
        cardSysPaths.insert(cardIdx, cardPath);
    }
    std::sort(matchedCards.begin(), matchedCards.end());

    for (const int cardIdx : matchedCards) {
        if (QThread::currentThread()->isInterruptionRequested()) break;
        const QString procDir = QStringLiteral("/proc/asound/card%1").arg(cardIdx);
        if (!QFileInfo::exists(procDir)) continue;

        AlsaCardHardware card;
        card.index = cardIdx;
        card.sysPath = cardSysPaths.value(cardIdx);
        card.procPath = procDir;
        if (!cardsProcText.isEmpty())
            parseAlsaCardsProc(cardsProcText, cardIdx, card.id, card.driver, card.longName);
        if (card.id.isEmpty())
            card.id = readBoundedProcFile(procDir + QStringLiteral("/id"), 256).trimmed();

        const auto pcmDirs = boundedDirectoryNames(procDir, 128, {QStringLiteral("pcm*")});
        if (!pcmDirs.error) {
            QHash<int, AlsaPcmDevice> pcmMap;
            for (const QString &pcmName : pcmDirs.names) {
                if (QThread::currentThread()->isInterruptionRequested()) break;
                const auto pm = pcmDirRe.match(pcmName);
                if (!pm.hasMatch()) continue;
                bool ok = false;
                const int devNum = pm.captured(1).toInt(&ok);
                if (!ok || devNum < 0) continue;
                const bool isCapture = pm.captured(2) == QLatin1String("c");

                AlsaPcmDevice &pcm = pcmMap[devNum];
                pcm.card = cardIdx;
                pcm.device = devNum;
                if (isCapture) pcm.hasCapture = true;
                else pcm.hasPlayback = true;

                const QString pcmPath = procDir + QLatin1Char('/') + pcmName;
                if (pcm.source.isEmpty()) pcm.source = pcmPath + QStringLiteral("/info");
                else pcm.source += QLatin1Char('\n') + pcmPath + QStringLiteral("/info");

                const QString infoText = readBoundedProcFile(pcmPath + QStringLiteral("/info"), 4096);
                if (!infoText.isEmpty() && pcm.name.isEmpty()) {
                    QString idVal, nameVal;
                    for (const QString &line : infoText.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
                        if (line.startsWith(QLatin1String("name:"))) nameVal = line.mid(5).trimmed();
                        else if (line.startsWith(QLatin1String("id:"))) idVal = line.mid(3).trimmed();
                    }
                    pcm.name = !nameVal.isEmpty() ? nameVal : idVal;
                }

                // Check first few subdevices for live hardware params without failing if absent.
                const auto subs = boundedDirectoryNames(pcmPath, 16, {QStringLiteral("sub*")});
                if (!subs.error) {
                    for (const QString &sub : subs.names) {
                        const QString hw = parseAlsaHwParams(
                            readBoundedProcFile(pcmPath + QLatin1Char('/') + sub + QStringLiteral("/hw_params"), 2048));
                        if (!hw.isEmpty()) {
                            if (isCapture) pcm.activeCapture = hw;
                            else pcm.activePlayback = hw;
                            break;
                        }
                    }
                }
            }
            QList<int> devNums = pcmMap.keys();
            std::sort(devNums.begin(), devNums.end());
            for (const int devNum : devNums) card.pcms.append(pcmMap.value(devNum));
        }

        const QString usbStreamText = readBoundedProcFile(procDir + QStringLiteral("/stream0"), 64 * 1024);
        if (!usbStreamText.isEmpty())
            card.usbStreams = parseAlsaUsbStreamProc(usbStreamText);

        if (!card.id.isEmpty() || !card.driver.isEmpty() || !card.pcms.isEmpty() || !card.usbStreams.isEmpty())
            result.alsaCards.append(std::move(card));
    }
}
} // namespace

void parseHdaCodecProc(const QString &text, HdaCodecIdentity &codec)
{
    const QStringList lines = text.split(QLatin1Char('\n'));
    const int limit = qMin<int>(static_cast<int>(lines.size()), 4096);

    bool inAfg = false;
    bool inPin = false;
    QString pinMount, pinDev, pinLoc1, pinLoc2, pinConn, pinColor;
    QStringList rawPins;

    const auto flushPin = [&] {
        if (!inPin) return;
        if (!pinMount.isEmpty() && pinMount != QLatin1String("N/A")) {
            const QString formatted = formatPinSummary(pinMount, pinDev, pinLoc1, pinLoc2, pinConn, pinColor);
            if (!formatted.isEmpty()) rawPins.append(formatted);
        }
        inPin = false;
        pinMount.clear();
        pinDev.clear();
        pinLoc1.clear();
        pinLoc2.clear();
        pinConn.clear();
        pinColor.clear();
    };

    static const QRegularExpression pinDefaultRe(
        QStringLiteral("Pin Default\\s+0x[0-9a-fA-F]+:\\s+\\[([^\\]]+)\\]\\s+(.+?)\\s+at\\s+(\\S+)\\s+(.+)$"));
    static const QRegularExpression chanRe(QStringLiteral("\\b([0-9]+)-Channels\\b"));
    static const QRegularExpression connColorRe(QStringLiteral("Conn\\s*=\\s*([^,]+),\\s*Color\\s*=\\s*(.+)$"));

    for (int i = 0; i < limit; ++i) {
        const QString &line = lines.at(i);
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty()) continue;

        if (line.startsWith(QLatin1String("State of AFG node"))) {
            flushPin();
            inAfg = true;
            continue;
        }
        if (line.startsWith(QLatin1String("Node 0x"))) {
            flushPin();
            inAfg = false;
            inPin = line.contains(QLatin1String("[Pin Complex]"));
            if (line.contains(QLatin1String("[Audio Output]")) || line.contains(QLatin1String("[Audio Input]")) || inPin) {
                if (line.contains(QLatin1String("Digital"))) codec.digital = true;
                const auto cm = chanRe.match(line);
                if (cm.hasMatch()) {
                    bool ok = false;
                    const int ch = cm.captured(1).toInt(&ok);
                    if (ok && ch > codec.maxChannels && ch <= 32) codec.maxChannels = ch;
                } else if (line.contains(QLatin1String("Stereo"))) {
                    codec.maxChannels = qMax(codec.maxChannels, 2);
                } else if (line.contains(QLatin1String("Mono"))) {
                    codec.maxChannels = qMax(codec.maxChannels, 1);
                }
            }
            continue;
        }

        if (inAfg) {
            if (trimmed.startsWith(QLatin1String("Power states:"))) {
                codec.powerStates = trimmed.mid(13).trimmed();
            } else if (trimmed.startsWith(QLatin1String("Power:"))) {
                static const QRegularExpression actualRe(QStringLiteral("actual=([A-Za-z0-9]+)"));
                static const QRegularExpression settingRe(QStringLiteral("setting=([A-Za-z0-9]+)"));
                const auto am = actualRe.match(trimmed);
                const auto sm = settingRe.match(trimmed);
                if (am.hasMatch()) codec.powerState = am.captured(1);
                else if (sm.hasMatch()) codec.powerState = sm.captured(1);
            }
            continue;
        }

        if (trimmed.startsWith(QLatin1String("rates ["))) {
            const int colon = trimmed.indexOf(QLatin1Char(':'));
            if (colon >= 0) {
                for (const QString &tok : trimmed.mid(colon + 1).split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                    bool ok = false;
                    const quint32 hz = tok.toUInt(&ok, 10);
                    if (ok && hz >= 8000u && hz <= 768000u && !codec.pcmRates.contains(hz))
                        codec.pcmRates.append(hz);
                }
            }
            continue;
        }
        if (trimmed.startsWith(QLatin1String("bits ["))) {
            const int colon = trimmed.indexOf(QLatin1Char(':'));
            if (colon >= 0) {
                for (const QString &tok : trimmed.mid(colon + 1).split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                    bool ok = false;
                    const int bits = tok.toInt(&ok, 10);
                    if (ok && bits >= 8 && bits <= 64 && !codec.pcmBits.contains(bits))
                        codec.pcmBits.append(bits);
                }
            }
            continue;
        }
        if (trimmed.startsWith(QLatin1String("formats ["))) {
            const int colon = trimmed.indexOf(QLatin1Char(':'));
            if (colon >= 0) {
                for (const QString &tok : trimmed.mid(colon + 1).split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                    if (tok.size() <= 16 && !codec.pcmFormats.contains(tok))
                        codec.pcmFormats.append(tok);
                }
            }
            continue;
        }

        if (inPin) {
            if (trimmed.startsWith(QLatin1String("Pin Default "))) {
                const auto pm = pinDefaultRe.match(trimmed);
                if (pm.hasMatch()) {
                    pinMount = pm.captured(1).trimmed();
                    pinDev = pm.captured(2).trimmed();
                    pinLoc1 = pm.captured(3).trimmed();
                    pinLoc2 = pm.captured(4).trimmed();
                }
            } else if (trimmed.startsWith(QLatin1String("Conn ="))) {
                const auto cm = connColorRe.match(trimmed);
                if (cm.hasMatch()) {
                    pinConn = cm.captured(1).trimmed();
                    pinColor = cm.captured(2).trimmed();
                }
            }
        }
    }
    flushPin();

    std::sort(codec.pcmRates.begin(), codec.pcmRates.end());
    std::sort(codec.pcmBits.begin(), codec.pcmBits.end());

    // Collapse duplicate identical pins (e.g. 3 identical HDMI Digital Out jacks).
    QHash<QString, int> counts;
    QStringList order;
    for (const QString &pin : rawPins) {
        if (!counts.contains(pin)) order.append(pin);
        counts[pin] = counts.value(pin, 0) + 1;
    }
    for (const QString &pin : order) {
        const int n = counts.value(pin);
        codec.pins.append(n > 1 ? QStringLiteral("%1 × %2").arg(n).arg(pin) : pin);
    }
}

QString parseAlsaHwParams(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty() || trimmed == QLatin1String("closed")) return {};
    QString format;
    QString channels;
    quint32 rateHz = 0;
    for (const QString &line : trimmed.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QString t = line.trimmed();
        if (t.startsWith(QLatin1String("format:"))) {
            format = t.mid(7).trimmed();
        } else if (t.startsWith(QLatin1String("channels:"))) {
            channels = t.mid(9).trimmed();
        } else if (t.startsWith(QLatin1String("rate:"))) {
            const QString rateToken = t.mid(5).trimmed().section(QLatin1Char(' '), 0, 0);
            bool ok = false;
            const quint32 val = rateToken.toUInt(&ok, 10);
            if (ok && val >= 8000u && val <= 768000u) rateHz = val;
        }
    }
    QStringList parts;
    if (!format.isEmpty()) parts.append(format);
    if (rateHz > 0) parts.append(formatAlsaRates({rateHz}));
    if (!channels.isEmpty()) parts.append(channels + QStringLiteral(" ch"));
    return parts.join(QStringLiteral(" · "));
}

void parseAlsaCardsProc(const QString &text, int cardIndex,
                        QString &idOut, QString &driverOut, QString &longNameOut)
{
    const QStringList lines = text.split(QLatin1Char('\n'));
    static const QRegularExpression headerRe(QStringLiteral("^\\s*([0-9]+)\\s+\\[([^\\]]+)\\]:\\s*(\\S+)\\s*-\\s*(.*)$"));
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const auto m = headerRe.match(lines.at(i));
        if (!m.hasMatch()) continue;
        bool ok = false;
        if (m.captured(1).toInt(&ok) != cardIndex || !ok) continue;
        idOut = m.captured(2).trimmed();
        driverOut = m.captured(3).trimmed();
        if (i + 1 < lines.size() && lines.at(i + 1).startsWith(QLatin1Char(' '))
            && !headerRe.match(lines.at(i + 1)).hasMatch()) {
            longNameOut = lines.at(i + 1).trimmed();
        } else {
            longNameOut = m.captured(4).trimmed();
        }
        return;
    }
}

QVector<AlsaUsbStream> parseAlsaUsbStreamProc(const QString &text)
{
    AlsaUsbStream playback {false, {}, 0, {}};
    AlsaUsbStream capture {true, {}, 0, {}};
    AlsaUsbStream *current = nullptr;

    const QStringList lines = text.split(QLatin1Char('\n'));
    const int limit = qMin<int>(static_cast<int>(lines.size()), 2048);
    for (int i = 0; i < limit; ++i) {
        const QString t = lines.at(i).trimmed();
        if (t == QLatin1String("Playback:")) { current = &playback; continue; }
        if (t == QLatin1String("Capture:")) { current = &capture; continue; }
        if (!current) continue;
        if (t.startsWith(QLatin1String("Format:"))) {
            const QString fmt = t.mid(7).trimmed();
            if (!fmt.isEmpty() && fmt.size() <= 32 && !current->formats.contains(fmt))
                current->formats.append(fmt);
        } else if (t.startsWith(QLatin1String("Channels:"))) {
            bool ok = false;
            const int ch = t.mid(9).trimmed().toInt(&ok);
            if (ok && ch > current->maxChannels && ch <= 64) current->maxChannels = ch;
        } else if (t.startsWith(QLatin1String("Rates:"))) {
            const QString rest = t.mid(6).trimmed();
            static const QRegularExpression separator(QStringLiteral("[,\\s\\-]+"));
            for (const QString &part : rest.split(separator, Qt::SkipEmptyParts)) {
                bool ok = false;
                const quint32 hz = part.toUInt(&ok, 10);
                if (ok && hz >= 8000u && hz <= 768000u && !current->rates.contains(hz))
                    current->rates.append(hz);
            }
        }
    }

    QVector<AlsaUsbStream> out;
    for (AlsaUsbStream *s : {&playback, &capture}) {
        std::sort(s->rates.begin(), s->rates.end());
        if (!s->formats.isEmpty() || !s->rates.isEmpty() || s->maxChannels > 0)
            out.append(std::move(*s));
    }
    return out;
}

QString formatAlsaRates(const QVector<quint32> &rates)
{
    if (rates.isEmpty()) return {};
    const QLocale locale;
    QStringList khz;
    for (const quint32 hz : rates) {
        if (hz % 1000u == 0)
            khz.append(locale.toString(hz / 1000u));
        else
            khz.append(locale.toString(static_cast<double>(hz) / 1000.0, 'f', 1));
    }
    return khz.join(QStringLiteral(" / ")) + QStringLiteral(" kHz");
}

AudioProperties collectAudioProperties(const Device &device)
{
    if (device.category != "audio" && device.subsystem != "sound" && device.subsystem != "hdaudio") return {};
#ifdef QLDM_HAVE_PULSE
    AudioProperties result = Query(device).run();
#else
    AudioProperties result;
    result.applicable = true;
    result.status = {ReadState::Unsupported, {}, 0};
#endif
    collectHdaCodecs(device, result);
    collectAlsaCards(device, result);
    return result;
}
