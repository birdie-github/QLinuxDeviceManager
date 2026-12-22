#include "internal.h"

#ifdef QLDM_HAVE_DBUS
#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusReply>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <QVariant>
#include <cerrno>
#include <limits>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <utility>

namespace {
using namespace StorageInternal;

// Shared cache-method wait budget; no service activation or authorization dialog.
QDBusMessage healthReply(const QString &path, const QString &iface, QElapsedTimer &budget, Attribute &state)
{
    const auto fail = [&](const Attribute &error) {
        state = error;
        return QDBusMessage();
    };
    if (QThread::currentThread()->isInterruptionRequested())
        return fail(failure(ECANCELED));
    if (!budget.isValid())
        budget.start(); // Begin at the first detailed health query.
    const qint64 remaining = healthQueryBudgetMs - budget.elapsed();
    // Unavailable + ETIMEDOUT on HealthQueryStatus means no request was sent.
    if (remaining <= 0)
        return fail({ReadState::Unavailable, {}, ETIMEDOUT});
    auto message =
        QDBusMessage::createMethodCall("org.freedesktop.UDisks2", path, iface, "SmartGetAttributes");
    message.setAutoStartService(false);
    message.setInteractiveAuthorizationAllowed(false);
    message << QVariant::fromValue(QVariantMap());
    QDBusPendingCallWatcher watcher(
        QDBusConnection::systemBus().asyncCall(message, static_cast<int>(remaining)));
    QEventLoop loop;
    QTimer cancellation;
    cancellation.setInterval(50);
    QObject::connect(&watcher, &QDBusPendingCallWatcher::finished, &loop, &QEventLoop::quit);
    QObject::connect(&cancellation, &QTimer::timeout, &loop, [&] {
        if (QThread::currentThread()->isInterruptionRequested() || budget.elapsed() >= healthQueryBudgetMs)
            loop.quit();
    });
    cancellation.start();
    if (!watcher.isFinished())
        loop.exec();
    if (QThread::currentThread()->isInterruptionRequested())
        return fail(failure(ECANCELED));
    if (!watcher.isFinished())
        return fail(failure(ETIMEDOUT));
    const QDBusMessage reply = watcher.reply();
    if (reply.type() == QDBusMessage::ErrorMessage) {
        const QDBusError error(reply);
        const ReadState readState =
            error.type() == QDBusError::AccessDenied ? ReadState::PermissionDenied
            : error.type() == QDBusError::UnknownMethod || error.type() == QDBusError::UnknownInterface
                ? ReadState::Unsupported
            : error.type() == QDBusError::ServiceUnknown || error.type() == QDBusError::UnknownObject
                ? ReadState::Unavailable
                : ReadState::Error;
        return fail({readState,
                     {},
                     error.type() == QDBusError::NoReply || error.type() == QDBusError::Timeout ||
                             error.type() == QDBusError::TimedOut
                         ? ETIMEDOUT
                         : EIO});
    }
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().size() != 1)
        return fail(failure(EINVAL));
    state = available(QString());
    return reply;
}

