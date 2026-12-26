#include "server.h"
#include "core/fileread.h"
#include "collectors/inventory/devicelabel.h"
#include "collectors/inventory/typeprojection.h"
#include "receivers/iconroles.h"
#include "receivers/reportexport.h"
#include "receivers/treesnapshot.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QRandomGenerator>
#include <QResource>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <unistd.h>
#include <utility>

static void initServerWebAssetsResource()
{
    static const bool initialized = [] {
        Q_INIT_RESOURCE(web_assets);
        return true;
    }();
    (void)initialized;
}

namespace WebReport {
namespace {

constexpr QByteArrayView kSessionCookieName = "qldm_session";

QByteArray readWebResource(const QString &path)
{
    initServerWebAssetsResource();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

bool parseDeviceId(const QString &id, int &indexOut)
{
    if (id.size() < 2 || id.at(0) != QLatin1Char('d') || id.size() > 10)
        return false;
    qint64 number = 0;
    for (qsizetype i = 1; i < id.size(); ++i) {
        const QChar c = id.at(i);
        if (c < QLatin1Char('0') || c > QLatin1Char('9'))
            return false;
        number = number * 10 + (c.unicode() - '0');
        if (number > Collection::Selection::maxDevices)
            return false;
    }
    if (number < 1)
        return false;
    indexOut = static_cast<int>(number - 1);
    return true;
}

} // namespace

QByteArray WebServer::randomHex(int numBytes)
{
    QByteArray raw(numBytes, Qt::Uninitialized);
    auto *gen = QRandomGenerator::system();
    int offset = 0;
    while (offset < numBytes) {
        const quint32 word = gen->generate();
        const int take = std::min(4, numBytes - offset);
        for (int i = 0; i < take; ++i)
            raw[offset + i] = static_cast<char>((word >> (i * 8)) & 0xffU);
        offset += take;
    }
    return raw.toHex();
}

HttpResponse WebServer::jsonResponse(int status, const QByteArray &reason, const QByteArray &body)
{
    return {status, reason, QByteArrayLiteral("application/json; charset=utf-8"), body, {}};
}

HttpResponse WebServer::plainResponse(int status, const QByteArray &reason, const QByteArray &message)
{
    return {status, reason, QByteArrayLiteral("text/plain; charset=utf-8"), message, {}};
}

namespace {
struct WebIconPack {
    QHash<QString, QByteArray> rolePngs;
    bool icons8 = false;
};

QByteArray readValidatedPng(const QString &path)
{
    static constexpr char kPngMagic[8] = {'\x89', 'P', 'N', 'G', '\r', '\n', '\x1a', '\n'};
    QByteArray bytes;
    if (!PropertyRead::readRegistryFile(path, 256 * 1024, bytes)
        || bytes.size() < 8 || bytes.left(8) != QByteArrayView(kPngMagic, 8))
        return {};
    return bytes;
}

WebIconPack loadWebIconPack(const QString &requestedTheme, const QString &explicitDir)
{
    WebIconPack pack;
    if (requestedTheme.compare(QLatin1String("none"), Qt::CaseInsensitive) == 0)
        return pack;
    if (requestedTheme.contains(QLatin1Char('/')) || requestedTheme.contains(QLatin1Char('\\'))
        || requestedTheme.contains(QLatin1String("..")))
        return pack;

    QStringList roots;
    if (!explicitDir.isEmpty()) {
        roots.append(explicitDir);
    } else {
        const QDir appDir(QCoreApplication::applicationDirPath());
        roots.append(appDir.absoluteFilePath(QStringLiteral("../share/QLinuxDeviceManager/icons")));
        roots.append(appDir.filePath(QStringLiteral("icons")));
        roots.append(appDir.absoluteFilePath(QStringLiteral("../resources/external/icon-themes")));
        for (const QString &loc : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation))
            roots.append(loc + QStringLiteral("/QLinuxDeviceManager/icons"));
#ifdef QLDM_INSTALLED_ICON_THEMES
        roots.append(QStringLiteral(QLDM_INSTALLED_ICON_THEMES));
#endif
        roots.removeDuplicates();
    }

    const auto loadFromThemeDir = [&](const QDir &themeDir, const QString &themeName) -> bool {
        QHash<QString, QByteArray> loaded;
        for (const QString &role : ReceiverIcons::treeRoles()) {
            for (const int size : ReceiverIcons::preferredSizes) {
                const QString file = themeDir.filePath(QStringLiteral("%1x%1/%2.png").arg(size).arg(role));
                const QByteArray png = readValidatedPng(file);
                if (!png.isEmpty()) {
                    loaded.insert(role, png);
                    break;
                }
            }
        }
        if (loaded.isEmpty())
            return false;
        pack.rolePngs = std::move(loaded);
        pack.icons8 = ReceiverIcons::isIcons8(themeName);
        return true;
    };

