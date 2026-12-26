#include "server.h"
#include "receivers/reportexport.h"
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <utility>

namespace WebReport {

void WebServer::clearSessionJobs()
{
    // A queued bulk job may be waiting behind an unrelated device read.
    if (bulkBusy() && !pendingBulk_) worker_.requestInterruption();
    pendingBulk_.reset();
    exportExpiry_.stop();
    scopeJob_.stop(QStringLiteral("cancelled"));
    exportJob_.stop(QStringLiteral("cancelled"));
    scopeJob_ = {};
    exportJob_ = {};
}

WebServer::JobState WebServer::newJob(int devices, bool system, bool redact) const
{
    JobState job;
    job.jobId = QString::fromLatin1(randomHex(12));
    job.revision = currentRevision();
    job.status = QStringLiteral("running");
    job.deviceTotal = devices;
    job.progress = std::make_shared<JobProgress>();
    job.progress->total = devices + int(system);
    job.progress->hideNames = config_.redact || redact;
    return job;
}

QByteArray WebServer::JobState::json(const QString &filename) const
{
    QJsonObject reply{{"job", jobId}, {"revision", revision}, {"status", status},
                      {"deviceTotal", deviceTotal}, {"message", message}};
    if (!filename.isEmpty())
        reply.insert("filename", filename);
    {
        QMutexLocker lock(&progress->mutex);
        reply.insert("completed", progress->completed);
        reply.insert("failed", progress->failed);
        reply.insert("total", progress->total);
        reply.insert("current", running() ? progress->current : QString());
    }
    return Serializer::encode(reply);
}

void WebServer::JobState::stop(const QString &reason)
{
    if (!progress)
        return;
    progress->cancelled.store(true);
    status = reason;
    payload.clear();
}

bool WebServer::JobState::finish(const Progress &source, const Collection::Result &result, QByteArray &&data)
{
    // Each attempt owns a distinct progress object, even on the same revision.
    if (progress != source || !running())
        return false;
    if (result.status == Collection::Status::Cancelled)
        status = QStringLiteral("cancelled");
    else if (result.status != Collection::Status::Complete || data.isEmpty())
        status = QStringLiteral("failed");
    else {
        status = QStringLiteral("complete");
        payload = std::move(data);
        progress->completed = result.completed;
        progress->failed = result.failed;
        progress->total = result.total;
    }
    return true;
}

void WebServer::handleJob(QTcpSocket *socket, const HttpRequest &req, bool scope)
{
    const bool cancel = req.path.endsWith(QLatin1String("/cancel"));
    const bool headOnly = req.method == "HEAD";
    if (cancel != (req.method == "POST")) {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", cancel ? "Use POST\n" : "Use GET\n"));
        return;
    }
    if (cancel && !hasValidCsrf(req)) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Invalid CSRF token\n"));
        return;
    }
    JobState &job = scope ? scopeJob_ : exportJob_;
    const int start = scope ? 11 : 12;
    const auto id = req.path.mid(start, req.path.size() - start - (cancel ? 7 : 0));
    if (!job.progress || job.jobId != id) {
        sendResponse(socket, plainResponse(404, "Not Found", scope ? "Unknown scope job\n" : "Unknown export job\n"), headOnly);
        return;
    }
    if (cancel) {
        if (job.running()) {
            // A queued job may be waiting for an unrelated device read.
            if (pendingBulk_)
                pendingBulk_.reset();
            else
                worker_.requestInterruption();
            job.stop(QStringLiteral("cancelled"));
        } else if (!scope && !job.payload.isEmpty()) {
            exportExpiry_.stop();
            job.stop(QStringLiteral("cancelled"));
        }
        sendResponse(socket, jsonResponse(200, "OK",
            Serializer::encode(QJsonObject{{"job", id}, {"status", QStringLiteral("cancelled")}})));
        return;
    }
    const auto body = scope && !job.payload.isEmpty() ? job.payload
        : job.json(scope ? QString() : exportJob_.filename);
    sendResponse(socket, jsonResponse(200, "OK", body), headOnly);
}