// Cache-only method: UDisks2 returns its stored log, without SmartUpdate or tests.
void nvmeAttributes(StorageEntity &entity, QElapsedTimer &budget)
{
    const QString iface = QStringLiteral("org.freedesktop.UDisks2.NVMe.Controller");
    const QString source = entity.id + " : " + iface + ".SmartGetAttributes";
    const auto note = [&](const Attribute &state) {
        field(entity.fields, iface + "/SmartGetAttributes",
              QT_TRANSLATE_NOOP("Storage", "Cached NVMe health details"), state, source,
              Format::HealthQueryStatus);
    };
    Attribute state;
    const QDBusMessage message = healthReply(entity.id, iface, budget, state);
    if (state.state != ReadState::Available) {
        note(state);
        return;
    }
    const QDBusReply<QVariantMap> reply(message);
    if (!reply.isValid()) {
        note(failure(EINVAL));
        return;
    }
    const QVariantMap values = reply.value();
    if (values.size() > 64) {
        note(failure(EOVERFLOW));
        return;
    }
    const auto add = [&](const char *key, const char *label, int type, Format format,
                         bool zeroUnknown = false) {
        const QVariant value = values.value(QLatin1String(key));
        Attribute data;
        if (value.isValid()) {
            if (value.metaType().id() != type)
                data = failure(EINVAL);
            else if (!zeroUnknown || value.toULongLong() != 0)
                data = available(QString::number(value.toULongLong()));
        }
        field(entity.fields, iface + "/SmartGetAttributes/" + QLatin1String(key), label, data,
              source + " : " + QLatin1String(key), format);
    };
    add("avail_spare", QT_TRANSLATE_NOOP("Storage", "Cached available spare"), QMetaType::UChar,
        Format::Percent);
    add("spare_thresh", QT_TRANSLATE_NOOP("Storage", "Cached spare threshold"), QMetaType::UChar,
        Format::Percent);
    add("percent_used", QT_TRANSLATE_NOOP("Storage", "Cached estimated endurance used"), QMetaType::UChar,
        Format::Percent);
    add("total_data_read", QT_TRANSLATE_NOOP("Storage", "Cached total data read"), QMetaType::ULongLong,
        Format::Bytes);
    add("total_data_written", QT_TRANSLATE_NOOP("Storage", "Cached total data written"), QMetaType::ULongLong,
        Format::Bytes);
    add("ctrl_busy_time", QT_TRANSLATE_NOOP("Storage", "Cached controller busy time"), QMetaType::ULongLong,
        Format::Minutes);
    add("power_cycles", QT_TRANSLATE_NOOP("Storage", "Cached power cycles"), QMetaType::ULongLong,
        Format::Count);
    add("unsafe_shutdowns", QT_TRANSLATE_NOOP("Storage", "Cached unsafe shutdowns"), QMetaType::ULongLong,
        Format::Count);
    add("media_errors", QT_TRANSLATE_NOOP("Storage", "Cached media and data integrity errors"),
        QMetaType::ULongLong, Format::Count);
    add("num_err_log_entries", QT_TRANSLATE_NOOP("Storage", "Cached error information log entries"),
        QMetaType::ULongLong, Format::Count);
    add("wctemp", QT_TRANSLATE_NOOP("Storage", "Cached warning temperature threshold"), QMetaType::UShort,
        Format::Kelvin, true);
    add("cctemp", QT_TRANSLATE_NOOP("Storage", "Cached critical temperature threshold"), QMetaType::UShort,
        Format::Kelvin, true);
    add("warning_temp_time", QT_TRANSLATE_NOOP("Storage", "Cached time above warning temperature"),
        QMetaType::UInt, Format::Minutes);
    add("critical_temp_time", QT_TRANSLATE_NOOP("Storage", "Cached time above critical temperature"),
        QMetaType::UInt, Format::Minutes);

    const QVariant sensors = values.value("temp_sensors");
    const char *const labels[] = {QT_TRANSLATE_NOOP("Storage", "Cached temperature sensor 1"),
                                  QT_TRANSLATE_NOOP("Storage", "Cached temperature sensor 2"),
                                  QT_TRANSLATE_NOOP("Storage", "Cached temperature sensor 3"),
                                  QT_TRANSLATE_NOOP("Storage", "Cached temperature sensor 4"),
                                  QT_TRANSLATE_NOOP("Storage", "Cached temperature sensor 5"),
                                  QT_TRANSLATE_NOOP("Storage", "Cached temperature sensor 6"),
                                  QT_TRANSLATE_NOOP("Storage", "Cached temperature sensor 7"),
                                  QT_TRANSLATE_NOOP("Storage", "Cached temperature sensor 8")};
    // Accept Qt's typed list or a lazy D-Bus argument; decode at most eight items.
    Attribute sensorState;
    QVector<quint16> temperatures;
    if (sensors.isValid()) {
        if (sensors.metaType().id() == qMetaTypeId<QList<quint16>>()) {
            temperatures = sensors.value<QList<quint16>>();
            sensorState = temperatures.size() > 8 ? failure(EOVERFLOW) : available(QString());
        } else if (sensors.metaType().id() != qMetaTypeId<QDBusArgument>())
            sensorState = failure(EINVAL);
        else {
            const QDBusArgument array = sensors.value<QDBusArgument>();
            if (array.currentSignature() != "aq")
                sensorState = failure(EINVAL);
            else {
                array.beginArray();
                while (!array.atEnd() && temperatures.size() < 8) {
                    quint16 kelvin = 0;
                    array >> kelvin;
                    temperatures.append(kelvin);
                }
                if (!array.atEnd())
                    sensorState = failure(EOVERFLOW);
                else
                    sensorState = available(QString());
                array.endArray();
            }
        }
    }
    for (int i = 0; i < 8; ++i) {
        Attribute data = sensorState.state == ReadState::Available ? Attribute() : sensorState;
        if (sensorState.state == ReadState::Available && i < temperatures.size() && temperatures.at(i) != 0)
            data = available(QString::number(temperatures.at(i)));
        field(entity.fields, iface + "/SmartGetAttributes/temp_sensors/" + QString::number(i + 1), labels[i],
              data, source + QStringLiteral(" : temp_sensors[%1]").arg(i), Format::Kelvin);
    }
}

