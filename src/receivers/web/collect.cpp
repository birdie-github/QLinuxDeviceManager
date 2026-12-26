#include "package.h"
#include "serialize.h"
#include <QCoreApplication>
#include <QDateTime>
#include <optional>

namespace WebReport {
namespace {
bool appendBounded(QByteArray &buffer, const QByteArray &chunk)
{
    if (chunk.size() > maxStandalonePayloadBytes - buffer.size())
        return false;
    buffer.append(chunk);
    return true;
}

bool isValidDeviceId(const QString &id)
{
    if (id.size() < 2 || id.at(0) != QLatin1Char('d'))
        return false;
    for (qsizetype i = 1; i < id.size(); ++i)
        if (id.at(i) < QLatin1Char('0') || id.at(i) > QLatin1Char('9'))
            return false;
    return true;
}

} // namespace

StandaloneExportResult collectStandaloneHtml(
    const Collection::Request &request,
    const TreeExportSnapshot &visuals,
    bool redact,
    const std::function<bool(int, int, const Device *)> &progress,
    const std::function<bool()> &cancelled,
    const Collection::Reader &read,
    const SystemProperties &redactionContext)
{
    StandaloneExportResult result;
    result.collection.started = QDateTime::currentDateTimeUtc();
    const auto failEarly = [&](Collection::Status status) {
        result.collection.status = status;
        result.collection.finished = QDateTime::currentDateTimeUtc();
        return result;
    };

    if (request.single.has_value() || !request.selection.valid())
        return failEarly(Collection::Status::InvalidSelection);
    if (!visuals.rows.isEmpty()) {
        if (visuals.rows.size() != request.selection.rows().size())
            return failEarly(Collection::Status::InvalidSelection);
        for (qsizetype i = 0; i < visuals.rows.size(); ++i) {
            const auto &row = request.selection.rows().at(i);
            const auto &visual = visuals.rows.at(i);
            if (visual.depth != row.depth || visual.label != row.label)
                return failEarly(Collection::Status::InvalidSelection);
        }
    }
    if (!standaloneAssetsAvailable())
        return failEarly(Collection::Status::OutputFailed);

    std::optional<Serializer> serializer;
    QByteArray json;
    bool hasDevice = false;

    const auto beginBundle = [&](const SystemProperties &systemSnapshot, bool includeSystem) -> bool {
        serializer.emplace(request.selection, systemSnapshot, redact);
        QJsonObject inv = serializer->inventory(visuals);
        if (inv.isEmpty())
            return false;
        const auto stamp = visuals.capturedAt.isEmpty()
            ? result.collection.started.toString(Qt::ISODate) : visuals.capturedAt;
        inv.insert("metadata", serializer->captureMetadata(visuals, QCoreApplication::applicationVersion(), stamp));
        if (!appendBounded(json, QByteArrayLiteral("{\"inventory\":"))
            || !appendBounded(json, escapeEmbeddedJson(Serializer::encode(inv))))
            return false;
        if (includeSystem) {
            const QJsonObject sys = serializer->system(systemSnapshot);
            if (sys.isEmpty())
                return false;
            if (!appendBounded(json, QByteArrayLiteral(",\"system\":"))
                || !appendBounded(json, escapeEmbeddedJson(Serializer::encode(sys))))
                return false;
        }
        return appendBounded(json, QByteArrayLiteral(",\"devices\":{"));
    };

    if (!request.selection.includeSystem && !beginBundle(redactionContext, false))
        return failEarly(Collection::Status::InvalidSelection);

    Collection::Callbacks callbacks;
    callbacks.progress = progress;
    callbacks.cancelled = cancelled;
    if (request.selection.includeSystem) {
        callbacks.system = [&](const SystemProperties &systemSnapshot) {
            return beginBundle(systemSnapshot, true);
        };
    }
    callbacks.device = [&](int index, const DeviceProperties &snapshot) {
        if (!serializer)
            return false;
        const QJsonObject response = serializer->device(index, snapshot);
        if (response.isEmpty())
            return false;
        const QString id = response.value(QStringLiteral("id")).toString();
        if (!isValidDeviceId(id))
            return false;
        QByteArray prefix;
        if (hasDevice)
            prefix.append(',');
        prefix.append('"');
        prefix.append(id.toLatin1());
        prefix.append("\":");
        if (!appendBounded(json, prefix)
            || !appendBounded(json, escapeEmbeddedJson(Serializer::encode(response))))
            return false;
        hasDevice = true;
        return true;
    };

    result.collection = Collection::run(request, callbacks, read);
    if (result.collection.status != Collection::Status::Complete) {
        json.clear();
        return result;
    }
    // Counts are final only after the last device. Keep streaming the payload
    // and exclude aliases and the optional system read from the denominator.
    const QByteArray summary = QByteArrayLiteral("},\"failed\":") + QByteArray::number(result.collection.failed)
        + QByteArrayLiteral(",\"deviceTotal\":") + QByteArray::number(static_cast<int>(request.selection.devices().size())) + '}';
    if (!serializer || !appendBounded(json, summary)) {
        json.clear();
        result.collection.status = Collection::Status::OutputFailed;
        return result;
    }
    result.html = packageStandaloneHtml(json);
    json.clear();
    json.squeeze();
    if (result.html.isEmpty())
        result.collection.status = Collection::Status::OutputFailed;
    return result;
}

} // namespace WebReport