void WebServer::handleJobStart(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method != "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use POST\n"));
        return;
    }
    if (!hasValidCsrf(req)) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Invalid CSRF token\n"));
        return;
    }
    const QJsonObject body = QJsonDocument::fromJson(req.body).object();
    const QString rev = body.value(QStringLiteral("revision")).toString();
    if (!snapshot_ || rev != currentRevision()) {
        sendResponse(socket, jsonResponse(200, "OK",
            Serializer::encode(QJsonObject{{"status", QStringLiteral("stale")},
                                           {"error", QStringLiteral("stale")},
                                           {"revision", currentRevision()}})));
        return;
    }

    const auto busy = [&] {
        sendResponse(socket, jsonResponse(409, "Conflict",
            Serializer::encode(QJsonObject{{"status", QStringLiteral("failed")},
                                           {"error", QStringLiteral("busy")},
                                           {"message", QStringLiteral("Another bulk collection or export is already in progress.")}})));
    };
    if (req.path == QLatin1String("/api/scope")) {
        if (exportJob_.running())
            return busy();
        if (!scopeJob_.running() && scopeJob_.status != QLatin1String("complete")) {
            scopeJob_ = newJob(static_cast<int>(snapshot_->selection.devices().size()), false, false);
            pendingBulk_ = ScopeRequest{snapshot_, scopeJob_.jobId, scopeJob_.progress};
            pumpWorker();
        }
        // The browser consumes an already-complete response without polling.
        const auto bodyJson = scopeJob_.payload.isEmpty() ? scopeJob_.json() : scopeJob_.payload;
        sendResponse(socket, jsonResponse(202, "Accepted", bodyJson));
        return;
    }

    ReportExportOptions opts;
    const auto format = body.value("format").toString(opts.html ? QStringLiteral("html") : QStringLiteral("text"));
    if (format != QLatin1String("text") && format != QLatin1String("html")) {
        sendResponse(socket, plainResponse(400, "Bad Request", "Invalid export format\n"));
        return;
    }
    opts.html = format == QLatin1String("html");
    opts.includeSystem = body.value("includeSystem").toBool(opts.includeSystem);
    opts.includeTree = body.value("includeTree").toBool(opts.includeTree);
    opts.detailed = body.value("detailed").toBool(opts.detailed);
    opts.redactPrivate = body.value("redact").toBool(opts.redactPrivate);
    opts.includeIcons = body.value("includeIcons").toBool(opts.includeIcons);
    opts.normalize();
    if (!opts.valid()) {
        sendResponse(socket, plainResponse(400, "Bad Request", "Select at least System Information or Device Tree\n"));
        return;
    }

    if (exportJob_.running() || (opts.detailed && scopeJob_.running()))
        return busy();

    Collection::Selection exportSel;
    TreeExportSnapshot exportVis;
    if (opts.includeTree) {
        const auto query = treeExportLine(body.value("query").toString().trimmed()).left(256);
        if (!snapshot_->exportTree(query, opts.includeIcons, opts.detailed ? &exportSel : nullptr, exportVis)) {
            sendResponse(socket, jsonResponse(500, "Internal Server Error",
                Serializer::encode(QJsonObject{{"status", QStringLiteral("failed")},
                                               {"message", QStringLiteral("Could not build export tree selection.")}})));
            return;
        }
        if (opts.detailed && !opts.includeSystem && exportSel.devices().isEmpty()) {
            sendResponse(socket, jsonResponse(200, "OK",
                Serializer::encode(QJsonObject{
                    {"status", QStringLiteral("failed")},
                    {"error", QStringLiteral("empty")},
                    {"message", QStringLiteral("The selected device tree contains no devices to export.")}})));
            return;
        }
    }
    exportSel.includeSystem = opts.includeSystem;

    ExportJobState job{
        newJob(static_cast<int>(exportSel.devices().size()), opts.detailed && opts.includeSystem, opts.redactPrivate),
        opts.baseName() + (opts.html ? QStringLiteral(".html") : QStringLiteral(".txt")),
        opts.html ? QByteArrayLiteral("text/html; charset=utf-8") : QByteArrayLiteral("text/plain; charset=utf-8")
    };

    if (!opts.detailed) {
        ReportExportData data;
        data.capturedAt = snapshot_->visuals.capturedAt;
        data.appVersion = QCoreApplication::applicationVersion();
        if (opts.includeSystem || opts.redactPrivate) data.system = snapshot_->system;
        if (opts.includeTree) data.tree = exportVis;

        QByteArray payload = opts.html ? buildReportHtml(data, opts) : buildReportText(data, opts);
        if (payload.isEmpty()) {
            sendResponse(socket, jsonResponse(500, "Internal Server Error",
                Serializer::encode(QJsonObject{{"status", QStringLiteral("failed")},
                                               {"message", QStringLiteral("Could not generate export report.")}})));
            return;
        }

        job.status = QStringLiteral("complete");
        job.payload = std::move(payload);
    } else {
        pendingBulk_ = ExportRequest{std::move(exportSel), std::move(exportVis), opts.redactPrivate,
                                     job.progress, snapshot_};
    }
    exportExpiry_.stop();
    exportJob_ = std::move(job);
    if (!exportJob_.payload.isEmpty()) exportExpiry_.start();
    if (opts.detailed)
        pumpWorker();
    sendResponse(socket, jsonResponse(opts.detailed ? 202 : 200, opts.detailed ? "Accepted" : "OK",
                                      exportJob_.json(exportJob_.filename)));
}

void WebServer::handleExportFile(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method == "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use GET\n"));
        return;
    }
    const bool headOnly = (req.method == "HEAD");
    // Path: "/api/export/<jobId>/file"
    if (req.path.size() <= 17) {
        sendResponse(socket, plainResponse(404, "Not Found", "Export file unavailable\n"), headOnly);
        return;
    }
    const QString jobId = req.path.mid(12, req.path.size() - 12 - 5);
    if (exportJob_.jobId != jobId || exportJob_.payload.isEmpty()) {
        sendResponse(socket, plainResponse(404, "Not Found", "Export file unavailable\n"), headOnly);
        return;
    }
    HttpResponse resp{200, "OK", exportJob_.contentType, exportJob_.payload, {}};
    const auto filename = exportJob_.filename;
    if (!headOnly) {
        exportExpiry_.stop();
        exportJob_ = {};
    }
    resp.extraHeaders.append({QByteArrayLiteral("Content-Disposition"),
                              QByteArrayLiteral("attachment; filename=\"") + filename.toLatin1() + "\""});
    sendResponse(socket, resp, headOnly);
}