    for (const QString &rootPath : roots) {
        const QDir root(rootPath);
        if (!root.exists())
            continue;
        const QStringList candidates = root.entryList(QDir::Dirs | QDir::Readable | QDir::NoDotAndDotDot, QDir::Name);
        if (!requestedTheme.isEmpty()) {
            if (candidates.contains(requestedTheme)
                && loadFromThemeDir(QDir(root.filePath(requestedTheme)), requestedTheme))
                return pack;
            continue;
        }
        for (const QString &name : candidates) {
            if (loadFromThemeDir(QDir(root.filePath(name)), name))
                return pack;
        }
    }
    return pack;
}

TreeExportSnapshot buildWebVisuals(const Collection::Selection &selection, const WebIconPack &pack,
                                   const QString &capturedAt)
{
    TreeExportSnapshot visuals;
    if (!selection.valid())
        return visuals;
    visuals.view = selection.view;
    visuals.capturedAt = capturedAt;
    visuals.icons8 = pack.icons8 && !pack.rolePngs.isEmpty();

    QHash<QByteArray, int> pngIndices;
    const auto resolveIcon = [&](const QString &primaryRole, const QString &fallbackRole = {}) -> int {
        if (pack.rolePngs.isEmpty())
            return -1;
        QByteArray png = pack.rolePngs.value(primaryRole);
        if (png.isEmpty() && !fallbackRole.isEmpty())
            png = pack.rolePngs.value(fallbackRole);
        if (png.isEmpty())
            return -1;
        const auto existing = pngIndices.constFind(png);
        if (existing != pngIndices.cend())
            return existing.value();
        const int idx = static_cast<int>(visuals.icons.size());
        visuals.icons.append(png);
        pngIndices.insert(png, idx);
        return idx;
    };

    QHash<QString, QString> categoryByLabel;
    for (const Category &cat : categories())
        categoryByLabel.insert(treeExportLine(categoryLabel(cat.id)), QString::fromLatin1(cat.id));

    const auto &rows = selection.rows();
    visuals.rows.reserve(rows.size());
    for (qsizetype i = 0; i < rows.size(); ++i) {
        const auto &row = rows.at(i);
        const bool branch = (i + 1 < rows.size() && rows.at(i + 1).depth > row.depth);
        const bool computer = (row.kind == Collection::Kind::Computer);
        int iconIdx = -1;
        if (!pack.rolePngs.isEmpty()) {
            if (computer) {
                iconIdx = resolveIcon(QStringLiteral("computer"));
            } else if (row.device >= 0 && row.device < selection.devices().size()) {
                const Device &d = selection.devices().at(row.device);
                iconIdx = resolveIcon(ReceiverIcons::deviceRole(d), ReceiverIcons::categoryRole(d.category));
            } else if (row.kind == Collection::Kind::Group) {
                const QString catId = categoryByLabel.value(row.label);
                if (!catId.isEmpty())
                    iconIdx = resolveIcon(ReceiverIcons::categoryRole(catId));
            }
        }
        visuals.rows.append({row.label, row.depth, branch, computer && branch, iconIdx, computer});
    }
    return visuals;
}

} // namespace

bool WebServer::WebSnapshot::exportTree(const QString &query, bool icons, Collection::Selection *selected,
                                        TreeExportSnapshot &out) const
{
    const auto &source = selection;
    const auto &rows = source.rows();
    if (!source.valid() || rows.size() != visuals.rows.size())
        return false;
    if (query.isEmpty()) {
        if (selected)
            *selected = source;
        out = visuals;
        if (!icons && !out.icons.isEmpty()) {
            out.icons.clear();
            out.icons8 = false;
            for (auto &row : out.rows)
                row.icon = -1;
        }
        return true;
    }

    if (selected) {
        selected->view = source.view;
        selected->query = query;
        selected->generation = source.generation;
        selected->filtered = true;
        selected->showAll = source.showAll;
    }
    out.view = visuals.view;
    out.query = query;
    out.capturedAt = visuals.capturedAt;

    // Match disclosed names before applying the download's own privacy policy.
    // Propagate matches down first, then retain ancestors of matching leaves.
    QVector<qsizetype> stack, parent(rows.size());
    QVector<bool> keep(rows.size());
    for (qsizetype i = 0; i < rows.size(); ++i) {
        const auto &row = rows.at(i);
        if (row.depth < 0 || row.depth > stack.size())
            return false;
        stack.resize(row.depth);
        parent[i] = stack.isEmpty() ? -1 : stack.last();
        keep[i] = (parent[i] >= 0 && keep[parent[i]])
            || serializer->inventoryLabel(row).contains(query, Qt::CaseInsensitive);
        stack.append(i);
    }
    for (qsizetype i = rows.size() - 1; i >= 0; --i) {
        if (rows.at(i).kind == Collection::Kind::Computer)
            keep[i] = true;
        if (keep[i] && parent[i] >= 0)
            keep[parent[i]] = true;
    }

    QVector<int> remap(icons ? visuals.icons.size() : 0, -1);
    for (qsizetype i = 0; i < rows.size(); ++i) {
        if (!keep[i])
            continue;
        const auto &row = rows.at(i);
        if (selected && !selected->append(row.kind, row.label, row.depth,
                                           row.device < 0 ? nullptr : &source.devices().at(row.device)))
            return false;
        auto visual = visuals.rows.at(i);
        visual.branch = visual.expanded = false;
        if (!out.rows.isEmpty() && out.rows.last().depth < row.depth)
            out.rows.last().branch = out.rows.last().expanded = true;
        const int icon = visual.icon;
        visual.icon = -1;
        if (icon >= 0 && icon < remap.size()) {
            if (remap[icon] < 0) {
                remap[icon] = static_cast<int>(out.icons.size());
                out.icons.append(visuals.icons.at(icon));
            }
            visual.icon = remap[icon];
        }
        out.rows.append(visual);
    }
    out.icons8 = visuals.icons8 && !out.icons.isEmpty();
    return true;
}

Collection::Selection buildWebSelection(const Inventory &inventory, bool showAll, quint64 revision)
{
    Collection::Selection selection;
    selection.view = QCoreApplication::translate("DeviceModel", "Devices by type");
    selection.includeSystem = true;
    selection.showAll = showAll;
    selection.generation = revision;
    selection.filtered = false;

    const QString hostname = QSysInfo::machineHostName();
    const QString computerLabel = treeExportLine(
        hostname.isEmpty() ? QCoreApplication::translate("ExportDialog", "This computer") : hostname);
    if (!selection.append(Collection::Kind::Computer, computerLabel, 0))
        return selection;

    const auto &devices = inventory.devices;
    if (devices.isEmpty())
        return selection;

    QVector<int> order;
    order.reserve(devices.size());
    for (int i = 0; i < devices.size(); ++i)
        order.append(i);
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        const int cmp = QString::localeAwareCompare(devices.at(a).name, devices.at(b).name);
        return cmp ? cmp < 0 : devices.at(a).path < devices.at(b).path;
    });

    const TypeProjection projection = typeProjection(devices, showAll);
    QSet<QString> knownCategories;
    for (const Category &cat : categories())
        knownCategories.insert(QString::fromLatin1(cat.id));
    QHash<QString, QVector<int>> childrenByParent;
    QHash<QString, QVector<int>> rootsByCategory;

    for (const int idx : order) {
        const Device &d = devices.at(idx);
        if (!projection.included.contains(d.path))
            continue;
        const QString ancestor = projection.parents.value(d.path);
        if (!ancestor.isEmpty() && projection.included.contains(ancestor)) {
            childrenByParent[ancestor].append(idx);
        } else {
            const QString catId = knownCategories.contains(d.category) ? d.category : QStringLiteral("other");
            rootsByCategory[catId].append(idx);
        }
    }

    QSet<QString> emitted;
    std::function<bool(int, int)> emitDevice = [&](int idx, int depth) -> bool {
        const Device &d = devices.at(idx);
        if (emitted.contains(d.path))
            return true;
        emitted.insert(d.path);
        const bool nested = projection.parents.contains(d.path);
        const QString label = treeExportLine(typeDeviceLabel(d, nested, true));
        if (!selection.append(Collection::Kind::Device, label, depth, &d))
            return false;
        const auto kids = childrenByParent.value(d.path);
        for (const int childIdx : kids)
            if (!emitDevice(childIdx, depth + 1))
                return false;
        return true;
    };

    for (const Category &cat : categories()) {
        const auto roots = rootsByCategory.value(cat.id);
        if (roots.isEmpty())
            continue;
        if (!selection.append(Collection::Kind::Group, treeExportLine(categoryLabel(cat.id)), 1))
            return selection;
        for (const int rootIdx : roots)
            if (!emitDevice(rootIdx, 2))
                return selection;
    }

    return selection;
}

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