void ataAttributes(StorageEntity &entity, QElapsedTimer &budget)
{
    const QString iface = QStringLiteral("org.freedesktop.UDisks2.Drive.Ata");
    const QString source = entity.id + " : " + iface + ".SmartGetAttributes";
    const auto note = [&](const Attribute &state) {
        field(entity.fields, iface + "/SmartGetAttributes",
              QT_TRANSLATE_NOOP("Storage", "Cached ATA SMART attributes"), state, source,
              Format::HealthQueryStatus);
    };
    Attribute state;
    const QDBusMessage reply = healthReply(entity.id, iface, budget, state);
    if (state.state != ReadState::Available) {
        note(state);
        return;
    }
    const QVariant value = reply.arguments().constFirst();
    if (value.metaType().id() != qMetaTypeId<QDBusArgument>()) {
        note(failure(EINVAL));
        return;
    }
    const QDBusArgument array = value.value<QDBusArgument>();
    if (array.currentSignature() != "a(ysqiiixia{sv})") {
        note(failure(EINVAL));
        return;
    }
    QVector<AtaSmartAttribute> attributes;
    QSet<quint8> ids;
    array.beginArray();
    while (!array.atEnd()) {
        if (QThread::currentThread()->isInterruptionRequested()) {
            state = failure(ECANCELED);
            break;
        }
        if (attributes.size() >= 256) {
            state = failure(EOVERFLOW);
            break;
        }
        AtaSmartAttribute attribute;
        QVariantMap expansion;
        array.beginStructure();
        array >> attribute.id >> attribute.name >> attribute.flags >> attribute.current >> attribute.worst >>
            attribute.threshold >> attribute.interpreted >> attribute.unit >> expansion;
        array.endStructure();
        const auto normalized = [](qint32 number) { return number >= -1 && number <= 255; };
        if (attribute.name.toUtf8().size() > 128 || expansion.size() > 64) {
            state = failure(EOVERFLOW);
            break;
        }
        if (ids.contains(attribute.id) || !normalized(attribute.current) || !normalized(attribute.worst) ||
            !normalized(attribute.threshold) || attribute.unit < 0) {
            state = failure(EINVAL);
            break;
        }
        ids.insert(attribute.id);
        attributes.append(std::move(attribute));
    }
    array.endArray();
    if (state.state != ReadState::Available) {
        note(state);
        return;
    }
    if (attributes.isEmpty()) {
        note({});
        return;
    }
    entity.ataAttributes = std::move(attributes); // Publish complete, validated list only.
}
} // namespace