void WebServer::pumpWorker()
{
    // finished() is queued. Never replace a request before its result is consumed.
    if (shutdownRequested_ || worker_.request)
        return;
    if (refreshPending_) {
        refreshPending_ = false;
        worker_.submit(RefreshRequest{previousDevices_, generation_, config_.showAll, config_.redact});
    } else if (pendingBulk_) {
        worker_.submit(std::move(*pendingBulk_));
        pendingBulk_.reset();
    } else {
        startNextDeviceJob();
    }
}

void WebServer::startNextDeviceJob()
{
    while (!deviceQueue_.isEmpty()) {
        PendingSocketReply next = deviceQueue_.dequeue();
        if (!next.socket)
            continue;
        const QString id = deviceId(next.deviceIndex);
        if (!snapshot_ || next.revision != currentRevision()) {
            sendResponse(next.socket, jsonResponse(200, "OK", staleJson(id)), next.headOnly);
            continue;
        }
        evictExpiredCache();
        const auto cached = deviceCache_.constFind(next.deviceIndex);
        if (cached != deviceCache_.cend()) {
            sendResponse(next.socket, jsonResponse(200, "OK", cached->json), next.headOnly);
            continue;
        }
        activeDeviceReply_ = next;
        worker_.submit(DeviceRequest{snapshot_, next.deviceIndex});
        return;
    }
}

void WebServer::onWorkerFinished()
{
    worker_.wait();
    auto request = std::exchange(worker_.request, std::nullopt);
    auto result = std::exchange(worker_.result, std::nullopt);
    if (shutdownRequested_)
        return;
    if (!result) {
        // A shutdown discarded the result before this queued signal arrived.
        if (!snapshot_ && !refreshWaiters_.isEmpty())
            refreshPending_ = true;
        pumpWorker();
        return;
    }

    if (auto *refresh = std::get_if<RefreshResult>(&*result)) {
        // Superseded runs leave all waiters for the latest options.
        if (!refreshPending_) {
            snapshot_ = std::move(refresh->snapshot);
            if (snapshot_)
                previousDevices_ = {};
            const auto response = snapshot_ ? jsonResponse(200, "OK", snapshot_->inventoryJson)
                : jsonResponse(500, "Internal Server Error", Serializer::encode(QJsonObject{
                    {"error", QStringLiteral("missing")}, {"message", refresh->error}}));
            for (const auto &waiter : std::exchange(refreshWaiters_, {}))
                if (waiter.socket)
                    sendResponse(waiter.socket, response, waiter.headOnly);
        }
    } else if (auto *device = std::get_if<DeviceResult>(&*result)) {
        const auto reply = std::exchange(activeDeviceReply_, {});
        const QString id = deviceId(reply.deviceIndex);
        if (reply.socket) {
            if (!snapshot_ || reply.revision != currentRevision()) {
                sendResponse(reply.socket, jsonResponse(200, "OK", staleJson(id)), reply.headOnly);
            } else if (!device->json.isEmpty()) {
                if (device->available)
                    storeCachedDevice(reply.deviceIndex, device->json);
                sendResponse(reply.socket, jsonResponse(200, "OK", device->json), reply.headOnly);
            } else {
                sendResponse(reply.socket, jsonResponse(503, "Service Unavailable",
                    errorJson(id, QStringLiteral("Device query cancelled or failed"))), reply.headOnly);
            }
        }
    } else if (auto *scope = std::get_if<ScopeResult>(&*result)) {
        const auto &work = std::get<ScopeRequest>(*request);
        if (scopeJob_.finish(work.progress, scope->collection, std::move(scope->json))) {
            if (scopeJob_.status == QLatin1String("complete")) {
                for (auto it = scope->cache.cbegin(); it != scope->cache.cend(); ++it)
                    storeCachedDevice(it.key(), it.value());
            } else if (scopeJob_.status == QLatin1String("failed")) {
                scopeJob_.message = collectionFailureMessage(scope->collection.status, CollectionPurpose::Scope);
            }
        }
    } else {
        const auto &work = std::get<ExportRequest>(*request);
        auto &report = std::get<StandaloneExportResult>(*result);
        if (exportJob_.finish(work.progress, report.collection, std::move(report.html))) {
            if (!exportJob_.payload.isEmpty())
                exportExpiry_.start();
            else if (exportJob_.status == QLatin1String("failed"))
                exportJob_.message = collectionFailureMessage(report.collection.status, CollectionPurpose::Export);
        }
    }

    pumpWorker();
}

} // namespace WebReport