WebServer::RefreshResult WebServer::Worker::execute(const RefreshRequest &work)
{
    const auto cancelled = [this] { return isInterruptionRequested(); };
    auto inventory = config_.inventoryLoader ? config_.inventoryLoader(cancelled) : collectInventory(cancelled);
    if (cancelled())
        return {{}, QStringLiteral("Cancelled")};
    if (!inventory.error.isEmpty())
        return {{}, inventory.error};

    auto next = std::make_shared<WebSnapshot>();
    next->generation = work.generation;
    reconcile(inventory.devices, work.previous, next->generation);
    next->system = config_.systemLoader ? config_.systemLoader() : collectSystemProperties();
    if (cancelled())
        return {{}, QStringLiteral("Cancelled")};
    next->selection = buildWebSelection(inventory, work.showAll, next->generation + 1);
    if (!next->selection.valid())
        return {{}, QStringLiteral("Failed to build hardware selection")};
    next->devices = std::move(inventory.devices);
    next->serializer = std::make_unique<Serializer>(next->selection, next->system, work.redact, !work.redact);
    next->visuals = buildWebVisuals(next->selection, loadWebIconPack(config_.iconTheme, config_.iconThemeDir),
                                    QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    const auto tree = next->serializer->inventory(next->visuals);
    const auto system = next->serializer->system(next->system);
    if (tree.isEmpty() || system.isEmpty())
        return {{}, QStringLiteral("Failed to serialize hardware inventory")};
    next->revision = tree.value(QStringLiteral("revision")).toString();
    next->inventoryJson = Serializer::encode(tree);
    next->systemJson = Serializer::encode(system);
    return {std::move(next), {}};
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
        const QString id = obj.value(QStringLiteral("id")).toString();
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
    return collectStandaloneHtml(req, work.visuals, work.redact,
        [&](int step, int total, const Device *device) { return work.progress->update(step, total, device); },
        [&] { return isInterruptionRequested() || work.progress->cancelled.load(); }, reader_);
}

WebServer::WebServer(WebServerConfig config, QObject *parent)
    : QObject(parent), config_(std::move(config)), server_(this), worker_(config_)
{
    clock_.start();
    // Authentication is mandatory under root and cannot be disabled.
    requireAuth_ = config_.requireAuth || (geteuid() == 0);
    if (requireAuth_)
        accessCode_ = config_.accessCode.isEmpty() ? randomHex(16) : config_.accessCode;
    connect(&worker_, &QThread::finished, this, &WebServer::onWorkerFinished, Qt::QueuedConnection);
    connect(&server_, &QTcpServer::newConnection, this, &WebServer::onNewConnection);
}

WebServer::~WebServer()
{
    shutdown();
}

bool WebServer::start(QString *errorOut)
{
    if (server_.isListening())
        return true;
    shutdownRequested_ = false;
    // Bind strictly to loopback (127.0.0.1). Remote binding is never supported.
    if (!server_.listen(QHostAddress::LocalHost, config_.port)) {
        if (errorOut)
            *errorOut = server_.errorString();
        return false;
    }
    return true;
}

void WebServer::shutdown()
{
    shutdownRequested_ = true;
    if (server_.isListening())
        server_.close();

    worker_.requestInterruption();
    scopeJob_.stop(QStringLiteral("cancelled"));
    exportJob_.stop(QStringLiteral("cancelled"));
    pendingBulk_.reset();
    refreshWaiters_.clear();
    deviceQueue_.clear();
    activeDeviceReply_ = {};
    refreshPending_ = false;

    const auto sockets = activeSockets_.values();
    activeSockets_.clear();
    for (QTcpSocket *socket : sockets) {
        if (socket) {
            socket->disconnect(this);
            socket->abort();
            socket->deleteLater();
        }
    }

    worker_.wait();
    worker_.result.reset();
}

quint16 WebServer::port() const
{
    return server_.isListening() ? server_.serverPort() : 0;
}

QString WebServer::url() const
{
    return server_.isListening()
        ? QStringLiteral("http://127.0.0.1:%1/").arg(server_.serverPort())
        : QString();
}

void WebServer::onNewConnection()
{
    while (QTcpSocket *socket = server_.nextPendingConnection()) {
        if (shutdownRequested_ || activeSockets_.size() >= config_.maxConnections) {
            socket->write(formatHttpResponse(plainResponse(503, "Service Unavailable", "Too many connections\n")));
            socket->disconnectFromHost();
            socket->deleteLater();
            continue;
        }
        activeSockets_.insert(socket);
        socket->setReadBufferSize(maxHttpHeaderSectionBytes + maxHttpBodyBytes + 5);

        auto buffer = std::make_shared<QByteArray>();
        auto handled = std::make_shared<bool>(false);
        auto *timer = new QTimer(socket);
        timer->setSingleShot(true);
        timer->setInterval(config_.requestTimeoutMs);
        connect(timer, &QTimer::timeout, socket, [this, socket, handled] {
            if (*handled)
                return;
            *handled = true;
            sendResponse(socket, plainResponse(408, "Request Timeout", "Request timed out\n"));
        });
        timer->start();

        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            activeSockets_.remove(socket);
            socket->deleteLater();
        });
        connect(socket, &QTcpSocket::readyRead, this, [this, socket, buffer, handled, timer] {
            if (*handled)
                return;
            const qsizetype limit = maxHttpHeaderSectionBytes + maxHttpBodyBytes + 4;
            const QByteArray chunk = socket->read(limit - buffer->size() + 1);
            buffer->append(chunk);
            if (buffer->size() > limit) {
                *handled = true;
                timer->stop();
                sendResponse(socket, plainResponse(413, "Payload Too Large", "Request exceeds size limits\n"));
                return;
            }
            const HttpParseResult parsed = parseHttpRequest(*buffer);
            if (parsed.status == HttpParseStatus::Incomplete)
                return;
            *handled = true;
            timer->stop();
            switch (parsed.status) {
            case HttpParseStatus::Complete:
                handleRequest(socket, parsed.request);
                return;
            case HttpParseStatus::TooLarge:
                sendResponse(socket, plainResponse(413, "Payload Too Large", "Request exceeds size limits\n"));
                return;
            case HttpParseStatus::MethodNotAllowed: {
                HttpResponse resp = plainResponse(405, "Method Not Allowed", "Only GET, HEAD and POST are supported\n");
                resp.extraHeaders.append({QByteArrayLiteral("Allow"), QByteArrayLiteral("GET, HEAD, POST")});
                sendResponse(socket, resp);
                return;
            }
            case HttpParseStatus::UnsupportedTransferEncoding:
                sendResponse(socket, plainResponse(501, "Not Implemented", "Transfer-Encoding is not supported\n"));
                return;
            case HttpParseStatus::BadRequest:
            case HttpParseStatus::Incomplete:
                sendResponse(socket, plainResponse(400, "Bad Request", "Malformed HTTP request\n"));
                return;
            }
        });
    }
}