namespace StorageInternal {
void addServiceHealth(StorageEntity &entity, const StorageInterfaces &interfaces, const QString &prefix,
                      QElapsedTimer &healthBudget)
{
    const auto copy = [&](const char *iface, const char *key, const char *label, Format format = Format::Text,
                          bool zeroUnknown = false) {
        serviceField(entity, interfaces.value(prefix + QLatin1String(iface)), prefix + QLatin1String(iface),
                     key, label, format, zeroUnknown);
    };
    const bool ata = interfaces.contains(prefix + "Drive.Ata");
    const bool nvme = interfaces.contains(prefix + "NVMe.Controller");
    if (ata || nvme) {
        const QString iface = ata ? "Drive.Ata" : "NVMe.Controller";
        const QVariantMap health = interfaces.value(prefix + iface);
        if (ata) {
            copy("Drive.Ata", "SmartSupported", QT_TRANSLATE_NOOP("Storage", "ATA SMART supported"),
                 Format::Boolean);
            copy("Drive.Ata", "SmartEnabled", QT_TRANSLATE_NOOP("Storage", "ATA SMART enabled"),
                 Format::Boolean);
        }
        // Validate the D-Bus uint64 once before exposing any cached assessment.
        const QVariant updated = health.value("SmartUpdated");
        Attribute stamp;
        if (updated.isValid()) {
            if (updated.metaType().id() != QMetaType::ULongLong)
                stamp = failure(EINVAL);
            else if (const auto seconds = updated.toULongLong()) {
                stamp = seconds > quint64(std::numeric_limits<qint64>::max() / 1000)
                    ? failure(EOVERFLOW) : available(QString::number(seconds));
            }
        }
        field(entity.fields, prefix + iface + "/SmartUpdated",
              QT_TRANSLATE_NOOP("Storage", "Cached health updated"), stamp,
              entity.id + " : " + prefix + iface + ".SmartUpdated", Format::Epoch);
        if (stamp.state == ReadState::Available) {
            serviceField(entity, health, prefix + iface, "SmartTemperature",
                         QT_TRANSLATE_NOOP("Storage", "Cached temperature"), Format::Kelvin, true);
            if (ata) {
                copy("Drive.Ata", "SmartPowerOnSeconds", QT_TRANSLATE_NOOP("Storage", "Cached power-on time"),
                     Format::Seconds, true);
                copy("Drive.Ata", "SmartFailing",
                     QT_TRANSLATE_NOOP("Storage", "Cached ATA failure prediction"), Format::AtaHealth);
                for (const auto &pair :
                     {qMakePair("SmartNumBadSectors", QT_TRANSLATE_NOOP("Storage", "Cached bad sectors")),
                      qMakePair("SmartNumAttributesFailing",
                                QT_TRANSLATE_NOOP("Storage", "Cached failing attributes")),
                      qMakePair("SmartNumAttributesFailedInThePast",
                                QT_TRANSLATE_NOOP("Storage", "Cached attributes failed in the past"))}) {
                    const QVariant count = health.value(QLatin1String(pair.first));
                    const int type = QLatin1String(pair.first) == QLatin1String("SmartNumBadSectors")
                                         ? QMetaType::LongLong
                                         : QMetaType::Int;
                    Attribute data;
                    if (count.isValid()) {
                        if (count.metaType().id() != type || count.toLongLong() < -1)
                            data = failure(EINVAL);
                        else if (count.toLongLong() >= 0)
                            data = available(QString::number(count.toLongLong()));
                    }
                    field(entity.fields, prefix + "Drive.Ata/" + QLatin1String(pair.first), pair.second, data,
                          entity.id + " : " + prefix + "Drive.Ata." + QLatin1String(pair.first),
                          Format::Count);
                }
                ataAttributes(entity, healthBudget);
            } else {
                copy("NVMe.Controller", "SmartCriticalWarning",
                     QT_TRANSLATE_NOOP("Storage", "Cached NVMe critical warnings"), Format::NvmeHealth);
                copy("NVMe.Controller", "SmartPowerOnHours",
                     QT_TRANSLATE_NOOP("Storage", "Cached power-on time"), Format::Hours, true);
                nvmeAttributes(entity, healthBudget);
            }
        } else {
            field(entity.fields, "health", QT_TRANSLATE_NOOP("Storage", "Cached health"), {},
                  entity.id + " : " + prefix + iface + ".SmartUpdated (never updated or unavailable)");
        }
    } else if (interfaces.contains(prefix + "Drive")) {
        field(entity.fields, "health", QT_TRANSLATE_NOOP("Storage", "Cached health"),
              {ReadState::Unsupported, {}, 0},
              entity.id + " : UDisks2 (no supported ATA or NVMe health interface)");
    }
}

// Worker-only optional read. Share a time budget across related drives, bound
// output, and never treat a JSON error envelope as a successful attribute read.
void smartctlCounters(StorageEntity &entity, const StorageObjects &objects,
                      const QMap<QString, QString> &blocks, QElapsedTimer &budget)
{
    const auto tr = [](const char *text) { return QCoreApplication::translate("Storage", text); };
    bool needed = false;
    for (const AtaSmartAttribute &attribute : entity.ataAttributes)
        needed = needed || attribute.supportsRawLbaCounter();
    if (!needed) return;
    entity.ataCounterStatus = tr("No usable raw counters returned by smartctl.");
    const QString executable = QStandardPaths::findExecutable(QStringLiteral("smartctl"),
        {QStringLiteral("/usr/sbin"), QStringLiteral("/usr/bin"), QStringLiteral("/sbin"), QStringLiteral("/bin")});
    if (executable.isEmpty()) {
        entity.ataCounterStatus = tr("smartctl is not installed (optional smartmontools package).");
        return;
    }
    QString device, nativePath;
    quint64 deviceNumber = 0;
    for (auto it = objects.cbegin(); it != objects.cend(); ++it) {
        const auto &interfaces = it.value();
        const QVariantMap block = interfaces.value("org.freedesktop.UDisks2.Block");
        if (!blocks.contains(it.key().path()) || interfaces.contains("org.freedesktop.UDisks2.Partition")
            || objectPath(block.value("Drive")) != entity.id) continue;
        QByteArray bytes = block.value("Device").toByteArray();
        if (bytes.endsWith('\0')) bytes.chop(1);
        if (bytes.contains('\0')) continue;
        device = QString::fromUtf8(bytes);
        nativePath = blocks.value(it.key().path());
        deviceNumber = block.value("DeviceNumber").toULongLong();
        break;
    }
    struct stat before{};
    if (!device.startsWith("/dev/") || stat(device.toUtf8().constData(), &before) != 0
        || !S_ISBLK(before.st_mode) || static_cast<quint64>(before.st_rdev) != deviceNumber) return;
    const auto sameDevice = [&] {
        struct stat now{};
        return stat(device.toUtf8().constData(), &now) == 0 && S_ISBLK(now.st_mode)
            && now.st_rdev == before.st_rdev && now.st_ino == before.st_ino && now.st_dev == before.st_dev
            && QFileInfo(QStringLiteral("/sys/dev/block/%1:%2").arg(major(now.st_rdev)).arg(minor(now.st_rdev)))
                .canonicalFilePath() == nativePath;
    };
    if (!sameDevice()) return;
    if (!budget.isValid()) budget.start();
    constexpr int timeoutMs = 5000, outputLimit = 1024 * 1024;
    if (budget.elapsed() >= timeoutMs || QThread::currentThread()->isInterruptionRequested()) return;
    QProcess process;
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    process.start(executable, {"-j", "-a", "-n", "standby", device});
    QByteArray output;
    while (process.state() != QProcess::NotRunning) {
        process.waitForFinished(50);
        output += process.readAllStandardOutput();
        if (output.size() > outputLimit || budget.elapsed() >= timeoutMs
            || QThread::currentThread()->isInterruptionRequested()) {
            process.kill();
            process.waitForFinished(1000);
            entity.ataCounterStatus = tr("smartctl query timed out, was cancelled, or exceeded its output limit.");
            return;
        }
    }
    output += process.readAllStandardOutput();
    if (output.size() > outputLimit || process.exitStatus() != QProcess::NormalExit || !sameDevice()) return;
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(output, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) return;
    const QJsonObject json = document.object();
    const int status = json.value("smartctl").toObject().value("exit_status").toInt(-1);
    // Bit 2 may concern an optional log requested by -a; a valid attributes
    // table can still be usable. Bits 3..7 are health findings, not read failures.
    if (status < 0 || status > 255 || (status & 3) || process.exitCode() != status) {
        entity.ataCounterStatus = tr("smartctl could not read the drive. Device permissions (root/sudo), "
                                   "standby mode, or an unsupported command may prevent access.");
        return;
    }
    const QJsonArray table = json.value("ata_smart_attributes").toObject().value("table").toArray();
    if (table.isEmpty() || table.size() > 256) return;
    QMap<int, QString> counters;
    for (const QJsonValue &entry : table) {
        const QJsonObject item = entry.toObject();
        const int id = item.value("id").toInt(-1);
        if (id != 241 && id != 242) continue;
        if (counters.contains(id)) return;
        const QJsonValue raw = item.value("raw").toObject().value("value");
        if (!raw.isDouble()) return;
        const double number = raw.toDouble(-1);
        // ATA raw counters have at most 48 bits, exactly representable in JSON doubles.
        if (!(number >= 0 && number <= 281474976710655.0)) return;
        const quint64 integer = static_cast<quint64>(number);
        if (static_cast<double>(integer) != number) return;
        counters.insert(id, QString::number(integer));
    }
    for (AtaSmartAttribute &attribute : entity.ataAttributes) {
        if (!attribute.supportsRawLbaCounter()) continue;
        if (!counters.contains(attribute.id)) continue;
        attribute.rawCounter = counters.value(attribute.id);
        attribute.rawSource = executable + " -j -a -n standby " + device
            + " : ata_smart_attributes.table : ID " + QString::number(attribute.id);
    }
}
} // namespace StorageInternal
#endif
