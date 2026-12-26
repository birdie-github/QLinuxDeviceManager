#include "server.h"
#include <QJsonObject>
#include <QMutexLocker>
#include <algorithm>
#include <utility>

namespace WebReport {

bool WebServer::JobProgress::update(int step, int count, const Device *device)
{
    if (cancelled.load() || QThread::currentThread()->isInterruptionRequested())
        return false;
    QMutexLocker lock(&mutex);
    completed = step;
    total = count;
    current = device && !hideNames
        ? treeExportLine(device->name.isEmpty() ? device->path : device->name) : QString();
    return true;
}

WebServer::Worker::Worker(const WebServerConfig &config)
    : config_(config), reader_(config.deviceReader ? config.deviceReader : Collection::Reader(collectDeviceProperties))
{
}

void WebServer::Worker::submit(WorkRequest work)
{
    request.emplace(std::move(work));
    start();
}

void WebServer::Worker::run()
{
    result.emplace(std::visit([this](const auto &work) -> WorkResult {
        return execute(work);
    }, std::as_const(*request)));
}

WebServer::DeviceResult WebServer::Worker::execute(const DeviceRequest &work)
{
    DeviceResult output;
    Collection::Request req;
    req.selection = work.snapshot->selection;
    req.single = work.index;
    req.timeoutMs = std::min(config_.scopeTimeoutMs, 60000);
    Collection::Callbacks cb;
    cb.cancelled = [this] { return isInterruptionRequested(); };
    cb.device = [&](int idx, const DeviceProperties &snapshot) {
        const QJsonObject obj = work.snapshot->serializer->device(idx, snapshot);
        if (obj.isEmpty())
            return false;
        output.json = Serializer::encode(obj);
        output.available = (snapshot.state == ReadState::Available);
        return true;
    };
    const auto res = Collection::run(req, cb, reader_);
    if (res.status != Collection::Status::Complete)
        return {};
    return output;
}

WebServer::ScopeResult WebServer::Worker::execute(const ScopeRequest &work)
{
    ScopeResult output;
    const auto &selection = work.snapshot->selection;
    const auto &systemJson = work.snapshot->systemJson;
    const auto maxPayloadBytes = config_.maxCacheBytes;
    const auto isCancelled = [&] { return isInterruptionRequested() || work.progress->cancelled.load(); };
    if (maxPayloadBytes <= 0) {
        output.collection.status = Collection::Status::OutputFailed;
        return output;
    }
    Collection::Request req;
    req.selection = selection;
    req.selection.includeSystem = false; // System JSON already collected for this revision.
    req.timeoutMs = config_.scopeTimeoutMs;

    QByteArray devicesJson;
    devicesJson.append('{');
    bool firstDevice = true;

    Collection::Callbacks cb;
    cb.cancelled = isCancelled;
    cb.progress = [&](int step, int total, const Device *device) {
        return work.progress->update(step, total, device);
    };
    cb.device = [&](int idx, const DeviceProperties &snapshot) {
        if (isCancelled())
            return false;
        const QJsonObject obj = work.snapshot->serializer->device(idx, snapshot);
        if (obj.isEmpty())
            return false;
        const QString id = deviceId(idx);
        if (obj.value(QStringLiteral("id")) != id)
            return false;
        const QByteArray encoded = Serializer::encode(obj);
        if (encoded.size() + 32 > maxPayloadBytes - devicesJson.size())
            return false;
        if (!firstDevice)
            devicesJson.append(',');
        devicesJson.append('"');
        devicesJson.append(id.toLatin1());
        devicesJson.append("\":");
        devicesJson.append(encoded);
        firstDevice = false;
        const bool available = snapshot.state == ReadState::Available;
        if (available)
            output.cache.insert(idx, encoded);
        QMutexLocker lock(&work.progress->mutex);
        ++work.progress->completed;
        if (!available)
            ++work.progress->failed;
        return true;
    };

    output.collection = Collection::run(req, cb, reader_);
    if (output.collection.status != Collection::Status::Complete)
        return output;
    devicesJson.append('}');

    QJsonObject header{
        {"job", work.jobId},
        {"revision", work.snapshot->revision},
        {"status", QStringLiteral("complete")},
        {"completed", output.collection.completed},
        {"failed", output.collection.failed},
        {"total", output.collection.total},
        {"deviceTotal", static_cast<int>(selection.devices().size())},
    };
    QByteArray prefix = Serializer::encode(header);
    if (prefix.isEmpty() || !prefix.endsWith('}')) {
        output.collection.status = Collection::Status::OutputFailed;
        return output;
    }
    prefix.chop(1);
    // Account for the entire envelope, including the system summary.
    const qsizetype overhead = systemJson.isEmpty() ? 12 : 22;
    if (prefix.size() > maxPayloadBytes - overhead
        || systemJson.size() > maxPayloadBytes - overhead - prefix.size()
        || devicesJson.size() > maxPayloadBytes - overhead - prefix.size() - systemJson.size()) {
        output.collection.status = Collection::Status::OutputFailed;
        return output;
    }
    output.json.reserve(prefix.size() + systemJson.size() + devicesJson.size() + overhead);
    output.json.append(prefix);
    if (!systemJson.isEmpty()) {
        output.json.append(",\"system\":");
        output.json.append(systemJson);
    }
    output.json.append(",\"devices\":");
    output.json.append(devicesJson);
    output.json.append('}');
    return output;
}

StandaloneExportResult WebServer::Worker::execute(const ExportRequest &work)
{
    Collection::Request req;
    req.selection = work.selection;
    req.timeoutMs = config_.scopeTimeoutMs;
    // Offline packaging always excludes local EFI values, even for unredacted downloads.
    return collectStandaloneReport(work.format, req, work.visuals, work.redact,
        [&](int step, int total, const Device *device) { return work.progress->update(step, total, device); },
        [&] { return isInterruptionRequested() || work.progress->cancelled.load(); }, reader_, work.snapshot->system);
}

} // namespace WebReport