void WebServer::sendResponse(QTcpSocket *socket, const HttpResponse &response, bool headOnly)
{
    if (!socket || socket->state() != QAbstractSocket::ConnectedState)
        return;
    // Bound the lifetime of queued output when a client stops reading.
    QTimer::singleShot(60000, socket, [socket] { socket->abort(); });
    socket->write(formatHttpResponse(response, headOnly));
    socket->disconnectFromHost();
}

bool WebServer::isAuthenticated(const HttpRequest &req) const
{
    if (sessionCookie_.isEmpty())
        return false;
    const QByteArray provided = extractCookie(req.headers.value("cookie"), kSessionCookieName);
    return constantTimeEqual(provided, sessionCookie_);
}

bool WebServer::hasValidCsrf(const HttpRequest &req) const
{
    if (csrfToken_.isEmpty())
        return false;
    if (req.headers.value("x-qldm-request") != "1")
        return false;
    return constantTimeEqual(req.headers.value("x-qldm-csrf"), csrfToken_);
}

QByteArray WebServer::renderUnlockHtml(bool failed, bool rateLimited) const
{
    QByteArray notice;
    if (rateLimited)
        notice = QByteArrayLiteral("<p class=\"notice\">Too many failed attempts. Wait a few seconds and try again.</p>");
    else if (failed)
        notice = QByteArrayLiteral("<p class=\"notice\">Invalid access code. Check the terminal where the server was launched.</p>");
    return QByteArrayLiteral(
        "<!doctype html>\n"
        "<html lang=\"en\">\n"
        "<meta charset=\"utf-8\">\n"
        "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">\n"
        "<meta name=\"color-scheme\" content=\"light dark\">\n"
        "<meta name=\"referrer\" content=\"no-referrer\">\n"
        "<title>Unlock · QLinuxDeviceManager</title>\n"
        "<link rel=\"stylesheet\" href=\"/assets/style.css\">\n"
        "<header><strong>QLinuxDeviceManager</strong></header>\n"
        "<main><section class=\"auth-card\">"
        "<h1>Local Hardware Browser</h1>"
        "<p>Enter the per-launch access code printed in the terminal. Credentials stay out of URLs and logs.</p>")
        + notice
        + QByteArrayLiteral(
        "<form method=\"post\" action=\"/api/auth\">"
        "<label for=\"code\">Access code</label>"
        "<input id=\"code\" name=\"code\" type=\"password\" autocomplete=\"off\" required autofocus>"
        "<button type=\"submit\">Unlock</button>"
        "</form></section></main>\n</html>\n");
}

QByteArray WebServer::renderLiveIndexHtml() const
{
    QByteArray html = readWebResource(QStringLiteral(":/web/index.html"));
    if (html.isEmpty())
        return {};
    const QByteArray styleTag = QByteArrayLiteral("<style>/* STYLE */</style>");
    const qsizetype stylePos = html.indexOf(styleTag);
    const QByteArray snapTag = QByteArrayLiteral("<script id=\"snapshot\" type=\"application/json\">DATA</script>");
    const qsizetype snapPos = stylePos >= 0 ? html.indexOf(snapTag, stylePos + styleTag.size()) : -1;
    const QByteArray endHtml = QByteArrayLiteral("</html>");
    const qsizetype endPos = snapPos >= 0 ? html.indexOf(endHtml, snapPos + snapTag.size()) : -1;
    if (stylePos < 0 || snapPos < 0 || endPos < 0)
        return {};

    QByteArray out;
    out.reserve(html.size() + 256);
    out.append(html.constData(), stylePos);
    out.append("<meta name=\"referrer\" content=\"no-referrer\">\n");
    out.append("<meta name=\"qldm-csrf\" content=\"");
    out.append(csrfToken_);
    out.append("\">\n<link rel=\"stylesheet\" href=\"/assets/style.css\">");
    const qsizetype afterStyle = stylePos + styleTag.size();
    out.append(html.constData() + afterStyle, snapPos - afterStyle);
    out.append("<script src=\"/assets/provider.js\" defer></script>\n"
               "<script src=\"/assets/browser.js\" defer></script>\n"
               "<script src=\"/assets/live.js\" defer></script>\n");
    out.append(html.constData() + endPos, html.size() - endPos);
    return out;
}

void WebServer::handleRequest(QTcpSocket *socket, const HttpRequest &req)
{
    const bool headOnly = (req.method == "HEAD");
    const QByteArray host = req.headers.value("host");
    if (!validateLoopbackHost(host, port())) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Invalid Host header\n"), headOnly);
        return;
    }

    const bool isPost = (req.method == "POST");
    const bool isRootNav = !isPost && req.path == QLatin1String("/");
    const QByteArray fetchSite = req.headers.value("sec-fetch-site");
    if (!validateFetchSite(fetchSite, isRootNav)) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Cross-site request rejected\n"), headOnly);
        return;
    }
    if (!validateOrigin(req.headers.value("origin"), host, isPost, fetchSite, isRootNav)) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Cross-origin request rejected\n"), headOnly);
        return;
    }

    if (req.path == QLatin1String("/")) {
        if (isPost) {
            sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use GET\n"));
            return;
        }
        if (requireAuth_ && !isAuthenticated(req)) {
            const bool failed = req.query.value(QStringLiteral("auth")) == QLatin1String("failed");
            const bool limited = req.query.value(QStringLiteral("auth")) == QLatin1String("limited");
            sendResponse(socket, {200, "OK", "text/html; charset=utf-8", renderUnlockHtml(failed, limited), {}}, headOnly);
            return;
        }
        HttpResponse resp{200, "OK", "text/html; charset=utf-8", {}, {}};
        if (!requireAuth_ && !isAuthenticated(req)) {
            if (sessionCookie_.isEmpty()) {
                sessionCookie_ = randomHex(32);
                csrfToken_ = randomHex(32);
            }
            resp.extraHeaders.append({QByteArrayLiteral("Set-Cookie"),
                kSessionCookieName.toByteArray() + "=" + sessionCookie_
                + "; HttpOnly; SameSite=Strict; Path=/"});
        }
        resp.body = renderLiveIndexHtml();
        if (resp.body.isEmpty()) {
            sendResponse(socket, plainResponse(500, "Internal Server Error", "Embedded browser assets unavailable\n"), headOnly);
            return;
        }
        sendResponse(socket, resp, headOnly);
        return;
    }

    if (!isPost && req.path == QLatin1String("/assets/style.css")) {
        sendResponse(socket, {200, "OK", "text/css; charset=utf-8", readWebResource(QStringLiteral(":/web/style.css")), {}}, headOnly);
        return;
    }
    if (!isPost && (req.path == QLatin1String("/assets/provider.js")
                    || req.path == QLatin1String("/assets/browser.js")
                    || req.path == QLatin1String("/assets/live.js"))) {
        if (!isAuthenticated(req)) {
            sendResponse(socket, plainResponse(401, "Unauthorized", "Authentication required\n"), headOnly);
            return;
        }
        const QString name = req.path.mid(8); // after "/assets/"
        sendResponse(socket, {200, "OK", "application/javascript; charset=utf-8",
                              readWebResource(QStringLiteral(":/web/") + name), {}}, headOnly);
        return;
    }

    if (req.path == QLatin1String("/api/auth")) {
        if (!requireAuth_) {
            sendResponse(socket, plainResponse(404, "Not Found", "Not found\n"), headOnly);
            return;
        }
        handleAuth(socket, req);
        return;
    }

    if (!isAuthenticated(req)) {
        sendResponse(socket, jsonResponse(401, "Unauthorized", QByteArrayLiteral("{\"error\":\"unauthorized\"}")), headOnly);
        return;
    }

    if (req.path == QLatin1String("/api/logout")) {
        handleLogout(socket, req);
        return;
    }
    if (req.path == QLatin1String("/api/inventory")) {
        handleInventory(socket, req);
        return;
    }
    if (req.path == QLatin1String("/api/system")) {
        handleSystem(socket, req);
        return;
    }
    if (req.path.startsWith(QLatin1String("/api/device/"))) {
        handleDevice(socket, req);
        return;
    }
    if (req.path == QLatin1String("/api/refresh") || req.path == QLatin1String("/api/options")) {
        handleRefresh(socket, req);
        return;
    }
    if (req.path == QLatin1String("/api/scope") || req.path == QLatin1String("/api/export")) {
        handleJobStart(socket, req);
        return;
    }
    const bool scope = req.path.startsWith(QLatin1String("/api/scope/"));
    if (scope || req.path.startsWith(QLatin1String("/api/export/"))) {
        if (!scope && req.path.endsWith(QLatin1String("/file")))
            handleExportFile(socket, req);
        else
            handleJob(socket, req, scope);
        return;
    }

    sendResponse(socket, plainResponse(404, "Not Found", "Not found\n"), headOnly);
}

void WebServer::handleAuth(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method != "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use POST\n"));
        return;
    }
    const bool wantsJson = req.headers.value("content-type").toLower().startsWith("application/json");
    const qint64 now = clock_.elapsed();
    if (now < authBlockedUntilMs_) {
        if (wantsJson) {
            HttpResponse resp = jsonResponse(429, "Too Many Requests", QByteArrayLiteral("{\"error\":\"rate_limited\"}"));
            resp.extraHeaders.append({QByteArrayLiteral("Retry-After"), QByteArrayLiteral("5")});
            sendResponse(socket, resp);
        } else {
            HttpResponse resp = plainResponse(303, "See Other", {});
            resp.extraHeaders.append({QByteArrayLiteral("Location"), QByteArrayLiteral("/?auth=limited")});
            sendResponse(socket, resp);
        }
        return;
    }

    QByteArray providedCode;
    if (wantsJson) {
        const QJsonObject obj = QJsonDocument::fromJson(req.body).object();
        providedCode = obj.value(QStringLiteral("code")).toString().trimmed().toUtf8();
    } else {
        const QUrlQuery form(QString::fromUtf8(req.body));
        providedCode = form.queryItemValue(QStringLiteral("code"), QUrl::FullyDecoded).trimmed().toUtf8();
    }

    if (!constantTimeEqual(providedCode, accessCode_)) {
        ++authFailures_;
        if (authFailures_ >= config_.authFailureLimit) {
            authBlockedUntilMs_ = now + config_.authCooldownMs;
            authFailures_ = 0;
        }
        if (wantsJson) {
            sendResponse(socket, jsonResponse(401, "Unauthorized", QByteArrayLiteral("{\"error\":\"invalid_code\"}")));
        } else {
            HttpResponse resp = plainResponse(303, "See Other", {});
            resp.extraHeaders.append({QByteArrayLiteral("Location"), QByteArrayLiteral("/?auth=failed")});
            sendResponse(socket, resp);
        }
        return;
    }

    authFailures_ = 0;
    authBlockedUntilMs_ = 0;
    sessionCookie_ = randomHex(32);
    csrfToken_ = randomHex(32);
    const QByteArray cookie = kSessionCookieName.toByteArray() + "=" + sessionCookie_
        + "; HttpOnly; SameSite=Strict; Path=/";
    if (wantsJson) {
        HttpResponse resp = jsonResponse(200, "OK",
            Serializer::encode(QJsonObject{{"authenticated", true}, {"csrf", QString::fromLatin1(csrfToken_)}}));
        resp.extraHeaders.append({QByteArrayLiteral("Set-Cookie"), cookie});
        sendResponse(socket, resp);
    } else {
        HttpResponse resp = plainResponse(303, "See Other", {});
        resp.extraHeaders.append({QByteArrayLiteral("Set-Cookie"), cookie});
        resp.extraHeaders.append({QByteArrayLiteral("Location"), QByteArrayLiteral("/")});
        sendResponse(socket, resp);
    }
}

void WebServer::handleLogout(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method != "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use POST\n"));
        return;
    }
    if (!hasValidCsrf(req)) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Invalid CSRF token\n"));
        return;
    }
    sessionCookie_.clear();
    csrfToken_.clear();
    HttpResponse resp = jsonResponse(200, "OK", QByteArrayLiteral("{\"authenticated\":false}"));
    resp.extraHeaders.append({QByteArrayLiteral("Set-Cookie"),
                              kSessionCookieName.toByteArray() + "=; HttpOnly; SameSite=Strict; Path=/; Max-Age=0"});
    sendResponse(socket, resp);
}

void WebServer::handleInventory(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method == "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use GET\n"));
        return;
    }
    const bool headOnly = (req.method == "HEAD");
    if (snapshot_) {
        sendResponse(socket, jsonResponse(200, "OK", snapshot_->inventoryJson), headOnly);
        return;
    }
    if (refreshWaiters_.size() >= config_.maxConnections) {
        sendResponse(socket, plainResponse(503, "Service Unavailable", "Server busy\n"), headOnly);
        return;
    }
    refreshWaiters_.append({socket, headOnly, {}, -1});
    if (!worker_.refreshing()) {
        refreshPending_ = true;
        pumpWorker();
    }
}

void WebServer::handleSystem(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method == "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use GET\n"));
        return;
    }
    const bool headOnly = (req.method == "HEAD");
    const QString rev = req.query.value(QStringLiteral("revision"));
    if (!snapshot_ || rev != currentRevision()) {
        sendResponse(socket, jsonResponse(200, "OK", staleJson(QStringLiteral("pc"))), headOnly);
        return;
    }
    sendResponse(socket, jsonResponse(200, "OK", snapshot_->systemJson), headOnly);
}

void WebServer::handleDevice(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method == "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use GET\n"));
        return;
    }
    const bool headOnly = (req.method == "HEAD");
    const QString id = req.path.mid(12); // after "/api/device/"
    int index = -1;
    if (!parseDeviceId(id, index)) {
        sendResponse(socket, plainResponse(400, "Bad Request", "Invalid device identifier\n"), headOnly);
        return;
    }
    const QString rev = req.query.value(QStringLiteral("revision"));
    if (!snapshot_ || rev != currentRevision()) {
        sendResponse(socket, jsonResponse(200, "OK", staleJson(id)), headOnly);
        return;
    }
    if (index < 0 || index >= snapshot_->selection.devices().size()) {
        sendResponse(socket, jsonResponse(200, "OK", errorJson(id, QStringLiteral("Unknown device identifier"))), headOnly);
        return;
    }

    evictExpiredCache();
    const auto cached = deviceCache_.constFind(index);
    if (cached != deviceCache_.cend()) {
        sendResponse(socket, jsonResponse(200, "OK", cached->json), headOnly);
        return;
    }

    if (bulkBusy()) {
        sendResponse(socket, jsonResponse(503, "Service Unavailable",
            errorJson(id, QStringLiteral("Bulk collection or export is in progress"))), headOnly);
        return;
    }
    if (deviceQueue_.size() >= config_.maxPendingDeviceRequests) {
        sendResponse(socket, jsonResponse(503, "Service Unavailable",
            errorJson(id, QStringLiteral("Too many pending device requests"))), headOnly);
        return;
    }

    deviceQueue_.enqueue({socket, headOnly, rev, index});
    pumpWorker();
}

void WebServer::handleRefresh(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method != "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use POST\n"));
        return;
    }
    if (!hasValidCsrf(req)) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Invalid CSRF token\n"));
        return;
    }
    if (refreshWaiters_.size() >= config_.maxConnections) {
        sendResponse(socket, plainResponse(503, "Service Unavailable", "Server busy\n"));
        return;
    }

    if (req.path == QLatin1String("/api/options")) {
        const QJsonObject body = QJsonDocument::fromJson(req.body).object();
        if (body.contains(QStringLiteral("redact")) && body.value(QStringLiteral("redact")).isBool())
            config_.redact = body.value(QStringLiteral("redact")).toBool();
        if (body.contains(QStringLiteral("showAll")) && body.value(QStringLiteral("showAll")).isBool())
            config_.showAll = body.value(QStringLiteral("showAll")).toBool();
    }
    if (snapshot_) {
        previousDevices_ = snapshot_->devices;
        generation_ = snapshot_->generation;
        snapshot_.reset();
    }
    deviceCache_.clear();
    cacheBytes_ = 0;
    pendingBulk_.reset();
    scopeJob_.stop(QStringLiteral("stale"));
    exportJob_.stop(QStringLiteral("stale"));
    while (!deviceQueue_.isEmpty()) {
        const auto queued = deviceQueue_.dequeue();
        if (queued.socket)
            sendResponse(queued.socket, jsonResponse(200, "OK", staleJson(QStringLiteral("d%1").arg(queued.deviceIndex + 1))), queued.headOnly);
    }

    refreshWaiters_.append({socket, false, {}, -1});
    if (!worker_.refreshing())
        worker_.requestInterruption();
    refreshPending_ = true;
    pumpWorker();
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

    const QString format = body.value(QStringLiteral("format")).toString(QStringLiteral("text"));
    const bool isText = (format == QLatin1String("text"));
    const bool isCompactHtml = (format == QLatin1String("compact-html"));
    const bool isDetailedHtml = (format == QLatin1String("detailed-html"));
    if (!isText && !isCompactHtml && !isDetailedHtml) {
        sendResponse(socket, plainResponse(400, "Bad Request", "Invalid export format\n"));
        return;
    }

    const bool includeSystem = body.value(QStringLiteral("includeSystem")).toBool(true);
    const bool includeTree = body.value(QStringLiteral("includeTree")).toBool(true);
    const bool redact = body.value(QStringLiteral("redact")).toBool(true);
    const bool includeIcons = body.value(QStringLiteral("includeIcons")).toBool(true);
    const QString query = treeExportLine(body.value(QStringLiteral("query")).toString().trimmed()).left(256);

    if (!includeSystem && !includeTree) {
        sendResponse(socket, plainResponse(400, "Bad Request", "Select at least System Information or Device Tree\n"));
        return;
    }

    if (exportJob_.running() || (isDetailedHtml && scopeJob_.running()))
        return busy();

    Collection::Selection exportSel;
    TreeExportSnapshot exportVis;
    if (includeTree) {
        const bool wantIcons = !isText && includeIcons;
        if (!snapshot_->exportTree(query, wantIcons, isDetailedHtml ? &exportSel : nullptr, exportVis)) {
            sendResponse(socket, jsonResponse(500, "Internal Server Error",
                Serializer::encode(QJsonObject{{"status", QStringLiteral("failed")},
                                               {"message", QStringLiteral("Could not build export tree selection.")}})));
            return;
        }
        if (isDetailedHtml && !includeSystem && exportSel.devices().isEmpty()) {
            sendResponse(socket, jsonResponse(200, "OK",
                Serializer::encode(QJsonObject{
                    {"status", QStringLiteral("failed")},
                    {"error", QStringLiteral("empty")},
                    {"message", QStringLiteral("The selected device tree contains no devices to export.")}})));
            return;
        }
    }
    exportSel.includeSystem = includeSystem;

    ExportJobState job{
        newJob(static_cast<int>(exportSel.devices().size()), isDetailedHtml && includeSystem, redact),
        reportBaseName(includeSystem, includeTree, isDetailedHtml)
            + (isText ? QStringLiteral(".txt") : QStringLiteral(".html")),
        isText ? QByteArrayLiteral("text/plain; charset=utf-8") : QByteArrayLiteral("text/html; charset=utf-8")
    };

    if (!isDetailedHtml) {
        ReportExportData data;
        data.capturedAt = snapshot_->visuals.capturedAt;
        data.appVersion = QCoreApplication::applicationVersion();
        if (includeSystem) data.system = snapshot_->system;
        if (includeTree) data.tree = exportVis;

        ReportExportOptions opts;
        opts.includeSystem = includeSystem;
        opts.includeTree = includeTree;
        opts.redactPrivate = redact;
        opts.html = isCompactHtml;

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
        pendingBulk_ = ExportRequest{std::move(exportSel), std::move(exportVis), redact, job.progress};
    }
    exportJob_ = std::move(job);
    if (isDetailedHtml)
        pumpWorker();
    sendResponse(socket, jsonResponse(isDetailedHtml ? 202 : 200, isDetailedHtml ? "Accepted" : "OK",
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
    if (!headOnly)
        exportJob_ = {};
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
        const QString id = QStringLiteral("d%1").arg(next.deviceIndex + 1);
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
        const QString id = QStringLiteral("d%1").arg(reply.deviceIndex + 1);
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
                scopeJob_.message = scope->collection.status == Collection::Status::LimitExceeded
                    ? QStringLiteral("Scope collection exceeded device count or time limit")
                    : QStringLiteral("Scope collection failed or exceeded response memory limit");
            }
        }
    } else {
        const auto &work = std::get<ExportRequest>(*request);
        auto &report = std::get<StandaloneExportResult>(*result);
        if (exportJob_.finish(work.progress, report.collection, std::move(report.html))
            && exportJob_.status == QLatin1String("failed"))
            exportJob_.message = exportFailureMessage(report.collection.status);
    }

    pumpWorker();
}

void WebServer::evictExpiredCache()
{
    const qint64 now = clock_.elapsed();
    for (auto it = deviceCache_.begin(); it != deviceCache_.end();) {
        if (now - it->storedAtMs >= config_.cacheTtlMs) {
            cacheBytes_ -= it->json.size();
            it = deviceCache_.erase(it);
        } else {
            ++it;
        }
    }
}

void WebServer::storeCachedDevice(int index, const QByteArray &json)
{
    if (config_.maxCachedDevices <= 0 || json.isEmpty() || json.size() > config_.maxCacheBytes)
        return;
    evictExpiredCache();
    if (const auto existing = deviceCache_.find(index); existing != deviceCache_.end()) {
        cacheBytes_ -= existing->json.size();
        deviceCache_.erase(existing);
    }
    while (deviceCache_.size() >= config_.maxCachedDevices
           || json.size() > config_.maxCacheBytes - cacheBytes_) {
        auto oldest = deviceCache_.end();
        for (auto it = deviceCache_.begin(); it != deviceCache_.end(); ++it)
            if (oldest == deviceCache_.end() || it->storedAtMs < oldest->storedAtMs)
                oldest = it;
        if (oldest == deviceCache_.end())
            break;
        cacheBytes_ -= oldest->json.size();
        deviceCache_.erase(oldest);
    }
    deviceCache_.insert(index, {json, clock_.elapsed()});
    cacheBytes_ += json.size();
}

QByteArray WebServer::staleJson(const QString &id) const
{
    return Serializer::encode(QJsonObject{
        {"version", 1},
        {"revision", currentRevision()},
        {"id", id},
        {"error", QStringLiteral("stale")},
    });
}

QByteArray WebServer::errorJson(const QString &id, const QString &message) const
{
    return Serializer::encode(QJsonObject{
        {"version", 1},
        {"revision", currentRevision()},
        {"id", id},
        {"error", QStringLiteral("missing")},
        {"message", message},
    });
}

} // namespace WebReport
